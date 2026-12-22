using UnrealBuildTool;

public class DreamComputeShaderEditor : ModuleRules
{
    public DreamComputeShaderEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DreamComputeShader" });
        PrivateDependencyModuleNames.AddRange(new[] {
            "UnrealEd", "InputCore", "Slate", "SlateCore", "PropertyEditor", "EditorFramework",
            "AssetTools", "AssetRegistry", "MeshDescription", "StaticMeshDescription", "ContentBrowser",
            "HTTPServer", "Json", "Projects", "Sockets", "RHI", "RenderCore", "ImageCore", "ImageWrapper",
            "ToolMenus", "WorkspaceMenuStructure"
        });
    }
}
