#pragma once

#include "CoreMinimal.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"

// One registry per page type. Only history is acquired on the game thread.
// GPU objects are always initialized on the render thread. The last owning
// reference may retire on either thread, so returning a slot is synchronized.
struct FDreamDataPage
{
    static constexpr uint32 Bytes = 64 * 1024;
    TRefCountPtr<FRDGPooledBuffer> Buffer;
    uint32 SlotBytes = 0;

    int32 Take(bool& bReused)
    {
        FScopeLock Guard(&Mutex);
        bReused = !Free.IsEmpty();
        if (bReused) return Free.Pop(EAllowShrinking::No);
        return Next < FMath::Max(1u, Bytes / SlotBytes) ? int32(Next++) : INDEX_NONE;
    }
    void Return(int32 Slot)
    {
        FScopeLock Guard(&Mutex);
        Free.Add(Slot);
    }
private:
    FCriticalSection Mutex;
    TArray<int32> Free;
    uint32 Next = 0;
};

// A lease belongs to the resource owner, not the name or world. Weak page
// references keep no GPU allocation alive when the last queued use is gone.
template<class TPage>
struct TDreamPageLease
{
    TDreamPageLease() = default;
    TDreamPageLease(const TDreamPageLease&) = delete;
    TDreamPageLease& operator=(const TDreamPageLease&) = delete;
    ~TDreamPageLease()
    {
        if (Slot != INDEX_NONE) Page->Return(Slot);
    }

    TSharedPtr<TPage, ESPMode::ThreadSafe> Page;
    bool bReused = false;

    uint32 Acquire(uint32 SlotBytes)
    {
        check(!Page && SlotBytes != 0);
        static TArray<TWeakPtr<TPage, ESPMode::ThreadSafe>> Pages;
        Pages.RemoveAllSwap([](const auto& Weak) { return !Weak.IsValid(); }, EAllowShrinking::No);
        for (const auto& Weak : Pages)
        {
            auto Candidate = Weak.Pin();
            if (!Candidate || Candidate->SlotBytes != SlotBytes) continue;
            Slot = Candidate->Take(bReused);
            if (Slot != INDEX_NONE)
            {
                Page = MoveTemp(Candidate);
                return uint32(Slot);
            }
        }
        Page = MakeShared<TPage, ESPMode::ThreadSafe>();
        Page->SlotBytes = SlotBytes;
        Slot = Page->Take(bReused);
        Pages.Add(Page);
        return uint32(Slot);
    }
private:
    int32 Slot = INDEX_NONE;
};

namespace DreamGraph
{
// FRHIGPUBufferReadback starts at byte zero. Copy only the owner's words
// instead of downloading the prefix of a page populated by other pipelines.
inline void ReadSlice(FRDGBuilder& Graph, FRHIGPUBufferReadback& Readback, FRDGBufferRef Buffer,
                      uint32 Offset, uint32 Bytes)
{
    if (Offset)
    {
        auto* Slice = Graph.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(4, Bytes / 4), TEXT("Dcs.ReadSlice"));
        AddCopyBufferPass(Graph, Slice, 0, Buffer, Offset, Bytes);
        Buffer = Slice;
    }
    AddEnqueueCopyPass(Graph, &Readback, Buffer, Bytes);
}
}

// RDG can overlap writes only when they use the same SkipBarrier view. Build a
// view per run of disjoint slots. A second write to a slot starts a new run,
// preserving the dependency on all earlier writes. SRV/indirect reads still
// transition normally. Never use this for the counter page's read/write passes.
struct FDreamPageWrites
{
    struct FRun
    {
        FRDGBufferUAVRef View = nullptr;
        TSet<uint32> Slots;
    };
    TMap<FRDGBufferRef, FRun> Runs;
};
RDG_REGISTER_BLACKBOARD_STRUCT(FDreamPageWrites);

inline FRDGBufferUAVRef DreamPageWriter(FRDGBuilder& Graph, FRDGBufferRef Buffer, uint32 Slot)
{
    auto& Run = Graph.Blackboard.GetOrCreate<FDreamPageWrites>().Runs.FindOrAdd(Buffer);
    if (!Run.View || Run.Slots.Contains(Slot))
    {
        Run.Slots.Reset();
        Run.View = Graph.CreateUAV(Buffer, PF_R32_UINT, ERDGUnorderedAccessViewFlags::SkipBarrier);
    }
    Run.Slots.Add(Slot);
    return Run.View;
}
