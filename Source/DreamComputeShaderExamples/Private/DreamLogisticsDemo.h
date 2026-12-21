#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "DreamLogisticsDemo.generated.h"

struct FLogisticsSession;
class FDreamStationView;

// Standalone lab. The world clock is owned by the mode, not by the viewer
// or by any of the disposable station meshes.
UCLASS()
class ADreamLogisticsMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ADreamLogisticsMode();
    virtual void InitGame(const FString& MapName,const FString& Options,FString& Error) override;
    virtual void Tick(float Dt) override;
    TSharedPtr<FLogisticsSession> Session;
};

UCLASS()
class ADreamLogisticsCamera : public APawn
{
    GENERATED_BODY()
public:
    ADreamLogisticsCamera();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float Dt) override;
    int32 Visible = INDEX_NONE;
    int32 Selected = 31;
    int32 LeftSite = INDEX_NONE;
    uint32 ShippedAtExit = 0;
    uint32 StepAtExit = 0;
    uint32 ShippedAway = 0;
    double TravelX = 0;
private:
    TSharedPtr<FDreamStationView> View;
    UPROPERTY(Transient) TObjectPtr<AActor> Stage;
    float Pitch = 24;
    float Yaw = -110;
    float Distance = 930;
    int32 Frame = 0;
    bool bCheck = false;
    void SetView(int32 Index, FLogisticsSession& Lab);
};

UCLASS()
class ADreamLogisticsHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};
