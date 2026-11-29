using UnrealBuildTool;

public class DreamComputeShaderExamples : ModuleRules
{
    public DreamComputeShaderExamples(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamComputeShader", "InputCore" });
        PrivateDependencyModuleNames.Add("ProceduralMeshComponent");
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[]
            {
                "UnrealEd", "Slate", "SlateCore", "EditorFramework", "RHI", "RenderCore",
                "AssetRegistry", "MeshDescription", "StaticMeshDescription"
            });
        }
    }
}
