#nullable enable
using UnrealBuildTool;
using System;
using System.IO;
using System.Collections.Generic;

public class DreamComputeShader : ModuleRules
{
    public DreamComputeShader(ReadOnlyTargetRules Target) : base(Target)
    {
        bool CheckIncludes = System.Environment.GetEnvironmentVariable("DCS_STRICT_INCLUDES") == "1";
        PCHUsage = CheckIncludes ? PCHUsageMode.NoPCHs : PCHUsageMode.UseExplicitOrSharedPCHs;
        if (CheckIncludes) bUseUnity = false;
        PublicDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "ProceduralMeshComponent", "RHI", "RenderCore", "DeveloperSettings"
        });
        PrivateDependencyModuleNames.AddRange(new[] {
            "Compushady", "Renderer", "Projects", "Slate", "SlateCore", "InputCore"
        });
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new[] { "UnrealEd", "DirectoryWatcher" });
            if (Target.Platform == UnrealTargetPlatform.Win64)
            {
                // Editor automation queries the driver for the actual size of each placed buffer.
                PrivateDependencyModuleNames.Add("D3D12RHI");
                AddEngineThirdPartyPrivateStaticDependencies(Target, "DX12");
            }
        }

        // The DXC backend reads loose files. UAT BuildPlugin has a separate filter.
        string PluginRoot = Path.Combine(PluginDirectory, "DreamSource", "Compute");
        string? ProjectRoot = Target.ProjectFile?.Directory.FullName;
        string? ListFile = ProjectRoot == null ? null : Path.Combine(ProjectRoot, "Config", "DreamComputeStage.txt");
        if (ListFile != null && File.Exists(ListFile) && !Target.bBuildEditor)
        {
            ExternalDependencies.Add(ListFile);
            var Seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (string Line in File.ReadLines(ListFile))
            {
                string Entry = Line.Trim();
                if (Entry.Length == 0 || Entry.StartsWith("#")) continue;
                bool Plugin = Entry.StartsWith("plugin:", StringComparison.OrdinalIgnoreCase);
                string PathPart = Plugin ? Entry.Substring(7) : Entry;
                string Root = Plugin ? PluginRoot : ProjectRoot!;
                if (Path.IsPathRooted(PathPart) || PathPart.Contains(':') || PathPart.Contains(".."))
                    throw new BuildException("Invalid DCS staging entry: {0}", Entry);
                string FilePath = Path.GetFullPath(Path.Combine(Root, PathPart));
                if (!IsSource(FilePath) || !File.Exists(FilePath))
                    throw new BuildException("Missing or invalid staged DCS source: {0}", Entry);
                if (Seen.Add(FilePath)) RuntimeDependencies.Add(FilePath, StagedFileType.NonUFS);
            }
        }
        else
        {
            StageSources(PluginRoot);
            if (ProjectRoot != null)
                StageSources(Path.Combine(ProjectRoot, ReadSourceDirectory(ProjectRoot)));
        }
        RuntimeDependencies.Add("$(PluginDir)/Brushes/Ground.hlsl", StagedFileType.NonUFS);
    }

    private static bool IsSource(string FilePath)
    {
        string Extension = Path.GetExtension(FilePath).ToLowerInvariant();
        return Extension == ".dcomp" || Extension == ".hlsl" || Extension == ".hlsli";
    }

    private void StageSources(string Root)
    {
        if (!Directory.Exists(Root)) return;
        foreach (string FilePath in Directory.EnumerateFiles(Root, "*",
            new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint }))
        {
            if (IsSource(FilePath)) RuntimeDependencies.Add(FilePath, StagedFileType.NonUFS);
        }
    }

    private string ReadSourceDirectory(string ProjectRoot)
    {
        const string DefaultPath = "DreamSource/Compute";
        string Ini = Path.Combine(ProjectRoot, "Config", "DefaultDreamSource.ini");
        if (!File.Exists(Ini)) return DefaultPath;
        ExternalDependencies.Add(Ini);
        bool InSection = false;
        foreach (string RawLine in File.ReadLines(Ini))
        {
            string Line = RawLine.Trim();
            if (Line.StartsWith("["))
                InSection = Line.Equals("[/Script/DreamComputeShader.DreamComputeSourceSettings]", StringComparison.OrdinalIgnoreCase);
            if (!InSection || !Line.StartsWith("SourceDirectory=", StringComparison.OrdinalIgnoreCase)) continue;
            string Value = Line.Substring("SourceDirectory=".Length).Trim();
            if (Value.StartsWith("(Path=", StringComparison.OrdinalIgnoreCase))
                Value = Value.Substring(6).TrimEnd(')').Trim('"');
            if (Value.Length == 0 || Value == "." || Path.IsPathRooted(Value) || Value.Contains(".."))
                return DefaultPath;
            return Value;
        }
        return DefaultPath;
    }
}
