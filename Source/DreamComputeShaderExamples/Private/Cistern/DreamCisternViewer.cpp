#include "DreamCisternLab.h"
#include "DreamCisternRuntime.h"
#include "Camera/CameraComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

ADreamCisternGameMode::ADreamCisternGameMode()
{
    DefaultPawnClass=ADreamCisternViewer::StaticClass();
    HUDClass=ADreamCisternHUD::StaticClass();
}

ADreamCisternViewer::ADreamCisternViewer()
{
    PrimaryActorTick.bCanEverTick=true;
    auto* Camera=CreateDefaultSubobject<UCameraComponent>(TEXT("InspectionCamera"));
    SetRootComponent(Camera);
    Camera->AspectRatio=1;
    Camera->bOverrideAspectRatioAxisConstraint=true;
    Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    Camera->bConstrainAspectRatio=false;
    Camera->SetFieldOfView(32.5f);
    Camera->PostProcessSettings.bOverride_MotionBlurAmount=true;
    Camera->PostProcessSettings.MotionBlurAmount=0;
}

void ADreamCisternViewer::BeginPlay()
{
    Super::BeginPlay();
    for(TActorIterator<ADreamCisternLab> It(GetWorld());It;++It) { Lab=*It;break; }
    if(!Lab) Lab=GetWorld()->SpawnActor<ADreamCisternLab>();
    const auto* Args=FCommandLine::Get();
    bCheck=FParse::Param(Args,TEXT("CisternCheck"));
    bFilm=FParse::Param(Args,TEXT("CisternFilm"));
    bDemo=bCheck || bFilm || FParse::Param(Args,TEXT("CisternDemo"));
    const bool Perf=FParse::Param(Args,TEXT("CisternPerf"));
    bShowPanel=!bFilm && !bCheck && !Perf;
    if (bFilm || bCheck)
    {
#if WITH_EDITOR
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
#endif
        IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Validation/Cistern")),true);
    }
    if (FParse::Param(Args,TEXT("CisternOpen"))) Lab->Valve=1;
    int32 Count=Lab->TankCount;
    FParse::Value(Args,TEXT("CisternCount="),Count);
    if(Count>1) {Distance=1100;Pitch=49;Yaw=-101;Focus=FVector(0,0,45);}
    View();
    if(auto* PC=Cast<APlayerController>(GetController()))
    {
        FInputModeGameAndUI Input;
        Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        Input.SetHideCursorDuringCapture(false);
        PC->SetInputMode(Input);
        PC->SetShowMouseCursor(!bDemo && !Perf);
    }
}

void ADreamCisternViewer::SetViewDistance(float Centimetres)
{
    if(!FMath::IsFinite(Centimetres)) return;
    bDemo=false;
    Distance=FMath::Clamp(Centimetres,285.f,6000.f);
}
void ADreamCisternViewer::View()
{
    const FRotator Look(-Pitch,Yaw,0);
    SetActorLocationAndRotation(Lab->GetActorTransform().TransformPosition(Focus)-Distance*Look.Vector(),Look);
}

void ADreamCisternViewer::Animate(float T)
{
    const auto S=[T](double A,double B){return FMath::SmoothStep(A,B,double(T));};
    const double Close=S(1.8,5.2)-S(8.8,13.6);
    Yaw=-118+14*S(0,7)+22*S(7.2,12.5)-36*S(13.5,18);
    Pitch=26+8*Close+18*S(8,12)-18*S(13.4,17.7);
    Distance=865-375*Close+130*S(10.6,13.7)-130*S(14,18);
    Focus=FVector(-32+61*Close,0,74-40*Close);
    Lab->Valve=(T<.75 || (T>=11.6 && T<14.3)) ? 0.f : 1.f;
}

void ADreamCisternViewer::HandleInput(APlayerController& PC,float Delta)
{
    const auto Press=[&](FKey K){return PC.WasInputKeyJustPressed(K);};
    const auto Down=[&](FKey K){return PC.IsInputKeyDown(K);};
    if (Press(EKeys::H)) bShowPanel=!bShowPanel;
    if (Press(EKeys::Enter))
    {
        bDemo=!bDemo;
        Elapsed=0;
        if(bDemo) Lab->ResetWater();
        PC.SetShowMouseCursor(!bDemo);
    }
    if (bDemo) return;
    if(Press(EKeys::SpaceBar)) Lab->Valve=Lab->Valve>.001f ? 0.f:1.f;
    if(Press(EKeys::One)) Lab->Valve=.25f;
    if(Press(EKeys::Two)) Lab->Valve=.50f;
    if(Press(EKeys::Three)) Lab->Valve=1.f;
    if(Press(EKeys::D)) Lab->bDrain=!Lab->bDrain;
    if(Press(EKeys::F)) Lab->bSupply=!Lab->bSupply;
    if(Press(EKeys::P)) Lab->bPaused=!Lab->bPaused;
    if(Press(EKeys::R) || Press(EKeys::G))
    {
        if(Press(EKeys::G)) Lab->bBypass=!Lab->bBypass;
        Lab->ResetWater();
    }
    if(Press(EKeys::L)) Lab->ReloadWater();
    if(Press(EKeys::V))
    {
        const bool bWide=Distance<650.f;
        Distance=bWide ? 865.f : 475.f;
        Focus=bWide ? FVector(-32,0,74) : FVector(32,0,32);
        Pitch=bWide ? 26.f:34.f;
        Yaw=-110;
    }
    FVector2D Mouse;
    const bool Valid=PC.GetMousePosition(Mouse.X,Mouse.Y);
    if(Valid && bHadMouse && Down(EKeys::RightMouseButton))
    {
        Yaw+=float((Mouse.X-Mouse0.X)*.34);
        Pitch=FMath::Clamp(float(Pitch+(Mouse.Y-Mouse0.Y)*.30),7.f,88.f);
    }
    if(Valid) Mouse0=Mouse;
    bHadMouse=Valid;
    Yaw+=Delta*48*(Down(EKeys::Right)-Down(EKeys::Left));
    Pitch=FMath::Clamp(Pitch+Delta*38*(Down(EKeys::Up)-Down(EKeys::Down)),7.f,88.f);
    const int Wheel=Press(EKeys::MouseScrollDown)-Press(EKeys::MouseScrollUp);
    if(Wheel) SetViewDistance(Distance*FMath::Pow(1.1f,float(Wheel)));

    if(!Lab->Runtime) return;
    auto& M=Lab->Runtime->Model;
    if(!Down(EKeys::LeftMouseButton)) M.Held=INDEX_NONE;
    if(!Valid || Lab->bPaused) return;
    if(Press(EKeys::LeftMouseButton))
    {
        const auto& T=M.Tanks[0];
        FVector2D Screen;
        if (PC.ProjectWorldLocationToScreen(Lab->GetActorTransform().TransformPosition(FVector(T.Center,0)+FVector(88,22,64)),Screen)
            && (Screen-Mouse).Size()<35.*860/Distance)
        {
            Lab->Valve=Lab->Valve>.001f ? 0.f : 1.f;
            return;
        }
        double Best=1.4;
        for(int i=1;i<DreamCistern::VesselCount;++i)
        {
            const auto& V=M.Pots[i];
            if (!PC.ProjectWorldLocationToScreen(Lab->ContainerLocation(i)+FVector(0,0,V.Height*.5),Screen))continue;
            int32 W,H;
            PC.GetViewportSize(W,H);
            const double Radius=V.Radius*H/(.58*Distance);
            const double D=(Screen-Mouse).Size()/FMath::Max(Radius,1.);
            if(D<Best){M.Held=i;Best=D;}
        }
    }
    if(M.Held!=INDEX_NONE)
    {
        FVector O,D;
        if(!PC.DeprojectScreenPositionToWorld(Mouse.X,Mouse.Y,O,D) || D.Z>=-.01)return;
        const double Z=Lab->ContainerLocation(M.Held).Z+M.Pots[M.Held].Height*.5;
        const FVector Local=Lab->GetActorTransform().InverseTransformPosition(O+D*((Z-O.Z)/D.Z));
        M.MovePot(M.Held,FVector2D(Local.X,Local.Y));
    }
}

void ADreamCisternViewer::Tick(float Delta)
{
    Super::Tick(Delta);
    if(!IsValid(Lab)) return;
    if(!bFilm && !bCheck)
        if(auto* PC=Cast<APlayerController>(GetController())) HandleInput(*PC,Delta);
    if(bDemo)
    {
        Animate(bFilm || bCheck ? FMath::Max(0,Frame)/60.f:Elapsed);
        Elapsed+=Delta;
        if (Elapsed>=18 && !bFilm && !bCheck){bDemo=false; if(auto* PC=Cast<APlayerController>(GetController()))PC->SetShowMouseCursor(true);}
    }
    View();
    if((bCheck || bFilm) && !GIsEditor)
    {
        if(Frame>=1080){FPlatformMisc::RequestExit(false);return;}
        const bool Key=Frame==20 || Frame==80 || Frame==135 || Frame==208 || Frame==305 ||
              Frame==430 || Frame==570 || Frame==693 || Frame==805 || Frame==1015;
        if(Frame>=0 && (bFilm?(Frame%2)==0:Key))
        {
            const FString Name=FString::Printf(TEXT("Validation/Cistern/%s_%04d.png"),
                bFilm?TEXT("Film"):TEXT("Shot"),bFilm?Frame/2:Frame);
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/Name),false,false,false);
            if (Key && Lab->Runtime)
            {
                const auto& M=Lab->Runtime->Model;
                UE_LOG(LogTemp,Display,TEXT("CISTERN_FRAME %d tank=%.3f flow=%.3f air=%.3f floor=%.3f pots=%.3f,%.3f,%.3f,%.3f bowlX=%.2f Z=%.2f error=%.9g"),
                    Frame,M.Tanks[0].Water,M.Tanks[0].Rate,M.AirLiters(),M.Grid.Volume(),
                    M.Pots[0].Water,M.Pots[1].Water,M.Pots[2].Water,M.Pots[3].Water,M.Pots[3].Pos.X,M.Pots[3].Bottom,M.Error());
            }
        }
        ++Frame;
    }
}

void ADreamCisternHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* Viewer=PlayerOwner ? Cast<ADreamCisternViewer>(PlayerOwner->GetPawn()):nullptr;
    if(!Viewer || !Viewer->bShowPanel || !Canvas || !Viewer->Lab || !Viewer->Lab->Runtime) return;
    auto& R=*Viewer->Lab->Runtime;
    auto& M=R.Model;
    const auto& T=M.Tanks[0];
    const float S=FMath::Clamp(Canvas->SizeX/1400.f,.77f,1.25f);
    const FLinearColor Ink(.009f,.025f,.039f,.88f),Teal(.15f,.90f,.88f),Paper(.88f,.94f,.97f),Gold(1.f,.60f,.15f);
    auto Label=[this,S](const FString& Text,float X,float Y,FLinearColor Color,float Scale=1.f)
    {
        DrawText(Text,Color,X*S,Y*S,GEngine->GetMediumFont(),Scale*S);
    };
    DrawRect(Ink,22*S,22*S,338*S,141*S);
    DrawRect(Teal,22*S,22*S,4*S,141*S);
    Label(FString::Printf(TEXT("TANK   01    /    %4.0f L      %s"),T.Water,Viewer->Lab->bPaused?TEXT("PAUSED"):M.bMains?TEXT("SUPPLY"):TEXT("FINITE")),41,35,Paper,1.08f);
    DrawRect(FLinearColor(.13f,.23f,.28f),41*S,63*S,296*S,5*S);
    DrawRect(Teal,41*S,63*S,296*S*float(T.Water/T.MaxWater()),5*S);
    Label(FString::Printf(TEXT("VALVE    %3.0f%%          %5.1f L/s"),T.Opening*100,T.Rate),41,79,Teal);
    Label(FString::Printf(TEXT("POT     %4.0f L      FLOOR  %4.0f L"),M.Pots[0].Water,R.FloorCache),41,104,Paper);
    Label(FString::Printf(TEXT("DRAIN  %s     OUT   %4.0f L"),M.bDrain?TEXT("OPEN"):TEXT("SHUT"),M.OverEdge+M.Drained),41,128,Gold);
    const float Bottom=Canvas->SizeY/S-59;
    DrawRect(Ink,22*S,Bottom*S,1000*S,37*S);
    Label(TEXT("SPACE  valve    1 / 2 / 3  flow    F  supply    D  drain    G  swap layout    V  close-up    P  pause    R  reset    H  hide"),36,Bottom+9,Paper,.92f);
}
