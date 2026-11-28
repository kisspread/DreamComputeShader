#pragma once

#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "DreamCursorGameMode.generated.h"

UCLASS()
class DREAMCOMPUTESHADER_API ADreamCursorPlayerController : public APlayerController
{
    GENERATED_BODY()

    virtual void ReceivedPlayer() override;
};

/** Optional game mode for levels that use the viewport mouse to drive a pipeline. */
UCLASS()
class DREAMCOMPUTESHADER_API ADreamCursorGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    ADreamCursorGameMode();
};
