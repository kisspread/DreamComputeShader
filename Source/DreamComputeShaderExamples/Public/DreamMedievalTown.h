#pragma once

#include "DreamPipelineActor.h"
#include "MedievalTownRules.h"
#include "DreamMedievalTown.generated.h"

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamMedievalTown : public ADreamPipelineActor
{
    GENERATED_BODY()
public:
    ADreamMedievalTown();

    UPROPERTY(EditAnywhere, Category="Town") TArray<FTownStroke> Strokes;
    UPROPERTY(EditAnywhere, Category="Town|Brush") ETownBrush Brush = ETownBrush::Road;
    UPROPERTY(EditAnywhere, Category="Town|Brush", meta=(ClampMin="0",ClampMax="8")) int32 NewWindows = 3;
    UPROPERTY(EditAnywhere, Category="Town|Brush", meta=(ClampMin="0",ClampMax="240")) float NewFoundationHeight = 65;
    UPROPERTY(VisibleAnywhere, Transient, Category="Town") int32 SelectedId = INDEX_NONE;
    UPROPERTY(VisibleAnywhere, Transient, Category="Town") FString BrushMessage;
    UPROPERTY(VisibleAnywhere, Transient, Category="Town") int32 RoadJunctions = 0;
    UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category="Town|Traffic") int32 RoadRevision = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Town|Traffic") bool bMarketLayout = false;
    const FTownRoadNetwork& GetRoadNetwork() const { return RoadNetwork; }
    int32 GetRoadRevision() const { return RoadRevision; }
    UFUNCTION(BlueprintCallable, Category="Town|Traffic") bool InstallMarketLayout();
    UFUNCTION(BlueprintCallable, Category="Town|Traffic") bool SetMarketBridgeOpen(int32 BridgeId, bool bOpen);

    UFUNCTION(BlueprintPure, Category="Town") static double TerrainHeight(FVector2D LocalXY);
    UFUNCTION(BlueprintPure, Category="Town") static bool IsRiver(FVector2D LocalXY);
    UFUNCTION(BlueprintPure, Category="Town") static double RiverCenterX(double Y);
    UFUNCTION(BlueprintPure, Category="Town") static double RiverWidthAt(double Y);
    UFUNCTION(BlueprintPure, Category="Town") static bool IsForest(FVector2D LocalXY);
    UFUNCTION(BlueprintCallable, Category="Town") bool BeginTownStroke(ETownBrush Kind, FVector2D Point);
    UFUNCTION(BlueprintCallable, Category="Town") void ExtendTownStroke(FVector2D Point);
    UFUNCTION(BlueprintCallable, Category="Town") bool FinishTownStroke();
    UFUNCTION(BlueprintCallable, Category="Town") void CancelTownStroke();
    UFUNCTION(BlueprintCallable, Category="Town") bool SelectTownStroke(FVector2D Point);
    UFUNCTION(BlueprintCallable, Category="Town") bool SetHouseRow(int32 Windows, float FoundationHeight);
    UFUNCTION(BlueprintCallable, Category="Town") bool DeleteSelectedStroke();
    UFUNCTION(BlueprintCallable, Category="Town") bool UndoTownEdit();
    UFUNCTION(BlueprintCallable, Category="Town") bool RedoTownEdit();
#if WITH_EDITOR
    UFUNCTION(CallInEditor, Category="Town|Brush", meta=(DisplayName="Start Town Brush")) void StartTownBrush();
    virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
    virtual void PostEditUndo() override;
#endif
    bool RayToTerrain(const FVector& Origin, const FVector& Direction, FVector2D& XY) const;
    FVector GroundWorld(FVector2D P, double Above=0) const;
    const FTownStroke* Selected() const;
    bool IsDrawing() const { return bDrawing; }
    bool bSelectionTool = false;
    void ChooseBrush(ETownBrush Kind);
    bool BrushShortcut(FKey Key);
    void DrawBrush(const TOptional<FVector2D>& Hover) const;
    virtual void OnConstruction(const FTransform& Transform) override;
protected:
    virtual bool GatherSceneInputs(const FDreamPipelinePlan& Plan, FDreamPipelineInvocation& Call, bool bFull, FString& Error) override;
private:
    bool bTownDirty = true;
    bool bDrawing = false;
    FTownStroke Draft;
    double LastPreviewTime = 0;
    TArray<FTownSite> PreviousSites[5];
    FTownRoadNetwork RoadNetwork;
    TArray<TArray<FTownStroke>> UndoStack, RedoStack;
    bool Commit(TArray<FTownStroke> Edits);
    bool Restore(TArray<TArray<FTownStroke>>& From, TArray<TArray<FTownStroke>>& To);
};
