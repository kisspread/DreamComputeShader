#pragma once

#include "CoreMinimal.h"

class UTextureRenderTarget2D;
struct FDreamBrushProgram;
struct FDreamSnapshotQueue;
class FDreamPipelineGPU;

/** Grid coordinates are vertex indices. Strength is weight for paint/flatten, cm for sculpt. */
struct DREAMCOMPUTESHADER_API FDreamDab
{
    FVector2f GridCenter = FVector2f::ZeroVector;
    float RadiusCells = 1.0f;
    float Strength = 1.0f;
    float TargetHeight = 0.0f;
    int32 Mode = 0;
};

/** All public calls, including snapshot callbacks, run on the game thread. */
class DREAMCOMPUTESHADER_API FDreamBrushGPU
{
public:
    bool LoadBrushSource(const FString& Source, const FString& Path, FString& OutError);
    bool LoadPipelineFile(const FString& Path, FString& OutError);
    void Submit(UTextureRenderTarget2D* Surface, int32 Size, const TArray<FDreamDab>& Dabs);
    void Upload(UTextureRenderTarget2D* Surface, int32 Size, const TArray<FVector2f>& Cells);
    /** Rect is half-open. Returns rows packed to Rect.Width(), in order of submission. */
    void ReadbackRegion(UTextureRenderTarget2D* Surface, int32 Size, FIntRect Rect, TFunction<void(TArray<FVector2f>&&)>&& OnReady);
    /** Explicit save/query fence; normal dragging only polls completed readbacks. */
    void FinishReadbacks();

private:
    TSharedPtr<const FDreamBrushProgram, ESPMode::ThreadSafe> ActiveProgram;
    TSharedPtr<FDreamPipelineGPU> Scripted;
    TSharedPtr<FDreamSnapshotQueue, ESPMode::ThreadSafe> Snapshots;
};
