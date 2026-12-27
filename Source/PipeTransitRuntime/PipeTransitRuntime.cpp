#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Misc/CoreDelegates.h"
#include "FGPipeNetwork.h"
#include "FGPipeConnectionFactory.h"
#include "Buildables/FGBuildablePipeline.h"
#include "Buildables/FGBuildableManufacturer.h"
#include "Buildables/FGBuildablePipelinePump.h"
#include "Buildables/FGBuildablePipeReservoir.h"
#include "Buildables/FGBuildableCheatFluidSpawner.h"
#include "Buildables/FGBuildableCheatFluidSink.h"
#include "Patching/NativeHookManager.h"
#include "Transport.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogPipeTransit, Log, All);

namespace Transit
{
struct FBinding
{
    FFluidBox* Box;
    AFGBuildablePipelinePump* Pump;
    FFluidBox* FirstNeighbor;
};

struct FLine
{
    Network Model;
    TArray<FBinding> Bindings;
    TArray<int32> JointIds;
    double Batches = 0;
    bool Supported = true;
    bool Started = false;
    bool Water = false;

    int32 MemberCount = 0, JointCount = 0;
    static bool Valid(const FFluidBox& B)
    {
        return std::isfinite(B.Content) && B.Content>=0 && std::isfinite(B.MaxContent) && B.MaxContent>0 &&
               std::isfinite(B.FlowLimit) && std::isfinite(B.Z) && std::isfinite(B.LowZ) &&
               std::isfinite(B.AddedPressure) && std::isfinite(B.Height);
    }

    bool Bind(const TArray<IFGFluidIntegrantInterface*>& Members, const TArray<PipeJunction>& Joints)
    {
        MemberCount=Members.Num();
        JointCount=Joints.Num();
        TMap<FFluidBox*, int32> Ids;
        TArray<AFGBuildablePipeline*> Pipes;
        for (IFGFluidIntegrantInterface* Member : Members)
        {
            if (!Member) return false;
            FFluidBox* B = Member->GetFluidBox();
            if (!B || !Valid(*B)) return false;
            if (Ids.Contains(B)) continue;
            UObject* Obj = Member->_getUObject();
            if (!Obj) return false;
            Kind K = Kind::Junction;
            float Meters = 0;
            float Rate = B->FlowLimit > 0 ? B->FlowLimit : float(B->MaxContent / Step);
            auto* Pump = Cast<AFGBuildablePipelinePump>(Obj);
            FFluidBox* First = nullptr;
            auto* Pipe = Cast<AFGBuildablePipeline>(Obj);
            if (Pipe)
            {
                K = Kind::Pipe;
                Meters = Pipe->GetLength() * .01f;
                if (!std::isfinite(Meters) || Meters<0 || Meters>100000.f) return false;
                if (B->FlowLimit <= 0 && Pipe->GetFlowLimit() > 0) Rate = Pipe->GetFlowLimit();
                auto* Port = Pipe->GetPipeConnection0();
                if (auto* Other = Port ? Port->GetPipeConnection() : nullptr)
                {
                    auto* Adjacent = Other->GetFluidIntegrant();
                    if (!Adjacent) Adjacent = Cast<UFGPipeConnectionFactory>(Other);
                    if (Adjacent) First = Adjacent->GetFluidBox();
                }
            }
            else if (Pump) K = Kind::Gate;
            else if (Obj->IsA<AFGBuildablePipeReservoir>()) K = Kind::Tank;
            else if (Obj->IsA<AFGBuildablePipelineAttachment>()) K = Kind::Junction;
            else if (Obj->IsA<AFGBuildableCheatFluidSpawner>()) K = Kind::Source;
            else if (Obj->IsA<AFGBuildableCheatFluidSink>()) K = Kind::Sink;
            else if (auto* Port = Cast<UFGPipeConnectionComponent>(Obj))
            {
                switch (Port->GetPipeConnectionType())
                {
                case EPipeConnectionType::PCT_CONSUMER: K = Kind::Sink; break;
                case EPipeConnectionType::PCT_PRODUCER: K = Kind::Source; break;
                default: return false;
                }
            }
            else return false; // Unknown custom vessel: keep this network vanilla.
            const int32 Id = Model.Add(K, B->MaxContent, Rate, Meters);
            Pipes.Add(Pipe);
            Box& N = Model.boxes[Id];
            N.z = B->Z;
            if (Pipe && Model.liquid)
            {
                const auto* APort = Pipe->GetPipeConnection0();
                const auto* BPort = Pipe->GetPipeConnection1();
                if (APort && BPort)
                {
                    const float ZA = float(APort->GetComponentLocation().Z * .01);
                    const float ZB = float(BPort->GetComponentLocation().Z * .01);
                    if (!std::isfinite(ZA) || !std::isfinite(ZB)) return false;
                    N.hasPhysicalPipeEnds = true;
                    N.physicalLow = std::min(ZA, ZB);
                    N.physicalHigh = std::max(ZA, ZB);
                }
            }
            // A producer can explicitly opt out of the factory head setting.
            if (K == Kind::Source) N.lift = std::max(0.f, B->AddedPressure);
            if (K == Kind::Tank) N.height = B->Height;
            if (Pump)
            {
                const float Maximum = Pump->GetMaxHeadLift();
                N.lift = Maximum > 0 ? Maximum : Pump->GetDesignHeadLift();
            }
            if (Water && K == Kind::Source)
            {
                // Vanilla refinery/blender water outputs are byproducts.
                // Extractors, unpackagers and freight supplies are make-up.
                auto* Port = Cast<UFGPipeConnectionComponent>(Obj);
                auto* Owner = Port ? Port->GetOwner() : nullptr;
                static const FName Packager(TEXT("Build_Packager_C"));
                Model.boxes[Id].processWater = Owner && Owner->IsA<AFGBuildableManufacturer>()
                    && Owner->GetClass()->GetFName() != Packager;
            }
            Ids.Add(B, Id);
            Bindings.Add({B,Pump,First});
            // First tick after loading an existing save: use the original
            // volume as ready stock. Never clamp a pressurized old pipe.
            Model.boxes[Id].Read(B->Content);
        }
        for (int32 i = 0; i < Joints.Num(); ++i)
        {
            const auto& J = Joints[i];
            if (!J.CurrentBox || !Ids.Contains(J.CurrentBox)) return false;
            if (!J.PreviousBox || J.PreviousBox == J.CurrentBox) continue;
            const int32* A = Ids.Find(J.PreviousBox);
            const int32* B = Ids.Find(J.CurrentBox);
            if (!A || !B) return false;
            // Vanilla marks the consumer port with ZeroPressure on a pump,
            // or PropagatePressure on a valve. Both act as check valves here.
            bool InA = J.PreviousZeroPressure || J.PreviousPropagatePressure;
            bool InB = J.CurrentZeroPressure || J.CurrentPropagatePressure;
            bool AllowAB = (!Bindings[*A].Pump || !InA) && (!Bindings[*B].Pump || InB);
            bool AllowBA = (!Bindings[*B].Pump || !InB) && (!Bindings[*A].Pump || InA);
            // Use the pipe socket, not the location or rotation of the junction mesh.
            float Z = 0;
            if (Model.liquid)
            {
                Z = std::max(J.PreviousBox->LowZ + J.PreviousOutflowZ, J.CurrentBox->LowZ + J.CurrentOutflowZ);
                int32 P = Pipes[*A] ? *A : *B;
                if (auto* Pipe = Pipes[P])
                {
                    FFluidBox* Other = (P == *A) ? J.CurrentBox : J.PreviousBox;
                    if (Bindings[P].FirstNeighbor)
                    {
                        auto* Port = Bindings[P].FirstNeighbor == Other ? Pipe->GetPipeConnection0() : Pipe->GetPipeConnection1();
                        if (Port) Z = float(Port->GetComponentLocation().Z * .01);
                    }
                }
            }
            // Pump head is measured at its inlet. Vertical pump centres
            // sit above this datum and would incorrectly grant extra lift.
            if (InA && Bindings[*A].Pump)
            {
                Model.boxes[*A].z = Z;
                if (J.PreviousPropagatePressure && !J.PreviousZeroPressure) Model.boxes[*A].lift = 0;
            }
            if (InB && Bindings[*B].Pump)
            {
                Model.boxes[*B].z = Z;
                if (J.CurrentPropagatePressure && !J.CurrentZeroPressure) Model.boxes[*B].lift = 0;
            }
            if (!std::isfinite(Z)) return false;
            Model.Connect(*A, *B, AllowAB, AllowBA, Z);
            JointIds.Add(i);
        }
        Model.Build();
        return true;
    }

    bool Advance(float Dt, TArray<PipeJunction>& Joints)
    {
        // Never touch cached box pointers when a junction was replaced in place.
        if (Joints.Num()!=JointCount || !std::isfinite(Dt) || Dt<=0 || Dt>5.f) return false;
        // Accumulate in transport ticks. Integer decrements keep exact
        // batch boundaries stable even across frames covering several steps.
        Batches += double(Dt) * (1. / Step);
        if (Batches < 1.) return true;
        for (int32 i=0;i<JointIds.Num();++i)
        {
            const auto& J=Joints[JointIds[i]];
            const auto& E=Model.links[i];
            if (J.PreviousBox!=Bindings[E.end[0]].Box || J.CurrentBox!=Bindings[E.end[1]].Box) return false;
        }
        bool Replan = false;
        for (int32 i = 0; i < Bindings.Num(); ++i)
        {
            const FBinding& Entry = Bindings[i];
            if (!Valid(*Entry.Box)) return false;
            Box& N = Model.boxes[i];
            // Machines, flush commands and save/load all use vanilla boxes.
            if (float(N.stock) != Entry.Box->Content) N.Read(Entry.Box->Content);
            // Tier and valve mods may set the live box after BeginPlay.
            // A zero native box limit means unlimited. A shut valve is explicit.
            double Limit = Entry.Box->FlowLimit;
            if (Entry.Pump)
            {
                if (N.Pump() && Model.liquid)
                    Model.SetPower(i, Entry.Pump->HasPower() && !Entry.Pump->IsProductionPaused());
                if (Limit <= 0) Limit = Entry.Pump->GetFlowLimit();
                float User = Entry.Pump->GetUserFlowLimit();
                if (User >= 0) Limit = Limit > 0 ? std::min(Limit, double(User)) : User;
            }
            else if (Limit <= 0)
                Limit = N.kind == Kind::Pipe ? N.rate : Entry.Box->MaxContent / Step;
            if (!std::isfinite(Limit)) return false;
            if (N.rate != Limit || N.capacity != Entry.Box->MaxContent)
            {
                Model.RateChanged(i, std::max(0., Limit));
                N.capacity = Entry.Box->MaxContent;
                if (N.kind == Kind::Pipe)
                {
                    N.ResizeBelt();
                    Replan = true;
                }
            }
        }
        if (Replan) Model.Build();
        do
        {
            Model.Tick();
            Batches -= 1.;
        } while (Batches >= 1.);

        // All native volumes are still unchanged. Reject the entire step if
        // any output cannot be represented by the game's float fields.
        for (const Box& N : Model.boxes)
            if (!(N.stock>=0 && N.stock<=FLT_MAX && N.incoming>=0 && N.incoming<=FLT_MAX*Step &&
                  N.outgoing>=0 && N.outgoing<=FLT_MAX*Step)) return false;

        for (int32 i = 0; i < Bindings.Num(); ++i)
        {
            FFluidBox& B = *Bindings[i].Box;
            const Box& N = Model.boxes[i];
            B.Content = float(N.stock);
            B.FlowFill = float(N.incoming / Step);
            B.FlowDrain = float(N.outgoing / Step);
            B.FlowThrough = N.kind == Kind::Pipe ? 0.f : .5f * (B.FlowFill + B.FlowDrain);
            B.PressureColumn = 0;
            B.ElevationPressureColumn = Model.liquid && N.Pump() && N.powered && N.head >= N.z
                ? std::clamp(N.peak - N.z, 0.f, N.lift) : 0.f;
        }
        for (int32 i = 0; i < JointIds.Num(); ++i)
        {
            PipeJunction& J = Joints[JointIds[i]];
            J.MovedContent = float(Model.links[i].SignedLoad());
            J.Flow = float(J.MovedContent / Step);
            // Orient each indicator to port zero, independent of joint order.
            const Link& E = Model.links[i];
            for (int side = 0; side < 2; ++side)
            {
                int id = E.end[side];
                if (Model.boxes[id].kind != Kind::Pipe) continue;
                const FBinding& P = Bindings[id];
                bool First = P.FirstNeighbor == Bindings[E.end[side^1]].Box;
                P.Box->FlowThrough += (First == (side == 1) ? .5f : -.5f) * J.Flow;
            }
        }
        return true;
    }
};

// The game may tick independent networks on separate workers. Only the
// cache lookup is shared. One network's transport stays on its own worker.
static FCriticalSection CacheLock;
static TMap<TWeakObjectPtr<AFGPipeNetwork>, TUniquePtr<FLine>> Cache;

static void Discard(AFGPipeNetwork* Net)
{
    FScopeLock Lock(&CacheLock);
    Cache.Remove(Net);
}

static void Collect()
{
    FScopeLock Lock(&CacheLock);
    for (auto It = Cache.CreateIterator(); It; ++It)
        if (!It.Key().IsValid()) It.RemoveCurrent();
}

static bool Simulate(AFGPipeNetwork* Net, float Dt,
                     const TArray<IFGFluidIntegrantInterface*>& Members, TArray<PipeJunction>& Joints, bool IsLiquid)
{
    if (!Net->HasAuthority() || Net->GetNetMode() == NM_DedicatedServer || Dt <= 0) return false;
    static const FName WaterName(TEXT("Desc_Water_C"));
    UClass* Fluid = Net->GetFluidDescriptor().Get();
    const bool Water = Fluid && Fluid->GetFName() == WaterName;
    FLine* Line;
    {
        FScopeLock Lock(&CacheLock);
        auto& Entry = Cache.FindOrAdd(Net);
        if (!Entry || Entry->Water != Water || Entry->Model.liquid != IsLiquid)
        {
            Entry = MakeUnique<FLine>();
            Entry->Water = Water;
            Entry->Model.liquid = IsLiquid;
        }
        Line = Entry.Get();
    }
    if (!Line->Started)
    {
        Line->Started = true;
        Line->Supported = Line->Bind(Members, Joints);
        if (!Line->Supported)
            UE_LOG(LogPipeTransit, Warning, TEXT("Network %d has an unknown or incomplete connection. Keeping vanilla simulation."), Net->GetPipeNetworkID());
    }
    if (!Line->Supported) return false;
    if (Line->MemberCount!=Members.Num() || !Line->Advance(Dt, Joints))
    {
        Line->Supported=false;
        UE_LOG(LogPipeTransit,Warning,TEXT("Network %d changed or failed validation; using vanilla until rebuild."),Net->GetPipeNetworkID());
        return false;
    }
    return true;
}

struct FHandles { FDelegateHandle Water, Gas, Rebuild; };
bool Compatible();
FHandles Install();
void Remove(FHandles Handles);

// Explicit instantiation uses the SDK's private member declarations without
// modifying the SDK or depending on fixed function addresses.
template<auto Liquid, auto Gas, auto Rebuild, auto Members, auto Joints>
struct FHooks
{
    using L = HookInvoker<decltype(Liquid), Liquid>;
    using G = HookInvoker<decltype(Gas), Gas>;
    using R = HookInvoker<decltype(Rebuild), Rebuild>;
    // Private native arrays flank this reflected save array. Verify both
    // boundaries against the running build before accessing either array.
    friend bool Compatible()
    {
        const auto* Net=GetDefault<AFGPipeNetwork>();
        UClass* Class=AFGPipeNetwork::StaticClass();
        auto* Saved=FindFProperty<FArrayProperty>(Class,TEXT("mFluidIntegrantScriptInterfaces"));
        const auto* Inner=Saved ? CastField<FInterfaceProperty>(Saved->Inner) : nullptr;
        if (!Net || !Inner || Inner->InterfaceClass!=UFGFluidIntegrantInterface::StaticClass() ||
            Class->GetStructureSize()!=sizeof(AFGPipeNetwork) ||
            FFluidBox::StaticStruct()->GetStructureSize()!=sizeof(FFluidBox)) return false;
        const auto* Start=reinterpret_cast<const uint8*>(Net);
        const auto* At=Start+Saved->GetOffset_ForInternal();
        return reinterpret_cast<const uint8*>(&(Net->*Members))+sizeof(Net->*Members)==At &&
               reinterpret_cast<const uint8*>(&(Net->*Joints))==At+Saved->GetSize() &&
               FindFProperty<FIntProperty>(Class,TEXT("mPipeNetworkID")) &&
               FindFProperty<FClassProperty>(Class,TEXT("mFluidDescriptor"));
    }
    friend FHandles Install()
    {
        R::InstallHook(TEXT("AFGPipeNetwork::RebuildUpdateList"));
        L::InstallHook(TEXT("AFGPipeNetwork::TickPhysics"));
        G::InstallHook(TEXT("AFGPipeNetwork::TickPhysics_Gas"));
        FHandles H;
        H.Rebuild = R::AddHandlerBefore([](auto&, AFGPipeNetwork* Net) { Discard(Net); });
        H.Water = L::AddHandlerBefore([](auto& Scope, AFGPipeNetwork* Net, float Dt)
        {
            if (Simulate(Net, Dt, Net->*Members, Net->*Joints, true)) Scope.Cancel();
        });
        H.Gas = G::AddHandlerBefore([](auto& Scope, AFGPipeNetwork* Net, float Dt)
        {
            if (Simulate(Net, Dt, Net->*Members, Net->*Joints, false)) Scope.Cancel();
        });
        return H;
    }
    friend void Remove(FHandles H)
    {
        L::RemoveHandler(TEXT("AFGPipeNetwork::TickPhysics"), H.Water);
        G::RemoveHandler(TEXT("AFGPipeNetwork::TickPhysics_Gas"), H.Gas);
        R::RemoveHandler(TEXT("AFGPipeNetwork::RebuildUpdateList"), H.Rebuild);
    }
};
template struct FHooks<&AFGPipeNetwork::TickPhysics, &AFGPipeNetwork::TickPhysics_Gas,
                       &AFGPipeNetwork::RebuildUpdateList, &AFGPipeNetwork::mFluidIntegrants,
                       &AFGPipeNetwork::mUpdateList>;
}

class FPipeTransitModule final : public IModuleInterface
{
    Transit::FHandles Hooks;
    FDelegateHandle Garbage;
    FDelegateHandle Ready;
public:
    void StartupModule() override
    {
#if !WITH_EDITOR
        if (IsRunningDedicatedServer())
        {
            UE_LOG(LogPipeTransit, Warning, TEXT("Inactive. Requires a game client."));
            return;
        }
        // SML validates the plugin descriptor during game instance initialization.
        Ready = FCoreDelegates::OnFEngineLoopInitComplete.AddRaw(this, &FPipeTransitModule::Enable);
#endif
    }
    void Enable()
    {
#if !WITH_EDITOR
        if (!Transit::Compatible())
        {
            UE_LOG(LogPipeTransit,Warning,TEXT("Pipe layout not recognized. Keeping vanilla liquid and gas simulation."));
            return;
        }
        Hooks = Transit::Install();
        Garbage = FCoreUObjectDelegates::GetPostGarbageCollect().AddStatic(&Transit::Collect);
        UE_LOG(LogPipeTransit, Display, TEXT("Pipe Transit enabled: liquid head lift, live flow limits and process water priority."));
#endif
    }
    void ShutdownModule() override
    {
        FCoreDelegates::OnFEngineLoopInitComplete.Remove(Ready);
        if (!Garbage.IsValid()) return;
        FCoreUObjectDelegates::GetPostGarbageCollect().Remove(Garbage);
        Transit::Remove(Hooks);
        Transit::Cache.Empty();
    }
};
IMPLEMENT_MODULE(FPipeTransitModule, PipeTransitRuntime)


