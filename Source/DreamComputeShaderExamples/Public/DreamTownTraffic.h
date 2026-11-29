#pragma once

#include "DreamPipelineActor.h"
#include "TownTrafficRoutes.h"
#include "DreamTownTraffic.generated.h"

class ADreamMedievalTown;

/** Market journeys share the town's road topology. Individual people and selection live on the GPU. */
UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTownTraffic : public ADreamPipelineActor
{
    GENERATED_BODY()
public:
    ADreamTownTraffic();

    UPROPERTY(EditInstanceOnly, Category="Market") TObjectPtr<ADreamMedievalTown> Town;
    UPROPERTY(VisibleAnywhere, Transient, Category="Market") int32 RouteBuilds = 0;
    UPROPERTY(VisibleAnywhere, Transient, Category="Market") double MarketDistanceCm = -1;
    UPROPERTY(VisibleAnywhere, Transient, Category="Market") int64 TrackedId = 0;
    UPROPERTY(VisibleAnywhere, Transient, Category="Market") int32 PopulationCount = 0;
    UPROPERTY(VisibleAnywhere, Transient, Category="Market") int64 RefusedRecruits = 0;
    UPROPERTY(VisibleAnywhere, Transient, Category="Market") FString Notice;
    UFUNCTION(BlueprintCallable, Category="Market") void PickVillager(FVector2D LocalXY);
    void PickFromView(FVector Origin,FVector Direction);
    UFUNCTION(BlueprintCallable, Category="Market") void PickNextVillager();
    UFUNCTION(BlueprintCallable, Category="Market") void RecruitVillagers(int32 Count=1);
    UFUNCTION(BlueprintCallable, Category="Market") bool RetireTracked();
    UFUNCTION(BlueprintCallable, Category="Market") bool SetCrossing(int32 BridgeId, bool bOpen);
    UFUNCTION(BlueprintPure, Category="Market") bool CrossingOpen(int32 BridgeId) const;
    UFUNCTION(BlueprintCallable, Category="Market") bool RestartTraffic(int32 People, bool bCrowded=false);
    bool PickPending() const;
    virtual void Tick(float DeltaSeconds) override;
protected:
    virtual bool GatherSceneInputs(const FDreamPipelinePlan& Plan, FDreamPipelineInvocation& Call, bool bFull, FString& Error) override;
private:
    TWeakObjectPtr<ADreamMedievalTown> CachedTown;
    FTownTrafficRoutes Roads;
    int32 ObservedRevision = INDEX_NONE;
    uint32 PublishedVersion = 0;
    uint32 PickAcknowledged = 0;
    uint32 LastIssued = 0, LastRetiredCount = 0;
    int32 LastReceived = 0;
    bool bRequestStatus = true;
    void Pick(bool bCycle, FVector2D XY);
    void ReadStatus();
    void RequestStatus();
};
