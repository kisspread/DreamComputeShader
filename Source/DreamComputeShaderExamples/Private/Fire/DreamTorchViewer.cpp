#include "DreamTorchViewer.h"
#include "DreamFluidTorch.h"
#include "Camera/CameraComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "GameFramework/PlayerInput.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

ADreamTorchGameMode::ADreamTorchGameMode()
{
    DefaultPawnClass = ADreamTorchViewer::StaticClass();
}

ADreamTorchViewer::ADreamTorchViewer()
{
    PrimaryActorTick.bCanEverTick = true;
    auto* Lens = CreateDefaultSubobject<UCameraComponent>(TEXT("Orbit camera"));
    SetRootComponent(Lens);
    Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
    Lens->PostProcessSettings.MotionBlurAmount = 0.0f;
    Lens->AspectRatio = 1.f;
    Lens->bOverrideAspectRatioAxisConstraint = true;
    Lens->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    Lens->SetFieldOfView(33.5f);
    Lens->bConstrainAspectRatio = false;
}

void ADreamTorchViewer::BeginPlay()
{
    Super::BeginPlay();
    for (TActorIterator<ADreamFluidTorch> It(GetWorld()); It; ++It)
    {
        Torch = *It;
        break;
    }
    if (!Torch) Torch = GetWorld()->SpawnActor<ADreamFluidTorch>();
    Anchor = Torch->GetActorLocation();
    bFilm = FParse::Param(FCommandLine::Get(),TEXT("TorchFilm"));
    bCheck = FParse::Param(FCommandLine::Get(),TEXT("TorchCheck"));
    bDemo = bFilm || bCheck || FParse::Param(FCommandLine::Get(),TEXT("TorchDemo"));
    bGrid = FParse::Param(FCommandLine::Get(),TEXT("TorchGrid"));
    bStill = FParse::Param(FCommandLine::Get(),TEXT("TorchStill"));
    if (bGrid)
    {
        bDemo = false;
        Elevation = 44;
        Distance = 1150;
        TArray<ADreamFluidTorch*> Group;
        for (int32 i = 0; i < 20; ++i)
        {
            auto* Instance = i == 0 ? Torch.Get() : GetWorld()->SpawnActor<ADreamFluidTorch>();
            Group.Add(Instance);
            Instance->SetActorLocation(Anchor+FVector((i/5-1.5)*176, (i%5-2)*118, 0));
        }
        const bool bSeparate = FParse::Param(FCommandLine::Get(), TEXT("TorchSeparate"));
        if (!bSeparate && !ADreamFluidTorch::BindBatch(Group))
            UE_LOG(LogTemp,Error,TEXT("Unable to initialize TorchFlow array"));
        UE_LOG(LogTemp,Display,TEXT("TorchFlow | 20 torches, 5 x 4, %s"), bSeparate ? TEXT("separate") : TEXT("batched"));
    }
    if (bFilm || bCheck || bStill)
    {
#if WITH_EDITOR
        if (GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
#endif
        IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Validation/TorchFlow")), true);
    }
    PositionView();
    UE_LOG(LogTemp,Display,TEXT("TorchFlow | drag LMB: move, RMB: orbit, wheel: zoom, B: field, F: billboard, H: reload DCS, Space: demo, R: reset"));
}

void ADreamTorchViewer::PositionView()
{
    const FRotator Look(-Elevation,Orbit,0);
    const FVector Focus = Anchor + FVector(0,0,2.3);
    SetActorLocationAndRotation(Focus-Look.Vector()*Distance,Look);
    const FVector Right = Look.RotateVector(FVector::RightVector);
    if (!bGrid) Torch->SetActorLocation(Anchor + Right*Offset.X + FVector::UpVector*Offset.Y);
}

void ADreamTorchViewer::Demo(float T)
{
    auto Ease = [T](double A, double B) { return float(FMath::SmoothStep(A, B, double(T))); };
    // Hold a hero view, pull the wick through the moving gas, then reveal the sheet.
    Orbit = 24*Ease(1,4)-24*Ease(4,6.5);
    Distance = 230-17*Ease(0,4)+17*Ease(4,6);
    Offset.X = -19*Ease(5.1,5.6)+34*Ease(5.6,6.28)-36*Ease(6.28,7.45)+39*Ease(7.45,8.06)-18*Ease(8.06,9.12);
    Offset.Y = -6*Ease(5.1,5.6)+14*Ease(5.6,6.3)-17*Ease(6.3,7.3)+28*Ease(7.3,7.93)-19*Ease(7.93,9.1);
    Torch->bInspect = T >= 11 && T < 18.62f;
    Torch->bFaceCamera = true;
    const float Side = 94*Ease(14.4,16.13)-94*Ease(16.26,17.96);
    Torch->DemoYaw = Side;
    Elevation = 20;
    if (!Torch->bInspect) Torch->DemoYaw.Reset();
}

void ADreamTorchViewer::Control(APlayerController& PC, float Dt)
{
    const auto Press = [&PC](const FKey& Key){ return PC.WasInputKeyJustPressed(Key); };
    const auto Held = [&PC](const FKey& Key){ return PC.IsInputKeyDown(Key); };
    if (Press(EKeys::SpaceBar) || Press(EKeys::R))
    {
        bDemo = !bDemo && !Press(EKeys::R);
        Elapsed = 0;
        Offset = FVector2D::ZeroVector;
        Orbit = 0;
        Elevation = 20;
        Distance = 230;
        Torch->bFaceCamera = true;
        Torch->bInspect = false;
        Torch->bEnableLight = true;
        Torch->bEmbers = true;
        Torch->Wind = 0;
        Torch->DemoYaw.Reset();
    }
    if (Press(EKeys::H)) Torch->ReloadDCS();
    if (bDemo) return;
    if (Press(EKeys::B)) Torch->bInspect = !Torch->bInspect;
    if (Press(EKeys::F)) Torch->bFaceCamera = !Torch->bFaceCamera;
    if (Press(EKeys::L)) Torch->bEnableLight = !Torch->bEnableLight;
    if (Press(EKeys::E)) Torch->bEmbers = !Torch->bEmbers;
    Torch->Wind = FMath::FInterpTo(Torch->Wind,65.f*(Held(EKeys::D)-Held(EKeys::A)),Dt,8.f);
    float X=0,Y=0;
    if (PC.PlayerInput)
    {
        X = PC.PlayerInput->GetRawKeyValue(EKeys::MouseX);
        Y = PC.PlayerInput->GetRawKeyValue(EKeys::MouseY);
    }
    if (Held(EKeys::LeftMouseButton))
    {
        Offset.X = FMath::Clamp(Offset.X+0.15*X,-50.0,50.0);
        Offset.Y = FMath::Clamp(Offset.Y+0.15*Y,-10.0,31.0);
    }
    else
    {
        Offset *= FMath::Exp(-5.f*Dt);
    }
    if (Held(EKeys::RightMouseButton))
    {
        Orbit += X*0.34f;
        Elevation = FMath::Clamp(Elevation+Y*0.29f,0.f,89.f);
    }
    Orbit += (Held(EKeys::Right)-Held(EKeys::Left))*60*Dt;
    Elevation = FMath::Clamp(Elevation+(Held(EKeys::Up)-Held(EKeys::Down))*45*Dt,0.f,89.f);
    Distance = FMath::Clamp(Distance+(Press(EKeys::MouseScrollDown)-Press(EKeys::MouseScrollUp))*14,88.f,430.f);
}

void ADreamTorchViewer::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!IsValid(Torch)) return;
    if (!bFilm && !bCheck && !bGrid && !bStill)
    {
        if (auto* PC = Cast<APlayerController>(GetController())) Control(*PC,DeltaSeconds);
    }
    if (bDemo)
    {
        const float T = bFilm || bCheck ? Frame/60.f : Elapsed;
        Demo(FMath::Max(0.f,T));
        Elapsed += DeltaSeconds;
        if (Elapsed >= 20.5f && !bFilm && !bCheck) Elapsed = 0;
    }
    PositionView();
    if (bStill)
    {
        if (Frame == 90)
        {
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
                TEXT("Validation/TorchFlow/Grid.png")),false,false,false);
        }
        if (++Frame > 94) FPlatformMisc::RequestExit(false);
    }
    else if (bFilm || bCheck)
    {
        if (Frame >= 1230)
        {
            FPlatformMisc::RequestExit(false);
            return;
        }
        const bool bKey = Frame==0 || Frame==115 || Frame==195 || Frame==293 || Frame==355 ||
            Frame==468 || Frame==483 || Frame==593 || Frame==765 || Frame==932 || Frame==970 || Frame==1194;
        if (Frame >= 0 && (bFilm || bKey))
        {
            const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() /
                FString::Printf(TEXT("Validation/TorchFlow/Torch_%04d.png"),Frame));
            FScreenshotRequest::RequestScreenshot(File,false,false,false);
        }
        ++Frame;
    }
}
