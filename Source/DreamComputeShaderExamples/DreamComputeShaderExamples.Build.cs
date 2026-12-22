using UnrealBuildTool;

public class DreamComputeShaderExamples : ModuleRules
{
    public DreamComputeShaderExamples(ReadOnlyTargetRules Target) : base(Target)
    {
        // Keep the self-contained examples buildable as a game as well as in the editor.
        bool CheckIncludes = System.Environment.GetEnvironmentVariable("DCS_STRICT_INCLUDES") == "1";
        PCHUsage = CheckIncludes ? PCHUsageMode.NoPCHs : PCHUsageMode.UseExplicitOrSharedPCHs;
        if (CheckIncludes) bUseUnity = false;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamComputeShader", "InputCore" });
        PrivateDependencyModuleNames.AddRange(new[] { "ProceduralMeshComponent", "Projects", "RHI", "RenderCore" });
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[]
            {
                "UnrealEd", "Slate", "SlateCore", "EditorFramework",
                "AssetRegistry", "MeshDescription", "StaticMeshDescription"
            });
        }
    }
}
