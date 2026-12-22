#include "DreamTownGameMode.h"
#include "DreamMedievalTown.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"

ADreamTownGameMode::ADreamTownGameMode()
{
    PlayerControllerClass=ADreamTownController::StaticClass();
    HUDClass=ADreamTownHUD::StaticClass();
    DefaultPawnClass=nullptr;
}
ADreamMedievalTown* ADreamTownController::FindTown()
{
    if (!Town.IsValid()) for (TActorIterator<ADreamMedievalTown> It(GetWorld()); It; ++It) {Town=*It; break;}
    return Town.Get();
}
TOptional<FVector2D> ADreamTownController::GroundHit() const
{
    FVector O,D; FVector2D P;
    if (Town.IsValid() && DeprojectMousePositionToWorld(O,D) && Town->RayToTerrain(O,D,P)) return P;
    return {};
}
void ADreamTownController::Zoom(float Factor)
{
    if (auto* Cam=Cast<ACameraActor>(GetViewTarget()))
    {
        auto* C=Cam->GetCameraComponent();
        if (C->ProjectionMode==ECameraProjectionMode::Orthographic)
            C->SetOrthoWidth(FMath::Clamp(C->OrthoWidth*Factor,650.f,13500.f));
        else C->SetFieldOfView(FMath::Clamp(C->FieldOfView*Factor,16.f,80.f));
    }
}
bool ADreamTownController::InputKey(const FInputKeyEventArgs& E)
{
    auto* T=FindTown();
    if (!T) return Super::InputKey(E);
    const bool Down=E.Event==IE_Pressed;
    if (E.Key==EKeys::LeftMouseButton && (Down || E.Event==IE_Released))
    {
        const auto Pos=GroundHit();
        if (Down && Pos.IsSet())
        {
            if (T->bSelectionTool) T->SelectTownStroke(*Pos);
            else T->BeginTownStroke(T->Brush,*Pos);
        }
        else if (T->IsDrawing())
        {
            if (Pos.IsSet()) {T->ExtendTownStroke(*Pos); T->FinishTownStroke();}
            else T->CancelTownStroke();
        }
        return true;
    }
    if (E.Key==EKeys::MiddleMouseButton)
    {
        bPanning=Down && GetMousePosition(LastMouse.X,LastMouse.Y);
        return true;
    }
    if (Down && E.Key==EKeys::MouseScrollUp) { Zoom(0.86f); return true; }
    if (Down && E.Key==EKeys::MouseScrollDown) { Zoom(1.16f); return true; }
    if (Down && E.Key==EKeys::BackSpace && T->IsDrawing()) {T->CancelTownStroke(); return true;}
    if (Down && E.Key==EKeys::V) { IvyElapsed=0; T->Parameters.Add(TEXT("VineGrowth"),0); return true; }
    if (Down && (IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl)))
    {
        if (E.Key==EKeys::Z) { T->UndoTownEdit(); return true; }
        if (E.Key==EKeys::Y) { T->RedoTownEdit(); return true; }
    }
    if (Down && T->BrushShortcut(E.Key)) return true;
    return Super::InputKey(E);
}
void ADreamTownController::PlayerTick(float Delta)
{
    Super::PlayerTick(Delta);
    auto* T=FindTown();
    if (!T || !IsLocalController()) return;
    if (IvyElapsed>=0)
    {
        IvyElapsed+=Delta;
        T->Parameters.Add(TEXT("VineGrowth"),FMath::Min(IvyElapsed/3.,1.));
        if (IvyElapsed>=3.) IvyElapsed=-1;
    }
    FVector2D Mouse;
    if (bPanning && GetMousePosition(Mouse.X,Mouse.Y))
    {
        if (auto* Cam=Cast<ACameraActor>(GetViewTarget()))
        {
            const FVector Right=Cam->GetActorRightVector().GetSafeNormal2D(), Forward=Cam->GetActorForwardVector().GetSafeNormal2D();
            const FVector2D Move=Mouse-LastMouse;
            const FVector Pos=Cam->GetActorLocation() + (-Move.X*Right+Move.Y*Forward)*5.;
            Cam->SetActorLocation(FVector(FMath::Clamp(Pos.X,-11000.,11000.),FMath::Clamp(Pos.Y,-11000.,11000.),Pos.Z));
        }
        LastMouse=Mouse;
    }
    if (!UsesTownBrush()) return;
    const auto P=GroundHit();
    if (T->IsDrawing() && P.IsSet()) T->ExtendTownStroke(*P);
    T->DrawBrush(P);
}
void ADreamTownHUD::DrawHUD()
{
    Super::DrawHUD();
    const auto* PC=Cast<ADreamTownController>(PlayerOwner);
    const auto* T=PC?PC->Town.Get():nullptr;
    if (!T || !Canvas) return;
    static const TCHAR* const Names[]={TEXT("Road"),TEXT("Wall"),TEXT("House row")};
    const FTownStroke* S=T->Selected();
    FString Title=T->bSelectionTool?TEXT("Select stroke"):Names[int32(T->Brush)];
    if (S && S->Brush==ETownBrush::Houses)
        Title+=FString::Printf(TEXT("   |   Row %d: %d windows, floor +%.0f cm"),S->Id,S->Windows,S->FoundationHeight);
    const float BoxWidth=FMath::Min(Canvas->SizeX-24.f,620.f);
    DrawRect(FLinearColor(0.018f,0.029f,0.034f,0.86f),12,12,BoxWidth,T->BrushMessage.IsEmpty()?88:108);
    DrawText(Title,FLinearColor(1,0.82f,0.48f),24,18,GEngine->GetMediumFont());
    DrawText(TEXT("1 Road   2 Wall   3 Houses   4 Select   |   Left-drag to paint"),FLinearColor::White,24,40);
    DrawText(TEXT("[ ] Windows     - / = Floor     Delete stroke     Ctrl+Z / Ctrl+Y"),FLinearColor::White,24,58);
    DrawText(TEXT("Wheel zoom    Middle-drag pan    V regrow ivy    Backspace cancel"),FLinearColor(0.72f,0.8f,0.78f),24,76);
    if (!T->BrushMessage.IsEmpty()) DrawText(T->BrushMessage,FLinearColor::Yellow,24,96);
}
