#include "DreamArchGameMode.h"
#include "DreamPipelineActor.h"
#include "Camera/CameraActor.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"

namespace
{
double ArchParam(const ADreamPipelineActor& Wall, FName Name, double Default)
{
    const double* Value = Wall.Parameters.Find(Name);
    return Value ? *Value : Default;
}
}

ADreamArchGameMode::ADreamArchGameMode()
{
    PlayerControllerClass = ADreamArchController::StaticClass();
    HUDClass = ADreamArchHUD::StaticClass();
    DefaultPawnClass = nullptr;
}

ADreamPipelineActor* ADreamArchController::Wall()
{
    if (!CachedWall.IsValid())
    {
        for (TActorIterator<ADreamPipelineActor> It(GetWorld()); It; ++It)
        {
            if (It->PipelineFile == TEXT("plugin:ArchWorkshop.dcomp"))
            {
                CachedWall = *It;
                break;
            }
        }
    }
    return CachedWall.Get();
}

bool ADreamArchController::SetArchShape(bool bOpen, float Radius, float Center, float Bow)
{
    auto* Actor = Wall();
    if (!Actor || !FMath::IsFinite(Radius) || !FMath::IsFinite(Center) || !FMath::IsFinite(Bow)) return false;
    Radius = FMath::Clamp(Radius, 70.f, 190.f);
    const float CenterLimit = 500.f - Radius;
    const auto Before = Actor->Parameters;
    Actor->Parameters.Add(TEXT("Opening"), bOpen ? 1 : 0);
    Actor->Parameters.Add(TEXT("Radius"), Radius);
    Actor->Parameters.Add(TEXT("ArchCenter"), FMath::Clamp(Center, -CenterLimit, CenterLimit));
    Actor->Parameters.Add(TEXT("Bow"), FMath::Clamp(Bow, -40.f, 40.f));
    if (Actor->UpdateInputs()) return true;
    Actor->Parameters = Before;
    return false;
}

bool ADreamArchController::MeasureWall()
{
    auto* Actor = Wall();
    return Actor && Actor->RequestNextEvents(TEXT("SurveyResult")) && Actor->RunCustomEvent(TEXT("measure"));
}

void ADreamArchController::SetCamera(FName Tag)
{
    for (TActorIterator<ACameraActor> It(GetWorld()); It; ++It)
    {
        if (It->ActorHasTag(Tag))
        {
            SetViewTargetWithBlend(*It, .3f);
            return;
        }
    }
}

bool ADreamArchController::InputKey(const FInputKeyEventArgs& Event)
{
    if (Event.Event != IE_Pressed) return Super::InputKey(Event);
    const FKey Key = Event.Key;
    if (Key == EKeys::One) { SetCamera(TEXT("ArchFront")); return true; }
    if (Key == EKeys::Two) { SetCamera(TEXT("ArchReveal")); return true; }
    if (Key == EKeys::Three) { SetCamera(TEXT("ArchBack")); return true; }
    if (Key == EKeys::V) return MeasureWall();
    auto* Actor = Wall();
    if (!Actor) return Super::InputKey(Event);
    bool Open = ArchParam(*Actor, TEXT("Opening"), 1) != 0;
    float Radius = ArchParam(*Actor, TEXT("Radius"), 130);
    float Center = ArchParam(*Actor, TEXT("ArchCenter"), 0);
    float Bow = ArchParam(*Actor, TEXT("Bow"), 0);
    if (Key == EKeys::O) Open = !Open;
    else if (Key == EKeys::Equals || Key == EKeys::Add) Radius += 20;
    else if (Key == EKeys::Hyphen || Key == EKeys::Subtract) Radius -= 20;
    else if (Key == EKeys::Left) Center -= 45;
    else if (Key == EKeys::Right) Center += 45;
    else if (Key == EKeys::B) Bow = FMath::IsNearlyZero(Bow) ? 32 : 0;
    else return Super::InputKey(Event);
    return SetArchShape(Open, Radius, Center, Bow);
}

void ADreamArchHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* PC = Cast<ADreamArchController>(PlayerOwner);
    auto* Actor = PC ? PC->Wall() : nullptr;
    if (!Actor || !Canvas) return;
    const auto& Packet=Actor->LastPacket;
    const bool Survey=Packet.Channel==TEXT("SurveyResult") && Packet.Count==1 && Packet.Bytes.Num()==16;
    DrawRect(FLinearColor(0.022f,0.033f,0.039f,0.86f), 14, 14, FMath::Min(560.f, Canvas->SizeX-28.f), Survey?98:76);
    const FString Title = FString::Printf(TEXT("Arch workshop   |   %s   |   Radius %.0f cm"),
        ArchParam(*Actor, TEXT("Opening"), 1) ? TEXT("Open") : TEXT("Sealed"), ArchParam(*Actor, TEXT("Radius"), 130));
    DrawText(Title, FLinearColor(1,0.86f,0.65f), 26, 20, GEngine->GetMediumFont());
    DrawText(TEXT("O open / seal     +/- width     Left / Right move     B bend wall"), FLinearColor::White, 26, 47);
    DrawText(TEXT("1 front     2 reveal     3 reverse     V measure geometry"), FLinearColor(0.78f,0.90f,0.92f), 26, 67);
    if (Survey)
    {
        FVector4f Values; FMemory::Memcpy(&Values,Packet.Bytes.GetData(),sizeof(Values));
        DrawText(FString::Printf(TEXT("Last survey: %.0f triangles    %.1f m²    %.2f m³"),Values.Z,Values.X,Values.Y),
            FLinearColor(0.96f,0.83f,0.65f),26,87);
    }
}
