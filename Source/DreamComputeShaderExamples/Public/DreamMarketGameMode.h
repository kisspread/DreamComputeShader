#pragma once

#include "DreamTownGameMode.h"
#include "DreamMarketGameMode.generated.h"

class ADreamTownTraffic;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamMarketController : public ADreamTownController
{
    GENERATED_BODY()
public:
    virtual bool InputKey(const FInputKeyEventArgs& Event) override;
    ADreamTownTraffic* Traffic();
    bool bPicking = true;
protected:
    virtual bool UsesTownBrush() const override { return !bPicking; }
private:
    TWeakObjectPtr<ADreamTownTraffic> Crowd;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamMarketHUD : public ADreamTownHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamMarketGameMode : public ADreamTownGameMode
{
    GENERATED_BODY()
public:
    ADreamMarketGameMode();
};
