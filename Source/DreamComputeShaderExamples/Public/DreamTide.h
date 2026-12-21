#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "DreamTide.generated.h"

struct FTideState;
class UMaterialInstanceDynamic;
class UTextureRenderTarget2D;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTide : public AActor
{
    GENERATED_BODY()
public:
    ADreamTide();
    virtual void Tick(float DeltaSeconds) override;
    virtual bool ShouldTickIfViewportsOnly() const override {return true;}
    UFUNCTION(BlueprintCallable,Category="Tide") void RunCase(int32 Number);
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Tide",meta=(ClampMin="1",ClampMax="4")) int32 Scenario=1;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Tide") bool bPaused=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Tide") bool bFoam=true;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Tide") bool bCaustics=true;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Transient,Category="Tide") FString LastError;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Transient,Category="Tide") float Time=0;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Transient,Category="Tide") float Tilt=0;
    TSharedPtr<FTideState> Flow;
    float Torque=0,Helm=0,Throttle=0;
    FVector2D Splash={-100,-100};
private:
    void Setup();
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UMaterialInstanceDynamic> Optics;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> Fog;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> Light;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTideCamera : public APawn
{
    GENERATED_BODY()
public:
    ADreamTideCamera();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY() TObjectPtr<ADreamTide> Tank;
    bool bHud=true,bTour=false;
private:
    bool bCheck=false,bVideo=false;
    float Az=0,El=23,Radius=140,Timer=0;
    int32 Frame=-45;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTideHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTideMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ADreamTideMode();
};
