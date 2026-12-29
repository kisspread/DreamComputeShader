#pragma once

#include "CoreMinimal.h"
#include "RenderGraphResources.h"

struct FDreamSceneOutputHistory;

// Slots are leased by component, not by source name: multiple outputs can share
// the same rows. Queued scene delegates keep their lease until the write is retired.
struct FDreamSceneHistoryPage
{
    static constexpr uint32 Words = 6;
    static constexpr uint32 Slots = (64 * 1024) / (Words * sizeof(uint32));
    TArray<TWeakPtr<FDreamSceneOutputHistory, ESPMode::ThreadSafe>> Owners; // Game thread
    TRefCountPtr<FRDGPooledBuffer> Buffer; // Render thread
};

struct FDreamSceneOutputHistory
{
    TSharedPtr<FDreamSceneHistoryPage, ESPMode::ThreadSafe> Page;
    uint32 Base = 0;
    bool bInitialized = false; // Render thread
    TAtomic<bool> bRetry{false};

    FRDGBufferRef Register(FRDGBuilder& Graph);
    void Prepare(FRDGBuilder& Graph, FRDGBufferSRVRef LiveCount, uint32 Capacity, uint32 MaxRows,
        uint32 First, uint32 Stop, bool bNewProxy, FRDGBufferRef& Ranges, FRDGBufferRef& Args);
};
