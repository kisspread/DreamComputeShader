#pragma once

#include "DreamPipelineGPU.h"
#include "Engine/EngineBaseTypes.h"

// One dispatch per stage, with a separate layer and a packed input row for each torch.
class FTorchFlowDCS : public TSharedFromThis<FTorchFlowDCS>
{
public:
    ~FTorchFlowDCS();
    bool Initialize(UWorld* World, UTextureRenderTarget2DArray* Target, FString& Error);
    bool Reload(FString& Error);
    bool Step(int32 Layer, float EndTime, float Dt, FVector2f Drift, int32 Steps, FString& Error);

private:
    bool Load(FString& Error, bool bReload);
    bool Dispatch(FString& Error);
    void AfterActors(UWorld* World, ELevelTick TickType, float DeltaTime);
    TWeakObjectPtr<UWorld> OwnerWorld;
    TWeakObjectPtr<UTextureRenderTarget2DArray> Flow;
    FDelegateHandle PostActorTick;
    TArray<FVector4f> Wicks;
    int32 PendingSteps = 0;
    TSharedPtr<FDreamPipelineGPU> Prototype;
    FDreamPipelineGPU Solver;
    FString DispatchError;
    bool bLogged = false;
};
