#pragma once

#include "DreamCursorGameMode.h"
#include "GameFramework/HUD.h"
#include "DreamWeirGameMode.generated.h"

class ADreamGridSurface;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWeirController : public ADreamCursorPlayerController
{
    GENERATED_BODY()
public:
    virtual bool InputKey(const FInputKeyEventArgs& Event) override;
    UFUNCTION(BlueprintCallable, Category="Workshop") bool DisturbWater(FVector2D UV);
    UFUNCTION(BlueprintCallable, Category="Workshop") bool SetWindEnabled(bool bEnabled);
    UFUNCTION(BlueprintCallable, Category="Workshop") bool ResetWorkshop();
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Workshop") bool bWindEnabled=true;
private:
    ADreamGridSurface* FindSheet(bool bFindCloth);
    void ChooseCamera(FName Tag);
    TOptional<double> SavedWindOverride;
    TWeakObjectPtr<ADreamGridSurface> Basin, Cloth;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWeirHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamWeirGameMode : public ADreamCursorGameMode
{
    GENERATED_BODY()
public:
    ADreamWeirGameMode();
};
