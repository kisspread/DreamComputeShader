// SPDX-License-Identifier: MIT
#pragma once

#include "DreamPipelineGPU.h"

namespace DreamCompute
{
    /** One live file + batch variant. No strong global references to GPU resources. */
    class FSourceProgram final : public TSharedFromThis<FSourceProgram>
    {
    public:
        static TSharedRef<FSourceProgram> Acquire(const FString& Source, int32 BatchSize = 1);

        FSourceProgram(FString InFile, int32 InBatch);
        ~FSourceProgram();

        void Invalidate();
        bool NeedsRefresh(uint64 LastRevision) const;
        const FDreamPipelineGPU* Refresh(uint64& Revision, FString& Error, bool bForce = false);
        uint32 GetParseCount() const { return ParseCount; }
        uint32 GetBuildCount() const { return BuildCount; }

    private:
        void WatchDependencies();
        FString File;
        int32 Batch;
        uint64 Generation = 1;
        uint32 ParseCount = 0, BuildCount = 0;
        double ReadyAt = 0;
        bool bDirty = true;
        FString LastError;
        FDreamPipelineGPU Template;
        TArray<FString> Dependencies;
#if WITH_EDITOR
        TMap<FString, FDelegateHandle> Watches;
#endif
    };
}
