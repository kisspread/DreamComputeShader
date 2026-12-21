#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DreamFluidTorch.generated.h"

class FTorchFlowDCS;
class UProceduralMeshComponent;
class UPointLightComponent;
class UTextureRenderTarget2DArray;
class UMaterialInstanceDynamic;

/** Origin is the wick, dimensions in cm. One state and pressure history per actor. */
UCLASS(Blueprintable)
class DREAMCOMPUTESHADEREXAMPLES_API ADreamFluidTorch : public AActor
{
    GENERATED_BODY()
public:
    ADreamFluidTorch();
    virtual void Tick(float DeltaSeconds) override;
    virtual bool ShouldTickIfViewportsOnly() const override { return bPreviewInEditor; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Torch|Display")
    bool bPreviewInEditor = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Torch|Display")
    bool bInspect = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Torch|Display")
    bool bFaceCamera = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Torch|Display")
    bool bEnableLight = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Torch|Display")
    bool bEmbers = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Torch|Simulation")
    FString LastPipelineError;

    UFUNCTION(BlueprintCallable, CallInEditor, Category="Torch|Simulation")
    void ReloadDCS();

    // Called before the first actor tick on a group that shares a fixed-step clock.
    static bool BindBatch(const TArray<ADreamFluidTorch*>& Group);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Torch|Simulation", meta=(ClampMin="-120", ClampMax="120"))
    float Wind = 0;

    // Override heading only during the optional breakdown demonstration.
    TOptional<float> DemoYaw;
    float Heading = 0;

private:
    struct FCinder
    {
        FVector Position;
        FVector Velocity;
        float Age, Lifetime, Radius, Brightness;
    };
    void InitializeFlow();
    TSharedPtr<FTorchFlowDCS> Dream;
    bool bDcsFailed = false;
    void UpdateCinders(float Dt, const FRotator& View);
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UProceduralMeshComponent> Sheet;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UProceduralMeshComponent> Sparks;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UPointLightComponent> Light;
    int32 Layer = 0;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UTextureRenderTarget2DArray> State;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UMaterialInstanceDynamic> Display;
    FRandomStream Random { 1421 };
    TArray<FCinder> Cinders;
    float Emission = 0;
    double SimTime = 0;
    double Accumulator = 0;
    FVector LastWick;
};
