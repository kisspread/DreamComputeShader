#pragma once

#include "DreamGridSurface.h"
#include "DreamWatershed.generated.h"

class USphereComponent;
class ADreamWatershed;
class AStaticMeshActor;

/** Optional movable brush. Level mode uses the actor origin's height in reach space. */
UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamRiverEmitter : public AActor
{
    GENERATED_BODY()
public:
    ADreamRiverEmitter();
    UPROPERTY(EditInstanceOnly,Category="River source") TObjectPtr<ADreamWatershed> Reach;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="River source") bool bEnabled=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="River source") bool bControlLevel=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="River source",meta=(ClampMin="1")) float RadiusCm=90;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="River source") float RateCmPerSecond=65;
    virtual void OnConstruction(const FTransform& T) override;
private:
    UPROPERTY() TObjectPtr<USphereComponent> RadiusGuide;
};

USTRUCT()
struct DREAMCOMPUTESHADEREXAMPLES_API FReachWaterState
{
    GENERATED_BODY()
    UPROPERTY() TArray<float> Water;
    UPROPERTY() TArray<float> Memory;
    UPROPERTY() uint32 BedCRC=0;
    UPROPERTY() bool bGateOpen=false;
    UPROPERTY() TMap<FName,double> Controls;
};

/** Stonewater Reach couples actual scene geometry and sluice controls to a GPU terrain-water pipeline. */
UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWatershed : public ADreamGridSurface
{
    GENERATED_BODY()
public:
    ADreamWatershed();
    UPROPERTY(EditAnywhere, Category="Watershed") TObjectPtr<UMaterialInterface> TerrainMaterial;
    UPROPERTY(EditAnywhere, Category="Watershed") bool bUseBakedInitial=true;
    UPROPERTY(EditAnywhere, Category="Watershed", meta=(ClampMin="1")) float GateLift=260;
    UPROPERTY(VisibleAnywhere, Category="Watershed") bool bGateOpen=false;
    UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category="Watershed") TObjectPtr<UTextureRenderTarget2D> FlowWetMap;
    UPROPERTY(VisibleAnywhere, Transient, Category="Watershed") int32 BedCaptureCount=0;
    UPROPERTY(VisibleAnywhere, Transient, Category="Watershed") FString RiverMessage;
    UFUNCTION(BlueprintCallable, Category="Watershed") bool RecaptureTerrain();
    UFUNCTION(BlueprintCallable, Category="Watershed") bool SetGateOpen(bool bOpen);
    UFUNCTION(BlueprintPure, Category="Watershed") float SampleBedLocal(FVector2D XY) const;
    UFUNCTION(BlueprintCallable, Category="Watershed") void PulseAt(FVector2D UV,float AddedDepth);
    UFUNCTION(BlueprintCallable, Category="Watershed") bool CaptureCheckpoint();
    UFUNCTION(BlueprintCallable, Category="Watershed") bool RestoreCheckpoint();
    UFUNCTION(BlueprintCallable, Category="Watershed") bool BakeInitialWater();
#if WITH_EDITORONLY_DATA
    UPROPERTY(EditInstanceOnly, Category="Watershed|Water Mesh") TArray<TObjectPtr<AStaticMeshActor>> MeshSources;
    UPROPERTY(VisibleInstanceOnly, Category="Watershed|Water Mesh") TObjectPtr<UStaticMesh> BakedSurfaceMesh;
#endif
#if WITH_EDITOR
    UFUNCTION(CallInEditor, Category="Watershed|Water Mesh") void BakeSurfaceToStaticMesh();
    UFUNCTION(CallInEditor, Category="Watershed|Water Mesh") void RestoreSurfaceFromMeshes();
    UFUNCTION(CallInEditor, Category="Watershed") void SaveOpeningFlow() { BakeInitialWater(); }
    UFUNCTION(CallInEditor, Category="Watershed") void RefreshCapturedTerrain() { RecaptureTerrain(); }
#endif
    UFUNCTION(BlueprintCallable, Category="Watershed") bool RestartReach(bool bDry);
    /** Install a decoded surface image without changing the user's named checkpoint or pause state. */
    UFUNCTION(BlueprintCallable, Category="Watershed") bool ApplyWaterImage(const TArray<float>& Water,const TArray<float>& Memory);
    bool PickBed(FVector Origin,FVector Direction,FVector2D& UV) const;
protected:
    virtual bool GatherSceneInputs(const FDreamPipelinePlan&,FDreamPipelineInvocation&,bool bFull,FString& Error) override;
    virtual bool BindSimulationResources(const FDreamPipelinePlan&,FDreamPipelineInvocation&,FString& Error) override;
private:
    UPROPERTY() FReachWaterState Baked;
    FReachWaterState Checkpoint;
    const FReachWaterState* RestoreSource=nullptr;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UMaterialInstanceDynamic> BedMID;
    TWeakObjectPtr<UMaterialInterface> BoundTerrain;
    TWeakObjectPtr<UMaterialInstanceDynamic> BoundWaterMID;
    TArray<TWeakObjectPtr<UPrimitiveComponent>> BedParts,GateParts;
    TWeakObjectPtr<AActor> Gate;
    TArray<float> OpenBed,ClosedBed,UploadedBed;
    TArray<FVector4f> UploadedEmitters;
    uint32 OpenCRC=0,ClosedCRC=0;
    bool bBedDirty=true, bMaterialDirty=true;
    bool CaptureTerrain(FString& Error);
    bool UpdateEmitters(const FDreamPipelinePlan&,FDreamPipelineInvocation&,bool Force,FString& Error);
    bool TakeState(FReachWaterState& To);
    const TArray<float>& CurrentBed() const {return bGateOpen?OpenBed:ClosedBed;}
    uint32 CurrentCRC() const {return bGateOpen?OpenCRC:ClosedCRC;}
};
