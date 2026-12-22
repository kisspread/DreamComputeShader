#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "Adapters/DreamWaterProvider.h"
#include "DreamCisternLab.generated.h"

struct FCisternRuntime;

// Windowed CPU measurements in world space. No dependency on an audio plugin.
struct FCisternSignal
{
    FVector Point, Normal;
    FName Kind, Medium;
    float SpeedCmS, LitresPerSecond, Fill;
};

/** Kept at its original reflected path for existing levels and Blueprints. */
UCLASS(Blueprintable)
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternLab : public ADreamReservoirDevice
{
    GENERATED_BODY()
public:
    TSharedPtr<FCisternRuntime> Runtime;
    void SampleWater(bool bDetail, TArray<FCisternSignal>& Out) const;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternViewer : public APawn
{
    GENERATED_BODY()
public:
    ADreamCisternViewer();
    UFUNCTION(BlueprintCallable,Category="Cistern") void SetViewDistance(float Centimetres);
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY() TObjectPtr<ADreamCisternLab> Lab;
    bool bShowPanel=true;
private:
    void Animate(float Time);
    void HandleInput(APlayerController& PC,float Delta);
    void View();
    FVector Focus=FVector(-32,0,75);
    float Yaw=-116,Pitch=26,Distance=848,Elapsed=0;
    FVector2D Mouse0=FVector2D::ZeroVector;
    bool bHadMouse=false,bDemo=false,bCheck=false,bFilm=false;
    int32 Frame=-70;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ADreamCisternGameMode();
};
