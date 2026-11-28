using UnrealBuildTool;

public class DreamComputeShader : ModuleRules
{
    public DreamComputeShader(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ProceduralMeshComponent", "RHI", "RenderCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "Compushady", "Renderer", "Projects", "Slate", "SlateCore", "InputCore" });
        RuntimeDependencies.Add("$(PluginDir)/Pipelines/...", StagedFileType.NonUFS);
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.Add("UnrealEd");
        }
    }
}
