#pragma once

#include "DreamCursorGameMode.h"
#include "GameFramework/HUD.h"
#include "DreamArchGameMode.generated.h"

class ADreamPipelineActor;

/** View and edit the resident triangle mesh demonstration. */
UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamArchController : public ADreamCursorPlayerController
{
    GENERATED_BODY()
public:
    virtual bool InputKey(const FInputKeyEventArgs& Event) override;
    ADreamPipelineActor* Wall();
    UFUNCTION(BlueprintCallable, Category="Arch") bool SetArchShape(bool bOpen, float Radius, float Center, float Bow);
    UFUNCTION(BlueprintCallable, Category="Arch") bool MeasureWall();
private:
    TWeakObjectPtr<ADreamPipelineActor> CachedWall;
    void SetCamera(FName Tag);
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamArchHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamArchGameMode : public ADreamCursorGameMode
{
    GENERATED_BODY()
public:
    ADreamArchGameMode();
};
