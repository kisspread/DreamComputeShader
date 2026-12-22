#include "DreamMarketGameMode.h"
#include "DreamTownTraffic.h"
#include "DreamMedievalTown.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"

ADreamMarketGameMode::ADreamMarketGameMode()
{
    PlayerControllerClass=ADreamMarketController::StaticClass();
    HUDClass=ADreamMarketHUD::StaticClass();
}
ADreamTownTraffic* ADreamMarketController::Traffic()
{
    if (!Crowd.IsValid()) for (TActorIterator<ADreamTownTraffic> It(GetWorld()); It; ++It) { Crowd=*It; break; }
    return Crowd.Get();
}
bool ADreamMarketController::InputKey(const FInputKeyEventArgs& E)
{
    auto* Sim=Traffic();
    if (!Sim) return Super::InputKey(E);
    if (E.Event==IE_Pressed)
    {
        if (E.Key==EKeys::Five)
        {
            if (Sim->Town) Sim->Town->CancelTownStroke();
            bPicking=true; return true;
        }
        if (E.Key==EKeys::One || E.Key==EKeys::Two || E.Key==EKeys::Three || E.Key==EKeys::Four) bPicking=false;
        if (E.Key==EKeys::B || E.Key==EKeys::J)
        {
            const int32 Id=E.Key==EKeys::B?10:11;
            Sim->SetCrossing(Id,!Sim->CrossingOpen(Id)); return true;
        }
        if (E.Key==EKeys::F) { Sim->PickNextVillager(); return true; }
        if (E.Key==EKeys::N)
        {
            Sim->RecruitVillagers(IsInputKeyDown(EKeys::LeftShift)||IsInputKeyDown(EKeys::RightShift)?16:1); return true;
        }
        if (E.Key==EKeys::X) {Sim->RetireTracked(); return true;}
    }
    if (bPicking && E.Key==EKeys::LeftMouseButton)
    {
        FVector O,D;
        if (E.Event==IE_Pressed && DeprojectMousePositionToWorld(O,D)) Sim->PickFromView(O,D);
        return true;
    }
    return Super::InputKey(E);
}
void ADreamMarketHUD::DrawHUD()
{
    // This map keeps the town's original camera and construction shortcuts alongside trading controls.
    AHUD::DrawHUD();
    auto* PC=Cast<ADreamMarketController>(PlayerOwner);
    auto* Sim=PC?PC->Traffic():nullptr;
    if (!Canvas || !Sim) return;
    const TCHAR* Route=Sim->MarketDistanceCm<0 ? TEXT("Waiting for a crossing") :
        Sim->CrossingOpen(10) ? TEXT("Main bridge open") : TEXT("Detour to the upper bridge");
    const FString Tracking=Sim->PickPending()?TEXT("Picking...") :
        Sim->TrackedId ? FString::Printf(TEXT("Tracking #%lld"),Sim->TrackedId) : TEXT("Click a villager");
    const FString Title=FString::Printf(TEXT("River Market    %d residents    |    %s"),Sim->PopulationCount,*Tracking);
    const float Width=FMath::Min(Canvas->SizeX-24.f,610.f);
    DrawRect(FLinearColor(0.027f,0.032f,0.029f,0.86f),12,12,Width,Sim->Notice.IsEmpty()?98:116);
    DrawText(Title,FLinearColor(1,0.84f,0.55f),24,18,GEngine->GetMediumFont());
    DrawText(Route,FLinearColor(0.78f,0.94f,0.79f),24,40);
    DrawText(TEXT("B main bridge   J upper bridge   F cycle villager   N recruit   X retire selected"),FLinearColor::White,24,58);
    DrawText(PC->bPicking?TEXT("Hold Space to hurry   |   1-4 town brushes   |   Wheel zoom   Middle-drag pan"):
        TEXT("Left-drag paints   |   5 returns to villager selection"),FLinearColor::White,24,76);
    if (!Sim->Notice.IsEmpty()) DrawText(Sim->Notice,FLinearColor::Yellow,24,94);
}
