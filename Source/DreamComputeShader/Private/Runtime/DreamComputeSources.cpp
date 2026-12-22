// SPDX-License-Identifier: MIT
#include "DreamComputeSources.h"
#include "DreamComputeSourceSettings.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

UDreamComputeSourceSettings::UDreamComputeSourceSettings()
{
    SourceDirectory.Path = TEXT("DreamSource/Compute");
}

namespace DreamCompute::Sources
{
namespace
{
    FString Full(FString Path)
    {
        FPaths::NormalizeFilename(Path);
        Path = FPaths::ConvertRelativePathToFull(Path);
        FPaths::NormalizeDirectoryName(Path);
        return Path;
    }

    FString DirectoryFor(const IPlugin& Plugin)
    {
        return Full(Plugin.GetBaseDir() / TEXT("DreamSource/Compute"));
    }

    FString PluginFile(const FString& Name, const FString& Relative)
    {
        const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Name);
        if (!Plugin || !Plugin->IsEnabled() || Relative.IsEmpty()) return {};
        const FString Path = Full(DirectoryFor(*Plugin) / Relative);
        if (FPaths::FileExists(Path)) return Path;
        const FString Legacy = Full(Plugin->GetBaseDir() / TEXT("Pipelines") / Relative);
        return FPaths::FileExists(Legacy) ? Legacy : Path;
    }
}

FString ProjectRoot()
{
    const FString& Setting = GetDefault<UDreamComputeSourceSettings>()->SourceDirectory.Path;
    const FString Root = Full(FPaths::ProjectDir());
    const FString Custom = Full(Root / Setting);
    if (Setting.IsEmpty() || !FPaths::IsRelative(Setting) || !FPaths::IsUnderDirectory(Custom, Root) ||
        FPaths::IsSamePath(Custom, Root))
        return Root / TEXT("DreamSource/Compute");
    return Custom;
}

TArray<FRoot> Roots()
{
    TArray<FRoot> Result;
    Result.Add({FString(), ProjectRoot()});
    for (const auto& Plugin : IPluginManager::Get().GetEnabledPlugins())
    {
        const FString Root = DirectoryFor(*Plugin);
        if (FPaths::DirectoryExists(Root))
            Result.Add({TEXT("Plugin.") + Plugin->GetName() + TEXT(":"), Root});
    }
    Result.Sort([](const FRoot& A, const FRoot& B) { return A.Prefix < B.Prefix; });
    return Result;
}

FString Resolve(const FString& Source)
{
    if (Source.IsEmpty()) return {};
    FString Name = Source;
    FPaths::NormalizeFilename(Name);
    if (Name.RemoveFromStart(TEXT("plugin:")))
        return PluginFile(TEXT("DreamComputeShader"), Name);
    if (Name.StartsWith(TEXT("Plugin.")))
    {
        FString Plugin, Relative;
        if (Name.Split(TEXT(":"), &Plugin, &Relative))
            return PluginFile(Plugin.Mid(7), Relative);
    }
    const bool bRelative = FPaths::IsRelative(Name);
    const FString File = Full(bRelative ? FPaths::ProjectDir() / Name : Name);
    if (FPaths::FileExists(File)) return File;
    // IPlugin::GetBaseDir and ProjectIntermediateDir may be relative to the engine executable.
    if (bRelative && FPaths::FileExists(Name)) return Full(Name);
    // Old absolute paths serialized by 0.2 pointed at this plugin's Pipelines folder.
    const auto Dcs = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (Dcs)
    {
        FString Relative = File;
        if (Relative.RemoveFromStart(Full(Dcs->GetBaseDir() / TEXT("Pipelines")) + TEXT("/")))
            return Full(DirectoryFor(*Dcs) / Relative);
    }
    if (bRelative)
    {
        const FString Candidate = Full(ProjectRoot() / Name);
        if (FPaths::FileExists(Candidate)) return Candidate;
    }
    return File;
}

bool IsAllowedFile(const FString& File, const FString& Root, const TCHAR* Extension)
{
    if (File.IsEmpty() || Root.IsEmpty() || !FPaths::GetExtension(File).Equals(Extension, ESearchCase::IgnoreCase))
        return false;
    FString Path = Full(File);
    const FString Base = Full(Root);
    if (!FPaths::IsUnderDirectory(Path, Base) || Path.Mid(2).Contains(TEXT(":")) || Path.StartsWith(TEXT("//")))
        return false;
    IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
    // Also reject Windows junctions, including the source directory itself.
    while (!Path.IsEmpty() && Path.Len() > 2)
    {
        if (Platform.IsSymlink(*Path) == ESymlinkResult::Symlink) return false;
        const FString Parent = FPaths::GetPath(Path);
        if (Parent == Path) return false;
        Path = Parent;
    }
    return true;
}

bool ResolveRequest(const FString& Source, FString& File, FString& Root)
{
    File.Reset();
    Root.Reset();
    FString Name = Source;
    FPaths::NormalizeFilename(Name);
    if (Name.IsEmpty() || Name.Contains(TEXT("..")) || Name.StartsWith(TEXT("/"))) return false;
    if (Name.RemoveFromStart(TEXT("plugin:"))) Name = TEXT("Plugin.DreamComputeShader:") + Name;
    for (const FRoot& Item : Roots())
    {
        FString Candidate;
        if (Item.Prefix.IsEmpty())
        {
            if (!FPaths::IsRelative(Name) || Name.Contains(TEXT(":"))) continue;
            Candidate = Full(FPaths::ProjectDir() / Name);
            if (!FPaths::IsUnderDirectory(Candidate, Item.Directory)) continue;
        }
        else
        {
            FString Relative = Name;
            if (!Relative.RemoveFromStart(Item.Prefix) || Relative.Contains(TEXT(":"))) continue;
            Candidate = Full(Item.Directory / Relative);
        }
        if (!IsAllowedFile(Candidate, Item.Directory, TEXT("dcs"))) return false;
        File = Candidate;
        Root = Item.Directory;
        return true;
    }
    return false;
}

FString DisplayName(const FString& File)
{
    if (File.IsEmpty()) return {};
    const FString Path = Full(File);
    for (const FRoot& Item : Roots())
    {
        FString Relative = Path;
        if (Relative.RemoveFromStart(Item.Directory + TEXT("/")))
        {
            if (!Item.Prefix.IsEmpty()) return Item.Prefix + Relative;
            FString ProjectRelative = Path;
            ProjectRelative.RemoveFromStart(Full(FPaths::ProjectDir()) + TEXT("/"));
            return ProjectRelative;
        }
    }
    return FPaths::GetCleanFilename(File);
}
}
