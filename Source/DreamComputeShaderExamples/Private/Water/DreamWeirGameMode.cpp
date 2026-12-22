#include "DreamWeirGameMode.h"
#include "DreamGridSurface.h"
#include "Camera/CameraActor.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"

ADreamWeirGameMode::ADreamWeirGameMode()
{
    PlayerControllerClass=ADreamWeirController::StaticClass();
    HUDClass=ADreamWeirHUD::StaticClass();
    DefaultPawnClass=nullptr;
}
ADreamGridSurface* ADreamWeirController::FindSheet(bool bFindCloth)
{
    auto& Cached=bFindCloth?Cloth:Basin;
    if (!Cached.IsValid()) for (TActorIterator<ADreamGridSurface> It(GetWorld());It;++It)
        if (It->bVertical==bFindCloth) {Cached=*It; break;}
    return Cached.Get();
}
bool ADreamWeirController::DisturbWater(FVector2D UV)
{
    auto* Water=FindSheet(false);
    if (!Water || UV.ContainsNaN() || UV.X<0 || UV.X>1 || UV.Y<0 || UV.Y>1) return false;
    Water->Parameters.Add(TEXT("HitU"),UV.X); Water->Parameters.Add(TEXT("HitV"),UV.Y);
    const uint32 Serial=uint32(Water->Parameters.FindRef(TEXT("PulseSerial")));
    Water->Parameters.Add(TEXT("PulseSerial"),Serial+1u);
    return true;
}
bool ADreamWeirController::SetWindEnabled(bool bEnabled)
{
    auto* Sail=FindSheet(true);
    if (!Sail) return false;
    if (bEnabled==bWindEnabled) return true;
    const FName Key(TEXT("WindStrength"));
    if (!bEnabled)
    {
        SavedWindOverride.Reset();
        if (const double* Current=Sail->Parameters.Find(Key)) SavedWindOverride=*Current;
        Sail->Parameters.Add(Key,0.);
    }
    else if (SavedWindOverride.IsSet()) Sail->Parameters.Add(Key,*SavedWindOverride);
    else Sail->Parameters.Remove(Key);
    bWindEnabled=bEnabled;
    return true;
}
bool ADreamWeirController::ResetWorkshop()
{
    auto* Water=FindSheet(false); auto* Sail=FindSheet(true);
    if (!Water || !Sail) return false;
    SetWindEnabled(true);
    Water->Parameters.Remove(TEXT("PulseSerial"));
    const bool WaterOK=Water->ResetPipeline();
    return Sail->ResetPipeline() && WaterOK;
}
void ADreamWeirController::ChooseCamera(FName Tag)
{
    for (TActorIterator<ACameraActor> It(GetWorld());It;++It)
        if (It->ActorHasTag(Tag)) {SetViewTargetWithBlend(*It,.3f); break;}
}
bool ADreamWeirController::InputKey(const FInputKeyEventArgs& E)
{
    if (E.Event==IE_Pressed)
    {
        if (E.Key==EKeys::W) return SetWindEnabled(!bWindEnabled);
        if (E.Key==EKeys::R) return ResetWorkshop();
        if (E.Key==EKeys::E) return DisturbWater(FVector2D(20./63.,20./63.));
        if (E.Key==EKeys::One) {ChooseCamera(TEXT("WeirOverview")); return true;}
        if (E.Key==EKeys::Two) {ChooseCamera(TEXT("WeirBasinCamera")); return true;}
        if (E.Key==EKeys::Three) {ChooseCamera(TEXT("WeirLoomCamera")); return true;}
        if (E.Key==EKeys::LeftMouseButton)
        {
            auto* Water=FindSheet(false);
            FVector O,D; FVector2D UV; double Distance;
            if (Water && DeprojectMousePositionToWorld(O,D) && Water->IntersectRestSurface(O,D,UV,Distance))
            {
                auto* Sail=FindSheet(true); FVector2D OtherUV; double ClothDistance;
                if (Sail && Sail->IntersectRestSurface(O,D,OtherUV,ClothDistance) && ClothDistance<Distance) return true;
                return DisturbWater(UV);
            }
        }
    }
    return Super::InputKey(E);
}
void ADreamWeirHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* PC=Cast<ADreamWeirController>(PlayerOwner);
    if (!Canvas || !PC) return;
    const bool Gust=PC->IsInputKeyDown(EKeys::SpaceBar) || PC->IsInputKeyDown(EKeys::Gamepad_RightShoulder);
    DrawRect(FLinearColor(0.025f,0.036f,0.045f,0.86f),16,16,FMath::Min(558.f,Canvas->SizeX-32.f),73);
    DrawText(FString::Printf(TEXT("Dye yard     |     Wind: %s"),Gust?TEXT("gust"):PC->bWindEnabled?TEXT("breeze"):TEXT("calm")),
        FLinearColor(1,0.85f,0.60f),28,21,GEngine->GetMediumFont());
    DrawText(TEXT("Click water or E: ripple     W: wind on/off     Hold Space: gust     R: reset"),FLinearColor::White,28,46);
    DrawText(TEXT("1 courtyard     2 wash basin     3 cloth"),FLinearColor(0.76f,0.89f,0.95f),28,64);
}
