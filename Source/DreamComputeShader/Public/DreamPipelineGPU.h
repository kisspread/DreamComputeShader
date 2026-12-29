#pragma once

#include "CoreMinimal.h"
#include "DreamPipelineLanguage.h"
#include "RenderGraphResources.h"
#include "RHIResources.h"

class UTextureRenderTarget2D;
class UTextureRenderTarget2DArray;
class UTexture2D;
class UVolumeTexture;
struct FDreamTriangleMeshBuffers;
struct FDreamCompiledGraph;
namespace DreamCompute { class FSourceProgram; }

struct FDreamPipelineUpload
{
    FName Name;
    int32 FirstElement = 0;
    TArray<uint8> Bytes;
};

// CPU event snapshot. Count may be smaller than AvailableCount when the DSL output sets a tighter limit.
// Bytes contains Count tightly packed records. A failed transfer carries a nonempty Error.
struct FDreamPipelineEvents
{
    FName Name;
    int32 Count = 0;
    int32 Stride = 0;
    uint32 AvailableCount = 0;
    TArray<uint8> Bytes;
    FString Error;
};

using FDreamPipelineEventCallback = TFunction<void(FDreamPipelineEvents&&)>;

// Spans contain (absolute first element, element count). Rects are half-open.
struct FDreamPipelineInvocation
{
    FName Trigger;
    TSet<FName> Changed;
    TMap<FName, FIntPoint> Spans;
    TMap<FName, FIntRect> Rects;
    // Optional backing-grid extent for rect domains that operate only on flat buffers.
    TMap<FName, FIntPoint> RectGridSizes;
    TMap<FName, double> Scalars;
    TMap<FName, UTextureRenderTarget2D*> ExternalTextures;
    TArray<FDreamPipelineUpload> Uploads;
    TMap<FName, FDreamPipelineEventCallback> Events;
    // Read-only asset SRVs for input textures declared with size=external.
    TMap<FName, UTexture2D*> ExternalInputTextures;
    TMap<FName, UVolumeTexture*> ExternalVolumeTextures;
    // Optional fixed-size backing for texture2darray. Extent, slices and format must match the plan.
    TMap<FName, UTextureRenderTarget2DArray*> ExternalTextureArrays;
};

class FDreamPipelineGPU;

/** One invocation for one owner in ExecuteTogether. The owner must remain valid until that call returns. */
struct FDreamPipelineCall
{
    FDreamPipelineGPU* Pipeline;
    FDreamPipelineInvocation Invocation;

    FDreamPipelineCall(FDreamPipelineGPU& InPipeline, FDreamPipelineInvocation InInvocation)
        : Pipeline(&InPipeline), Invocation(MoveTemp(InInvocation)) {}
};

struct FDreamSceneOutputHistory;
struct FDreamGraphStorage;
struct FDreamGraphEventQueue;

class DREAMCOMPUTESHADER_API FDreamPipelineRenderState
{
  public:
    FDreamPipelineRenderState();
    ~FDreamPipelineRenderState();
    // Raw buffers expose backing storage. For a logical counter use FindSRV or the byte offset below.
    uint32 GetBufferOffset_RenderThread(FName Name) const;
    TRefCountPtr<FRDGPooledBuffer> FindPooled_RenderThread(FName Name) const;
    FBufferRHIRef FindBuffer_RenderThread(FName Name) const;
    FShaderResourceViewRHIRef FindSRV_RenderThread(FName Name) const;
    uint32 GetCapacity_RenderThread(FName Name) const;
    TSharedPtr<FDreamTriangleMeshBuffers, ESPMode::ThreadSafe> TriangleBuffers_RenderThread(FName Output, int32 VertexCapacity, int32 IndexCapacity);

  private:
    friend class UDreamInstanceComponent;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FDreamPackedStorageTest;
    friend class FDreamIndirectCosts;
    friend class FDreamPageCosts;
#endif
    TSharedRef<FDreamSceneOutputHistory, ESPMode::ThreadSafe> AcquireHistory_GameThread();
    TUniquePtr<FDreamGraphStorage> Storage;
    friend class FDreamPipelineGPU;
};

// All instance methods are game-thread calls. Queued submissions retain their program.
class DREAMCOMPUTESHADER_API FDreamPipelineGPU
{
  public:
    FDreamPipelineGPU();
    /** Reuse immutable shader code with entirely independent persistent buffers and event delivery. */
    FDreamPipelineGPU CreateInstance() const;
    /** Switch programs while retaining this instance's compatible state. */
    bool AdoptProgram(const FDreamPipelineGPU& Other, FString& Error);
    /** Acquire a live source variant on the game thread. Reuse code only. Call LoadFile to force a fresh local read. */
    bool LoadSharedFile(const FString& File, FString& Error, int32 BatchSize = 1, bool bResetIncompatibleState = false);
    bool LoadFile(const FString& File, FString& Error, bool bResetIncompatibleState = false);
    bool LoadPlan(const FDreamPipelinePlan& InPlan, FString& Error, bool bResetIncompatibleState = false);
    bool Execute(const FDreamPipelineInvocation& Invocation, FString& Error);
    bool ExecuteBatch(TArray<FDreamPipelineInvocation> Invocations, FString& Error);
    /** Validate the entire group on the game thread, then enqueue one render command.
     * Each render state may occur once. Use ExecuteBatch for ordered steps on a single state. */
    static bool ExecuteTogether(TArray<FDreamPipelineCall> Calls, FString& Error);
    const FDreamPipelinePlan* GetPlan() const;
    FString DumpLastSubmission() const;
    TSharedPtr<FDreamPipelineRenderState, ESPMode::ThreadSafe> GetRenderState() const
    {
        return State;
    }

    // Explicit inspection fence. The interactive execution path leaves its streams on GPU.
    /** Inspect one layer of a persistent internal texture. Returns tightly packed rows in the declared format. */
    bool SnapshotTextureSync(FName Name, int32 Slice, TArray<uint8>& OutBytes, FString& Error) const;
    bool SnapshotSync(FName Resource, TArray<uint8>& OutBytes, FString& Error) const;

  private:
    struct FPrepared;
    bool Prepare(TArrayView<FDreamPipelineInvocation> Invocations, FPrepared& Output, FString& Error) const;
    void Accept(FPrepared& Job);
    TSharedPtr<const FDreamCompiledGraph, ESPMode::ThreadSafe> Program;
    TSharedPtr<DreamCompute::FSourceProgram> SharedSource;
    TSharedPtr<FDreamPipelineRenderState, ESPMode::ThreadSafe> State;
    TSharedPtr<FDreamGraphEventQueue, ESPMode::ThreadSafe> EventQueue;
    struct FSubmittedPass
    {
        FName Pass, Trigger, Counter;
        FIntVector Origin, Extent, Groups;
        bool bGroupCount = false;
        bool bResolveAssetExtent = false;
    };
    TArray<FSubmittedPass> LastSubmitted;
};
