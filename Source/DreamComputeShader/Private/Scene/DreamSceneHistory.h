#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"

struct FDreamSceneOutputHistory;

// Slots are leased by component, not by source name: multiple outputs can share
// the same rows. Queued scene delegates keep their lease until the write is retired.
struct FDreamSceneHistoryPage
{
    static constexpr uint32 Words = 6;
    // First the six-word records, then one aligned dispatch triplet per lease.
    static constexpr uint32 DispatchWords = 4;
    static constexpr uint32 Slots = (64 * 1024) / ((Words + DispatchWords) * sizeof(uint32));
    TArray<TWeakPtr<FDreamSceneOutputHistory, ESPMode::ThreadSafe>> Owners; // Game thread
    TRefCountPtr<FRDGPooledBuffer> Buffer; // Render thread
};

struct FDreamSceneOutputHistory
{
    TSharedPtr<FDreamSceneHistoryPage, ESPMode::ThreadSafe> Page;
    uint32 Base = 0;
    bool bInitialized = false; // Render thread
    TAtomic<bool> bRetry{false};

    uint32 DispatchOffset() const
    {
        return (FDreamSceneHistoryPage::Slots * FDreamSceneHistoryPage::Words +
            (Base / FDreamSceneHistoryPage::Words) * FDreamSceneHistoryPage::DispatchWords) * sizeof(uint32);
    }
    FRDGBufferRef Register(FRDGBuilder& Graph);
    FRDGBufferRef Prepare(FRDGBuilder& Graph, FRDGBufferSRVRef LiveCount, uint32 Capacity, uint32 MaxRows,
        uint32 First, uint32 Stop, bool bNewProxy);
};
