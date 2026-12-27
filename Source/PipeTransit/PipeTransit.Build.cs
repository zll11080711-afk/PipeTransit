using UnrealBuildTool;
public class PipeTransit : ModuleRules
{
    public PipeTransit(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.NoPCHs;
        bUseUnity = false;
        PublicDependencyModuleNames.Add("Core");
    }
}
