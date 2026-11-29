#pragma once

#include "DreamPipelineActor.h"
#include "DreamGridSurface.generated.h"

class UProceduralMeshComponent;
class UMaterialInstanceDynamic;
class UTextureRenderTarget2D;

/** A fixed-topology sheet. The compute graph publishes displacement and normals to the material on the GPU. */
UCLASS()
class DREAMCOMPUTESHADER_API ADreamGridSurface : public ADreamPipelineActor
{
    GENERATED_BODY()
public:
    ADreamGridSurface();
    virtual void OnConstruction(const FTransform& Transform) override;
    UPROPERTY(VisibleAnywhere, Category="Surface") TObjectPtr<UProceduralMeshComponent> Grid;
    /** Fallback dimensions when both pipeline outputs use size=external. Fixed declarations take precedence. */
    UPROPERTY(EditAnywhere, Category="Surface") FIntPoint GridSize = FIntPoint(64,64);
    UPROPERTY(EditAnywhere, Category="Surface", meta=(ClampMin=".01")) float CellSize = 10;
    UPROPERTY(EditAnywhere, Category="Surface") bool bVertical = false;
    UPROPERTY(EditAnywhere, Category="Surface", meta=(ClampMin="0")) float DisplacementBounds = 280;
    UPROPERTY(EditAnywhere, Category="Surface") TObjectPtr<UMaterialInterface> SurfaceMaterial;
    UPROPERTY(VisibleAnywhere, Transient, DuplicateTransient, BlueprintReadOnly, Category="Surface") TObjectPtr<UTextureRenderTarget2D> DisplacementMap;
    UPROPERTY(VisibleAnywhere, Transient, DuplicateTransient, BlueprintReadOnly, Category="Surface") TObjectPtr<UTextureRenderTarget2D> NormalMap;

    bool IntersectRestSurface(FVector WorldOrigin, FVector WorldDirection, FVector2D& UV, double& WorldDistance) const;
protected:
    virtual bool BindSimulationResources(const FDreamPipelinePlan& Plan, FDreamPipelineInvocation& Call, FString& Error) override;
private:
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UMaterialInstanceDynamic> SurfaceMID;
    TWeakObjectPtr<UMaterialInterface> AppliedMaterial;
    FIntPoint BuiltSize = FIntPoint::ZeroValue;
    float BuiltSpacing = 0;
    float BuiltBounds = -1;
    bool bBuiltVertical = false;
    void BuildSheet(FIntPoint Size);
};
