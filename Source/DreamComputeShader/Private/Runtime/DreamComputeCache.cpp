// SPDX-License-Identifier: MIT
#include "DreamComputeCache.h"
#include "DreamComputeDiagnostics.h"
#include "DreamComputeSources.h"
#include "DreamComputeSourceSettings.h"
#include "Misc/Paths.h"

#if WITH_EDITOR
#include "Async/Async.h"
#include "DirectoryWatcherModule.h"
#include "IDirectoryWatcher.h"
#include "Modules/ModuleManager.h"
#endif

namespace DreamCompute
{
TSharedRef<FSourceProgram> FSourceProgram::Acquire(const FString& Source, int32 BatchSize)
{
    check(IsInGameThread());
    static TMap<FString, TWeakPtr<FSourceProgram>> Live;
    const FString Path = Sources::Resolve(Source);
    const FString Key = FString::FromInt(BatchSize) + TEXT("|") + (Path.IsEmpty() ? Source : Path).ToLower();
    if (auto Found = Live.FindRef(Key).Pin()) return Found.ToSharedRef();
    if (Live.Num() > 64)
        for (auto It = Live.CreateIterator(); It; ++It)
            if (!It.Value().IsValid()) It.RemoveCurrent();
    auto Entry = MakeShared<FSourceProgram>(Path.IsEmpty() ? Source : Path, BatchSize);
    Live.Add(Key, Entry);
    return Entry;
}

FSourceProgram::FSourceProgram(FString InFile, int32 InBatch) : File(MoveTemp(InFile)), Batch(InBatch) {}

FSourceProgram::~FSourceProgram()
{
#if WITH_EDITOR
    if (Watches.IsEmpty() || IsEngineExitRequested()) return;
    auto Remove = [Handles = MoveTemp(Watches)]()
    {
        if (auto* Module = FModuleManager::GetModulePtr<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")))
            if (auto* Watcher = Module->Get())
                for (const auto& Pair : Handles)
                    Watcher->UnregisterDirectoryChangedCallback_Handle(Pair.Key, Pair.Value);
    };
    if (IsInGameThread()) Remove();
    else AsyncTask(ENamedThreads::GameThread, MoveTemp(Remove));
#endif
}

void FSourceProgram::Invalidate()
{
    check(IsInGameThread());
    ++Generation;
    bDirty = true;
    ReadyAt = 0;
}

bool FSourceProgram::NeedsRefresh(uint64 LastRevision) const
{
    return LastRevision != Generation && (ReadyAt == 0 || FPlatformTime::Seconds() >= ReadyAt);
}

void FSourceProgram::WatchDependencies()
{
#if WITH_EDITOR
    if (!GIsEditor || IsRunningCommandlet()) return;
    auto* Watcher = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get();
    if (!Watcher) return;
    TSet<FString> Dirs;
    for (const auto& Dependency : Dependencies)
    {
        FString Dir = FPaths::GetPath(Dependency);
        if (!Dir.IsEmpty()) Dirs.Add(Dir);
    }
    for (auto It = Watches.CreateIterator(); It; ++It)
    {
        if (Dirs.Contains(It.Key())) continue;
        Watcher->UnregisterDirectoryChangedCallback_Handle(It.Key(), It.Value());
        It.RemoveCurrent();
    }
    for (const FString& Dir : Dirs)
    {
        if (Watches.Contains(Dir)) continue;
        FDelegateHandle Handle;
        TWeakPtr<FSourceProgram> Weak = AsShared();
        auto Handler = IDirectoryWatcher::FDirectoryChanged::CreateLambda([Weak](const TArray<FFileChangeData>& Changes)
        {
            auto Record = Weak.Pin();
            if (!Record || !GetDefault<UDreamComputeSourceSettings>()->bAutoReload) return;
            for (const auto& Change : Changes)
            {
                for (const auto& Path : Record->Dependencies)
                {
                    if (!FPaths::IsSamePath(Path, Change.Filename)) continue;
                    Record->Invalidate();
                    // Editors often save by rename, producing several events in a burst.
                    Record->ReadyAt = FPlatformTime::Seconds() + 0.10;
                    return;
                }
            }
        });
        if (Watcher->RegisterDirectoryChangedCallback_Handle(Dir, Handler, Handle, IDirectoryWatcher::IgnoreChangesInSubtree))
            Watches.Add(Dir, Handle);
    }
#endif
}

const FDreamPipelineGPU* FSourceProgram::Refresh(uint64& Revision, FString& Error, bool bForce)
{
    check(IsInGameThread());
    if (bForce) Invalidate();
    if (bDirty)
    {
        bDirty = false;
        ReadyAt = 0;
        ++ParseCount;
        LastError.Reset();
        Dependencies.Reset();
        FCompileOptions Options;
        Options.Dependencies = &Dependencies;
        Options.BatchSize = Batch;
        FDiagnostic D;
        FDreamPipelinePlan Candidate;
        if (!CheckFile(File, Candidate, D, Options))
            LastError = D.Format();
        else if (!Template.GetPlan() || Template.GetPlan()->ProgramHash != Candidate.ProgramHash)
        {
            ++BuildCount;
            // This object never runs. Instances keep their own persistent storage and event queue.
            if (!Template.LoadPlan(Candidate, LastError, true) && LastError.IsEmpty())
                LastError = TEXT("DCS5001: Device compilation failed");
        }
        WatchDependencies();
    }
    Revision = Generation;
    Error = LastError;
    return Error.IsEmpty() ? &Template : nullptr;
}
}
