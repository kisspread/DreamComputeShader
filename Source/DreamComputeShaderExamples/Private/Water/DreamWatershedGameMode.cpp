#include "DreamWatershedGameMode.h"
#include "DreamWatershed.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"

ADreamWatershedGameMode::ADreamWatershedGameMode()
{
    PlayerControllerClass=ADreamWatershedController::StaticClass();HUDClass=ADreamWatershedHUD::StaticClass();DefaultPawnClass=nullptr;
}
ADreamWatershed* ADreamWatershedController::River()
{
    if (!CachedRiver.IsValid()) for (TActorIterator<ADreamWatershed> It(GetWorld());It;++It) {CachedRiver=*It;break;}
    return CachedRiver.Get();
}
void ADreamWatershedController::Camera(FName Tag)
{
    for (TActorIterator<ACameraActor> It(GetWorld());It;++It)
        if (It->ActorHasTag(Tag)) {SetViewTargetWithBlend(*It,.35f);break;}
}
void ADreamWatershedController::Inspect()
{
    bInspect=!bInspect;TileSample.Reset();
    if (!bInspect) return;
    auto* S=River();
    const auto Count=S->InspectIntegers(TEXT("TileCount"));
    TileSample=S->InspectIntegers(TEXT("TileList"));
    TileSample.SetNum(Count.Num()==1?FMath::Clamp(Count[0],0,TileSample.Num()):0);
}
bool ADreamWatershedController::InputKey(const FInputKeyEventArgs& E)
{
    auto* S=River();
    if (!S || E.Event!=IE_Pressed) return Super::InputKey(E);
    const FKey K=E.Key;
    if (K==EKeys::One) {Camera(TEXT("ReachOverview"));return true;}
    if (K==EKeys::Two) {Camera(TEXT("ReachCascade"));return true;}
    if (K==EKeys::Three) {Camera(TEXT("ReachGate"));return true;}
    if (K==EKeys::Four) {Camera(TEXT("ReachFloodplain"));return true;}
    if (K==EKeys::H) {bShowHelp=!bShowHelp;return true;}
    if (K==EKeys::Tab) {Inspect();return true;}
    if (K==EKeys::G) {S->SetGateOpen(!S->bGateOpen);return true;}
    if (K==EKeys::P) {S->bRunSimulation=!S->bRunSimulation;return true;}
    if (K==EKeys::K) {S->CaptureCheckpoint();return true;}
    if (K==EKeys::J) {S->RestoreCheckpoint();return true;}
    if (K==EKeys::R || K==EKeys::B) {S->RestartReach(K==EKeys::R);return true;}
    FName Switch;
    if (K==EKeys::T) Switch=TEXT("SourceA");
    if (K==EKeys::Y) Switch=TEXT("SourceB");
    if (K==EKeys::D) Switch=TEXT("Drain");
    if (K==EKeys::L) Switch=TEXT("StageEnabled");
    if (!Switch.IsNone()) {S->Parameters.Add(Switch,S->Parameters.FindRef(Switch)==0?1.:0.);return true;}
    if (K==EKeys::Comma || K==EKeys::Period)
    {
        S->Parameters.Add(TEXT("TargetStage"),FMath::Clamp(S->Parameters.FindRef(TEXT("TargetStage"))+(K==EKeys::Period?25.:-25.),-400.,1200.));
        S->Parameters.Add(TEXT("StageEnabled"),1.);return true;
    }
    if (K==EKeys::MouseScrollUp || K==EKeys::MouseScrollDown)
    {
        if (auto* Cam=Cast<ACameraActor>(GetViewTarget()))
        {
            auto* C=Cam->GetCameraComponent();
            C->SetFieldOfView(FMath::Clamp(C->FieldOfView*(K==EKeys::MouseScrollUp?.88f:1.14f),18.f,85.f));
        }
        return true;
    }
    if (K==EKeys::LeftMouseButton)
    {
        FVector O,D; FVector2D UV;
        if (DeprojectMousePositionToWorld(O,D) && S->PickBed(O,D,UV))
        {
            if (IsInputKeyDown(EKeys::LeftAlt) || IsInputKeyDown(EKeys::RightAlt))
            {
                S->Parameters.Add(TEXT("SourceBU"),UV.X);S->Parameters.Add(TEXT("SourceBV"),UV.Y);S->Parameters.Add(TEXT("SourceB"),1);
            }
            else if (IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl))
            {
                S->Parameters.Add(TEXT("DrainU"),UV.X);S->Parameters.Add(TEXT("DrainV"),UV.Y);S->Parameters.Add(TEXT("Drain"),1);
            }
            else S->PulseAt(UV,IsInputKeyDown(EKeys::LeftShift)||IsInputKeyDown(EKeys::RightShift)?-45.f:45.f);
            return true;
        }
    }
    return Super::InputKey(E);
}
void ADreamWatershedController::PlayerTick(float Dt)
{
    Super::PlayerTick(Dt);
    auto* S=River();
    if (!S || !bInspect) return;
    const FTransform T=S->GetActorTransform();
    for (int32 Tile:TileSample)
    {
        if (Tile<0 || Tile>=384) continue;
        const FVector2D P(-1920.+(Tile%24)*160.,-1280.+(Tile/24)*160.);
        FVector Corner[4];
        for (int I=0;I<4;++I)
        {
            FVector2D C=P+FVector2D(I==1||I==2?160.:0.,I>=2?160.:0.);
            Corner[I]=T.TransformPosition(FVector(C,S->SampleBedLocal(C)+12.));
        }
        for (int I=0;I<4;++I) DrawDebugLine(GetWorld(),Corner[I],Corner[(I+1)%4],FColor(235,208,91),false,0,1,1);
    }
}
void ADreamWatershedHUD::DrawHUD()
{
    Super::DrawHUD();auto* PC=Cast<ADreamWatershedController>(PlayerOwner);auto* S=PC?PC->River():nullptr;
    if (!Canvas || !S) return;
    const auto Bit=[S](FName Key){return S->Parameters.FindRef(Key)!=0?TEXT("on"):TEXT("off");};
    const float Width=FMath::Min(Canvas->SizeX-24.f,625.f);
    DrawRect(FLinearColor(0.018f,0.038f,0.041f,0.84f),12,12,Width,(PC->bShowHelp?144:82)+(S->RiverMessage.IsEmpty()?0:18));
    FString Title=FString::Printf(TEXT("Stonewater Reach    |    Sluice %s%s"),S->bGateOpen?TEXT("open"):TEXT("closed"),
        S->bRunSimulation?TEXT(""):TEXT("    Paused"));
    if (PC->bInspect) Title+=FString::Printf(TEXT("    Tile snapshot: %d / 384"),PC->TileSample.Num());
    DrawText(Title,FLinearColor(0.98f,0.87f,0.63f),24,17,GEngine->GetMediumFont());
    DrawText(FString::Printf(TEXT("T headwater %s    Y tributary %s    D pump %s    L target %s (%.0f cm)"),
        Bit(TEXT("SourceA")),Bit(TEXT("SourceB")),Bit(TEXT("Drain")),Bit(TEXT("StageEnabled")),S->Parameters.FindRef(TEXT("TargetStage"))),
        FLinearColor(0.78f,0.94f,0.91f),24,42);
    DrawText(TEXT("G sluice    Click add water    1-4 cameras    Tab tile snapshot    H controls"),FLinearColor::White,24,64);
    if (PC->bShowHelp)
    {
        DrawText(TEXT("Shift-click withdraw    Alt-click move tributary    Ctrl-click move pump"),FLinearColor::White,24,86);
        DrawText(TEXT(", / . target level    P pause    R dry restart    B baked flow"),FLinearColor::White,24,104);
        DrawText(TEXT("K capture state    J restore    Wheel zoom"),FLinearColor::White,24,122);
    }
    if (!S->RiverMessage.IsEmpty()) DrawText(S->RiverMessage,FLinearColor(1,0.87f,0.6f),24,PC->bShowHelp?140:85);
}
