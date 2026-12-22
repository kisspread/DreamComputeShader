using UnrealBuildTool;
using System.IO;

public class DreamComputeShader : ModuleRules
{
    public DreamComputeShader(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ProceduralMeshComponent", "RHI", "RenderCore", "DeveloperSettings" });
        PrivateDependencyModuleNames.AddRange(new[] { "Compushady", "Renderer", "Projects", "Slate", "SlateCore", "InputCore" });
        // Loose files are intentional. The runtime compiler reads the original UTF-8 units.
        RuntimeDependencies.Add("$(PluginDir)/DreamSource/Compute/...", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(PluginDir)/Brushes/Ground.hlsl", StagedFileType.NonUFS);
        if (Target.ProjectFile != null)
        {
            string Sources = Path.Combine(Target.ProjectFile.Directory.FullName, "DreamSource", "Compute");
            if (Directory.Exists(Sources))
                RuntimeDependencies.Add(Path.Combine(Sources, "..."), StagedFileType.NonUFS);
        }
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[] { "UnrealEd", "DirectoryWatcher" });
        }
    }
}
