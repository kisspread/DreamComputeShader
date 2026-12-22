using UnrealBuildTool;

public class DreamComputeShaderEditor : ModuleRules
{
    public DreamComputeShaderEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        bool CheckIncludes = System.Environment.GetEnvironmentVariable("DCS_STRICT_INCLUDES") == "1";
        PCHUsage = CheckIncludes ? PCHUsageMode.NoPCHs : PCHUsageMode.UseExplicitOrSharedPCHs;
        if (CheckIncludes) bUseUnity = false;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamComputeShader" });
        PrivateDependencyModuleNames.AddRange(new[] {
            "UnrealEd", "InputCore", "Slate", "SlateCore", "PropertyEditor", "EditorFramework",
            "AssetTools", "AssetRegistry", "MeshDescription", "StaticMeshDescription", "ContentBrowser",
            "HTTPServer", "Json", "Projects", "Sockets", "RHI", "RenderCore", "ImageCore", "ImageWrapper",
            "ApplicationCore", "ToolMenus", "WorkspaceMenuStructure"
        });
    }
}
