using UnrealBuildTool;
public class PipeTransitRuntime : ModuleRules
{
    public PipeTransitRuntime(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new [] { "Core", "CoreUObject", "Engine", "FactoryGame", "SML" });
    }
}

