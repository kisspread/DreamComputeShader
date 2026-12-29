using UnrealBuildTool;

public class DreamComputeShaderExamples : ModuleRules
{
    public DreamComputeShaderExamples(ReadOnlyTargetRules Target) : base(Target)
    {
        string RiverSDK = System.IO.Path.GetFullPath(System.IO.Path.Combine(PluginDirectory, "..", "DreamGeology", "SDK"));
        string RiverHeader = System.IO.Path.Combine(RiverSDK, "DreamMapRiver.h");
        bool HasRiverAPI = System.IO.File.Exists(RiverHeader);
        PrivateDefinitions.Add("WITH_DREAM_MAP_RIVERS=" + (HasRiverAPI ? "1" : "0"));
        if (HasRiverAPI)
        {
            PrivateDependencyModuleNames.Add("PhysicsCore");
            PrivateIncludePaths.Add(RiverSDK);
            ExternalDependencies.Add(RiverHeader);
        }
        string RoadHeader = System.IO.Path.Combine(RiverSDK, "DreamMapRoad.h");
        bool HasRoadAPI = System.IO.File.Exists(RoadHeader);
        PrivateDefinitions.Add("WITH_DREAM_MAP_ROADS=" + (HasRoadAPI ? "1" : "0"));
        if (HasRoadAPI)
        {
            if (!HasRiverAPI) PrivateIncludePaths.Add(RiverSDK);
            ExternalDependencies.Add(RoadHeader);
        }
        string CoverHeader = System.IO.Path.Combine(RiverSDK, "DreamLandCover.h");
        bool HasCoverAPI = System.IO.File.Exists(CoverHeader);
        PrivateDefinitions.Add("WITH_DREAM_LAND_COVER=" + (HasCoverAPI ? "1" : "0"));
        if (HasCoverAPI)
        {
            if (!HasRiverAPI && !HasRoadAPI) PrivateIncludePaths.Add(RiverSDK);
            ExternalDependencies.Add(CoverHeader);
        }
        string WorkshopSdk = System.IO.Path.GetFullPath(System.IO.Path.Combine(PluginDirectory, "..", "DreamWorkshop", "SDK"));
        bool HasWorkshop = Target.bBuildEditor && System.IO.File.Exists(System.IO.Path.Combine(WorkshopSdk, "DreamWorkshopLegacyAdapter.h"));
        PrivateDefinitions.Add("WITH_DREAM_WORKSHOP=" + (HasWorkshop ? "1" : "0"));
        if (HasWorkshop)
        {
            PrivateDependencyModuleNames.Add("PropertyEditor");
            PrivateIncludePaths.Add(WorkshopSdk);
            ExternalDependencies.Add(System.IO.Path.Combine(WorkshopSdk, "DreamWorkshopProvider.h"));
            ExternalDependencies.Add(System.IO.Path.Combine(WorkshopSdk, "DreamWorkshopLegacyAdapter.h"));
        }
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
