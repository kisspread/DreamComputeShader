#pragma once

#include "DreamCursorGameMode.h"
#include "GameFramework/HUD.h"
#include "DreamTownGameMode.generated.h"

class ADreamMedievalTown;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTownController : public ADreamCursorPlayerController
{
    GENERATED_BODY()
public:
    virtual bool InputKey(const FInputKeyEventArgs& Event) override;
    virtual void PlayerTick(float DeltaTime) override;
    TWeakObjectPtr<ADreamMedievalTown> Town;
protected:
    virtual bool UsesTownBrush() const { return true; }
private:
    ADreamMedievalTown* FindTown();
    TOptional<FVector2D> GroundHit() const;
    void Zoom(float Factor);
    bool bPanning=false;
    double IvyElapsed = -1;
    FVector2D LastMouse=FVector2D::ZeroVector;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTownHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamTownGameMode : public ADreamCursorGameMode
{
    GENERATED_BODY()
public:
    ADreamTownGameMode();
};
