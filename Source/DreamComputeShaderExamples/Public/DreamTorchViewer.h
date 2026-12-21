#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "DreamTorchViewer.generated.h"

class ADreamFluidTorch;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTorchViewer : public APawn
{
    GENERATED_BODY()
public:
    ADreamTorchViewer();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
private:
    void PositionView();
    void Demo(float T);
    void Control(APlayerController& PC, float Dt);
    UPROPERTY() TObjectPtr<ADreamFluidTorch> Torch;
    FVector Anchor;
    FVector2D Offset = FVector2D::ZeroVector;
    float Orbit = 0, Elevation = 20, Distance = 230;
    float Elapsed = -1.5f;
    bool bDemo = false;
    bool bFilm = false;
    bool bCheck = false;
    bool bGrid = false;
    bool bStill = false;
    int32 Frame = -90;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTorchGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ADreamTorchGameMode();
};
