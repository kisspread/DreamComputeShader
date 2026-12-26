#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DreamBrushGPU.h"
#include "DreamGround.generated.h"

class UMaterialInterface;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTextureRenderTarget2D;
struct FDreamStrokeDelta;

UENUM(BlueprintType)
enum class EDreamBrushMode : uint8
{
    PaintRoad, EraseRoad, Raise, Lower, Flatten
};

/** Editable square heightfield. Committed samples hold local height (cm) and road weight [0,1]. */
UCLASS()
class DREAMCOMPUTESHADER_API ADreamGround : public AActor
{
    GENERATED_BODY()

public:
    ADreamGround();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Dream Ground")
    TObjectPtr<UProceduralMeshComponent> GroundMesh;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dream Ground|Grid", meta=(ClampMin="2", ClampMax="1025"))
    int32 GridSize = 257;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Dream Ground|Grid", meta=(ClampMin="0.1", Units="cm"))
    float CellSize = 25.0f;

    UPROPERTY(EditAnywhere, Category="Dream Ground|Appearance")
    TObjectPtr<UMaterialInterface> GroundMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dream Ground|Brush")
    EDreamBrushMode BrushMode = EDreamBrushMode::PaintRoad;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dream Ground|Brush", meta=(ClampMin="1.0", Units="cm"))
    float BrushRadius = 300.0f;

    /** Per-dab blend weight for road/flatten, local centimeters for raise/lower. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dream Ground|Brush", meta=(ClampMin="0"))
    float BrushStrength = 1.0f;

    /** An absolute filename or a path relative to the project. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Dream Ground|Shader")
    FString BrushFile = TEXT("plugin:Ground.dcomp");

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Transient, Category="Dream Ground|Shader")
    FString LastBrushError;

    UFUNCTION(BlueprintCallable, Category="Dream Ground") bool ReloadBrush();
    UFUNCTION(BlueprintCallable, Category="Dream Ground") bool BeginStroke();
    UFUNCTION(BlueprintCallable, Category="Dream Ground") void ApplyDab(FVector WorldPosition);
    UFUNCTION(BlueprintCallable, Category="Dream Ground") void EndStroke();
    /** A viewport draft stays out of the saved level and transaction buffer until EndStroke. */
    bool BeginPreviewStroke();
    /** Discard pending dabs and restore the last committed heights, including outstanding GPU readbacks. */
    void CancelStroke();
    UFUNCTION(BlueprintPure, Category="Dream Ground") bool IsBusy() const;
    UFUNCTION(BlueprintPure, Category="Dream Ground") float GetHeightAt(int32 X, int32 Y) const;
    UFUNCTION(BlueprintPure, Category="Dream Ground") float GetRoadAt(int32 X, int32 Y) const;

    UFUNCTION(BlueprintCallable, Category="Dream Ground")
    bool RaycastGround(const FVector& Origin, const FVector& Dir, FVector& OutHit) const;
    const TArray<FVector2f>& GetCommittedCells() const { return Cells; }

    virtual void Tick(float DeltaSeconds) override;
    virtual bool ShouldTickIfViewportsOnly() const override { return true; }
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void PostRegisterAllComponents() override;

#if WITH_EDITOR
    virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
    virtual void PreSave(FObjectPreSaveContext SaveContext) override;
    virtual void PostEditUndo() override;
#endif

private:
    friend class FDreamStrokeUndo;
    UPROPERTY() TArray<FVector2f> Cells;
    UPROPERTY(Transient, DuplicateTransient, NonTransactional) TObjectPtr<UTextureRenderTarget2D> Surface;
    UPROPERTY(Transient, DuplicateTransient, NonTransactional) TObjectPtr<UMaterialInstanceDynamic> GroundMID;
    UPROPERTY(Transient, DuplicateTransient, NonTransactional) TObjectPtr<UMaterialInterface> BoundMaterial;

    FDreamBrushGPU GPU;
    TArray<FDreamDab> PendingDabs;
    FIntRect StrokeRect = FIntRect(0, 0, 0, 0);
    FString LastLoadedPath;
    FString LastAttemptedSource;
    bool bLastSourceReadable = false;
    int32 BuiltGridSize = 0;
    float BuiltCellSize = 0;
    int32 OutstandingSnapshots = 0;
    uint64 Epoch = 0;
    float MinHeight = 0;
    float MaxHeight = 0;
    float FlattenHeight = 0;
    bool bHaveProgram = false;
    bool bStrokeOpen = false;
    bool bHasDabs = false;
    bool bPreviewStroke = false;

    void EnsureGround();
    void BuildGrid();
    void UpdateHeightRange();
    void InvalidateWork();
    void FlushDabs();
    void AcceptSnapshot(FIntRect Rect, TArray<FVector2f>&& Snapshot, const TSharedPtr<FDreamStrokeDelta>& Delta);
    void WriteCells(FIntRect Rect, const TArray<FVector2f>& NewValues);
    float SampleHeightAtGrid(float X, float Y) const;
    FString BrushPath() const;
    bool UpdateBrush(bool bForceCompile);
};
