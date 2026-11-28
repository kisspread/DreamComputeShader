#include "DreamCursorGameMode.h"
#include "Engine/LocalPlayer.h"

void ADreamCursorPlayerController::ReceivedPlayer()
{
    Super::ReceivedPlayer();
    if (GetLocalPlayer())
    {
        SetShowMouseCursor(true);
        FInputModeGameAndUI Mode;
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        Mode.SetHideCursorDuringCapture(false);
        SetInputMode(Mode);
    }
}

ADreamCursorGameMode::ADreamCursorGameMode()
{
    PlayerControllerClass = ADreamCursorPlayerController::StaticClass();
}
