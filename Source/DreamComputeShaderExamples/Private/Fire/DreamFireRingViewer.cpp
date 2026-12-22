#include "DreamFireRing.h"
#include "Camera/CameraComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

ADreamFireRingGameMode::ADreamFireRingGameMode()
{
    DefaultPawnClass=ADreamFireRingViewer::StaticClass();
}

ADreamFireRingViewer::ADreamFireRingViewer()
{
    PrimaryActorTick.bCanEverTick=true;
    auto* Camera=CreateDefaultSubobject<UCameraComponent>(TEXT("BrazierCamera"));
    SetRootComponent(Camera);
    Camera->AspectRatio=1.f;
    Camera->bOverrideAspectRatioAxisConstraint=true;
    Camera->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    Camera->bConstrainAspectRatio=false;
    Camera->SetFieldOfView(38.f);
    Camera->PostProcessSettings.bOverride_MotionBlurAmount=true;
    Camera->PostProcessSettings.MotionBlurAmount=0;
}

void ADreamFireRingViewer::BeginPlay()
{
    Super::BeginPlay();
    for (TActorIterator<ADreamFireRing> It(GetWorld()); It; ++It) { Lab=*It; break; }
    if (!Lab) Lab=GetWorld()->SpawnActor<ADreamFireRing>();
    const TCHAR* Args=FCommandLine::Get();
    bCheck=FParse::Param(Args,TEXT("RingCheck"));
    bFilm=FParse::Param(Args,TEXT("RingFilm"));
    bNoObstacle=FParse::Param(Args,TEXT("RingNoObstacle"));
    bAuto=bCheck || bFilm || FParse::Param(Args,TEXT("RingDemo"));
    if (bFilm || bCheck)
    {
#if WITH_EDITOR
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
#endif
        IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Validation/FireRing")),true);
    }
    MoveView();
    if (auto* PC = Cast<APlayerController>(GetController()))
    {
        FInputModeGameAndUI Mode;
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        Mode.SetHideCursorDuringCapture(false);
        PC->SetInputMode(Mode);
        PC->SetShowMouseCursor(!bAuto);
    }
}

void ADreamFireRingViewer::Reset()
{
    DemoTime=0;
    Yaw=0;
    Elevation=13;
    Distance=470;
    Lab->bInspect=false;
    Lab->bFaceCamera=true;
    Lab->bObstacle=true;
    Lab->Wind=0;
    Lab->RingOffset=FVector(0,21,35);
    Lab->RingAngles=FRotator(13,0,-19);
}

void ADreamFireRingViewer::MoveView()
{
    const FRotator View(-Elevation,Yaw,0);
    const FVector Focus=Lab->GetActorLocation()+FVector(0,0,24);
    SetActorLocationAndRotation(Focus-Distance*View.Vector(),View);
}

void ADreamFireRingViewer::Animate(float T)
{
    const auto S=[T](double A,double B) {return FMath::SmoothStep(A,B,double(T));};
    // Sweep the ring through the plume, turn it, orbit the thin sheet, then
    // withdraw it through the depth axis before returning to the opening pose.
    const double Lateral=31-54*S(.15,1.55)+27*S(1.9,2.9)-43*S(3.0,5.0)+23*S(5.3,6.85)
                        -9*S(9.3,10.6)+61*S(14.2,17.5)-5*S(17.8,19.3);
    const double Depth=5+17*S(2.4,3.4)-16*S(3.7,5.1)+40*S(14.7,15.9)-41*S(16.2,18.0);
    const double Lift=35+13*S(.6,1.5)-21*S(1.55,2.7)+11*S(2.9,4.2)+7*S(8,9)-10*S(14,15.5);
    Lab->RingOffset=FVector(Depth,Lateral,Lift);
    Lab->RingAngles=FRotator(5+21*S(2,4)+8*S(4,5)-56*S(6,9)+45*S(13,15)-18*S(16.9,19),
        0,-16-13*S(.5,1.4)+45*S(1.6,3.1)-32*S(4,5.6)+42*S(6.6,8.8)-41*S(9.3,10.9)-12*S(13,14.3)+11*S(17,19));
    Elevation=float(13+18*S(5.8,7.4)-10*S(9,10.8)+10*S(13.5,15)-18*S(17.4,19.3));
    Yaw=float(20*S(5.8,7.5)-20*S(8,9.9)-183*S(10.85,13.95)+183*S(14.45,17.2));
    Distance = float(470+66*S(9.3,10.3)-66*S(15.75,17.0));
    Lab->bInspect=T>=10.f && T<16.25f;
    Lab->bFaceCamera=!Lab->bInspect;
    if (Lab->bInspect) Lab->SheetYaw=0;
}

void ADreamFireRingViewer::Input(APlayerController& PC, float Delta)
{
    const auto Press=[&PC](const FKey& K){return PC.WasInputKeyJustPressed(K);};
    const auto Down=[&PC](const FKey& K){return PC.IsInputKeyDown(K);};
    if (Press(EKeys::R) || Press(EKeys::SpaceBar))
    {
        bAuto=!bAuto && !Press(EKeys::R);
        Reset();
        PC.SetShowMouseCursor(!bAuto);
        bHadMouse=false;
    }
    if (Press(EKeys::H)) Lab->ReloadPipeline();
    if (bAuto) return;
    if (Press(EKeys::B)) Lab->bInspect=!Lab->bInspect;
    if (Press(EKeys::C)) Lab->bObstacle=!Lab->bObstacle;
    if (Press(EKeys::F)) Lab->bFaceCamera=!Lab->bFaceCamera;
    Lab->Wind=FMath::FInterpTo(Lab->Wind,200.f*(Down(EKeys::D)-Down(EKeys::A)),Delta,8.f);
    FVector2D Mouse;
    const bool bMouse=PC.GetMousePosition(Mouse.X,Mouse.Y);
    const FVector2D Drag=(bMouse && bHadMouse) ? Mouse-PreviousMouse : FVector2D::ZeroVector;
    bHadMouse=bMouse;
    if (bMouse) PreviousMouse=Mouse;
    const bool bShift=Down(EKeys::LeftShift) || Down(EKeys::RightShift);
    const FRotator View(-Elevation,Yaw,0);
    if (Down(EKeys::RightMouseButton))
    {
        Yaw+=0.45f*Drag.X;
        Elevation=FMath::Clamp(float(Elevation+0.30*Drag.Y),4.f,72.f);
    }
    else if (Down(EKeys::LeftMouseButton))
    {
        if (bShift)
        {
            const FQuat Rot=FQuat(View.Vector(),Drag.X*0.012)*
                FQuat(View.RotateVector(FVector::RightVector),Drag.Y*0.012)*Lab->RingAngles.Quaternion();
            Lab->RingAngles=Rot.Rotator();
        }
        else
        {
            int32 W,H;
            PC.GetViewportSize(W,H);
            const double Scale=2*Distance*FMath::Tan(FMath::DegreesToRadians(19.0))/FMath::Max(H,1);
            Lab->RingOffset+=View.RotateVector(FVector(0,Drag.X,-Drag.Y)*Scale);
        }
    }
    Yaw+=(Down(EKeys::Right)-Down(EKeys::Left))*60.f*Delta;
    Elevation=FMath::Clamp(Elevation+(Down(EKeys::Up)-Down(EKeys::Down))*42.f*Delta,4.f,72.f);
    Lab->RingAngles.Roll+=(Down(EKeys::E)-Down(EKeys::Q))*70.f*Delta;
    const float Wheel=Press(EKeys::MouseScrollUp)-Press(EKeys::MouseScrollDown);
    if (bShift) Distance=FMath::Clamp(Distance-Wheel*30.f,280.f,710.f);
    else Lab->RingOffset+=FRotator(0,Lab->SheetYaw,0).Vector()*Wheel*6;
    const auto Axis=Lab->RingAngles.Quaternion().GetUpVector();
    // Keep the bottom of the tilted ring above the drum rim.
    Lab->RingOffset.Z=FMath::Clamp(Lab->RingOffset.Z,8.0+27*Axis.Size2D(),137.0);
    const FVector XY=FVector(Lab->RingOffset.X,Lab->RingOffset.Y,0).GetClampedToMaxSize(113);
    Lab->RingOffset.X=XY.X;
    Lab->RingOffset.Y=XY.Y;
}

void ADreamFireRingViewer::Tick(float Dt)
{
    Super::Tick(Dt);
    if (!IsValid(Lab)) return;
    if (!bCheck && !bFilm)
        if (auto* PC=Cast<APlayerController>(GetController())) Input(*PC,Dt);
    if (bAuto)
    {
        Animate(bCheck || bFilm ? FMath::Max(Frame,0)/60.f : DemoTime);
        DemoTime=FMath::Fmod(DemoTime+Dt,19.3f);
    }
    if (bNoObstacle) Lab->bObstacle=false;
    MoveView();
    if ((bCheck || bFilm) && !GIsEditor)
    {
        if (Frame>=1158) { FPlatformMisc::RequestExit(false); return; }
        const bool bKey = Frame==0 || Frame==94 || Frame==169 || Frame==292 || Frame==424 ||
            Frame==532 || Frame==634 || Frame==738 || Frame==838 || Frame==946 || Frame==1054;
        if (Frame>=0 && (bFilm ? (Frame%2)==0 : bKey))
        {
            const FString Name=FString::Printf(TEXT("Validation/FireRing/%s_%04d.png"),
                bFilm ? TEXT("Film") : bNoObstacle ? TEXT("Off") : TEXT("Ring"), bFilm ? Frame/2 : Frame);
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/Name),false,false,false);
        }
        ++Frame;
    }
}
