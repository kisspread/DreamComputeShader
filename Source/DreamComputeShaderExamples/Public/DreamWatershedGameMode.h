#pragma once

#include "DreamCursorGameMode.h"
#include "GameFramework/HUD.h"
#include "DreamWatershedGameMode.generated.h"

class ADreamWatershed;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWatershedController : public ADreamCursorPlayerController
{
    GENERATED_BODY()
public:
    virtual bool InputKey(const FInputKeyEventArgs& Event) override;
    virtual void PlayerTick(float DeltaSeconds) override;
    ADreamWatershed* River();
    bool bShowHelp=false;
    bool bInspect=false;
    TArray<int32> TileSample;
private:
    TWeakObjectPtr<ADreamWatershed> CachedRiver;
    void Camera(FName Tag);
    void Inspect();
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWatershedHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWatershedGameMode : public ADreamCursorGameMode
{
    GENERATED_BODY()
public:
    ADreamWatershedGameMode();
};
