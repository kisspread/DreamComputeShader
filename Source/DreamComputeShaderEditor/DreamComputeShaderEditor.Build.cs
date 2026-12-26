using UnrealBuildTool;

public class DreamComputeShaderEditor : ModuleRules
{
    public DreamComputeShaderEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        string WorkshopSdk = System.IO.Path.GetFullPath(System.IO.Path.Combine(PluginDirectory, "..", "DreamWorkshop", "SDK"));
        bool HasWorkshop = Target.bBuildEditor && System.IO.File.Exists(System.IO.Path.Combine(WorkshopSdk, "DreamWorkshopLegacyAdapter.h"));
        PrivateDefinitions.Add("WITH_DREAM_WORKSHOP=" + (HasWorkshop ? "1" : "0"));
        if (HasWorkshop)
        {
            PrivateIncludePaths.Add(WorkshopSdk);
            ExternalDependencies.Add(System.IO.Path.Combine(WorkshopSdk, "DreamWorkshopProvider.h"));
            ExternalDependencies.Add(System.IO.Path.Combine(WorkshopSdk, "DreamWorkshopLegacyAdapter.h"));
        }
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
