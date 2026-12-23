using UnrealBuildTool;
public class PipeTransit : ModuleRules
{
    public PipeTransit(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new [] { "Core", "CoreUObject", "Engine", "FactoryGame", "SML" });
    }
}

