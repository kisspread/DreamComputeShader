#include "DreamTide.h"
#include "DreamPipelineGPU.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"
#include "RHICommandList.h"
#include "RenderingThread.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

// Offscreen DX12 runs can omit the wait normally supplied by Present.
// Keep a bounded window of graphics work. The render thread only waits for
// the oldest marker, never for the one just issued. No game-thread flush.
struct FTidePacer
{
    FGPUFenceRHIRef Pending[3];
    uint32 Cursor=0;
    void Advance(FRHICommandListImmediate& Cmd)
    {
        auto& Old=Pending[Cursor];
        if(Old && !Old->Poll())
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(Tide_WaitForOldestFrame);
            Old->Wait(Cmd,Cmd.GetGPUMask());
        }
        Old=RHICreateGPUFence(TEXT("Tide.Offscreen"));
        Cmd.WriteGPUFence(Old);
        Cursor=(Cursor+1)%UE_ARRAY_COUNT(Pending);
    }
};

struct FTideState
{
    FDreamPipelineGPU GPU;
    TSharedPtr<FTidePacer,ESPMode::ThreadSafe> Pacer;
    double Debt=0;
    uint32 StepIndex=0;
    uint32 Generation=0, LastPacket=0, LastCounts[3]={};
    int32 PendingSound=0;
    bool bListening=false;
    bool bDense=false,bAudit=false,bSecondary=true;
    int32 Previous=0;
    bool bReady=false;
};
ADreamTide::ADreamTide()
{
    PrimaryActorTick.bCanEverTick=true;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("TankOrigin")));
}
void ADreamTide::SplashAt(FVector2D Position)
{
    if(!Position.ContainsNaN() && Position.X>=0 && Position.X<=1 && Position.Y>=0 && Position.Y<=1)
        Splash=FVector2D(Position.X*80.,Position.Y*40.);
}
void ADreamTide::RunCase(int32 Number)
{
    Scenario=FMath::Clamp(Number,1,4);
    if(Flow){Flow->Previous=0; ++Flow->Generation;}
    Time=Tilt=Torque=Helm=Throttle=0;
    Splash=FVector2D(-100,-100);
    bPaused=false;
}
void ADreamTide::EndPlay(const EEndPlayReason::Type Reason)
{
    if(Flow) ++Flow->Generation;
    OnAcoustics.Clear();
    Super::EndPlay(Reason);
}

static void ListenToTide(ADreamTide& Tank, FTideState& S, FDreamPipelineInvocation& Request)
{
    ++S.PendingSound;
    Request.Events.Add(TEXT("Acoustics"),[Weak=TWeakObjectPtr<ADreamTide>(&Tank),State=TWeakPtr<FTideState>(Tank.Flow),
        Generation=S.Generation,Step=S.StepIndex](FDreamPipelineEvents&& Data)
    {
        const auto Current=State.Pin();
        if(!Current) return;
        --Current->PendingSound;
        auto* Owner=Weak.Get();
        if(!Owner || Owner->bPaused || Current->Generation!=Generation || Current->StepIndex-Step>18 ||
            !Current->bReady || Step<=Current->LastPacket) return;
        uint32 Values[12];
        if(Data.Bytes.Num()!=sizeof(Values) || !Data.Error.IsEmpty())
        {
            UE_LOG(LogTemp,Warning,TEXT("TIDE_SOUND_READBACK %s"),*Data.Error);
            Owner->OnAcoustics.Broadcast({});
            return;
        }
        FMemory::Memcpy(Values,Data.Bytes.GetData(),sizeof(Values));
        constexpr float Units=1.f/(32768.f*4096.f);
        FTideAcoustics Frame;
        Frame.Step=Step;
        Frame.Motion=FMath::Sqrt(Values[0]*Units);
        Frame.Impact=FMath::Sqrt(Values[1]*Units);
        Frame.Aeration=Values[2]*Units;
        if(Current->Previous==2)
            Frame.Walls=FVector2f(Values[6]*Units,Values[7]*Units);
        else if(Current->Previous==4)
        {
            FMemory::Memcpy(&Frame.Churn,Values+6,sizeof(float));
            Frame.Stern=FVector2f(Values[7]&65535u,Values[7]>>16)/65535.f;
        }
        if(Values[3]>0)
            Frame.Centre=FVector2f(float(Values[4])/Values[3],float(Values[5])/Values[3]);
        const float Hz=72.f/float(Step-Current->LastPacket);
        Frame.LaunchRate=(Values[8]-Current->LastCounts[0])*Hz;
        Frame.LandingRate=(Values[9]-Current->LastCounts[1])*Hz;
        Frame.BubbleRate=(Values[10]-Current->LastCounts[2])*Hz;
        FMemory::Memcpy(Current->LastCounts,Values+8,sizeof(Current->LastCounts));
        Current->LastPacket=Step;
        FMemory::Memcpy(&Frame.Immersion,Values+11,sizeof(float));
        Owner->OnAcoustics.Broadcast(Frame);
    });
}
void ADreamTide::Setup()
{
    Flow=MakeShared<FTideState>();
    const auto Plug=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    const auto Path=Plug->GetBaseDir()/TEXT("DreamSource/Compute/Tide/Tide.dcomp");
    auto* M=LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/Tide/M_Tide.M_Tide"));
    if(!M){ LastError=TEXT("Missing M_Tide");return; }
    if(!Flow->GPU.LoadSharedFile(Path,LastError)) return;
    auto RT=[this](int X,int Y)
    {
        auto* Tex=NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
        Tex->bSupportsUAV=true;
        Tex->AddressX=Tex->AddressY=TA_Clamp;
        Tex->Filter=TF_Bilinear;
        Tex->ClearColor=FLinearColor::Transparent;
        Tex->InitCustomFormat(X,Y,PF_FloatRGBA,true);
        Tex->UpdateResourceImmediate(true);
        return Tex;
    };
    Fog=RT(1600,640);
    Light=RT(480,240);
    Optics=UMaterialInstanceDynamic::Create(M,this);
    Optics->SetTextureParameterValue(TEXT("Liquid"),Fog);
    Optics->SetTextureParameterValue(TEXT("Flux"),Light);
    // The enclosing mesh sends a camera ray into the volume per screen pixel.
    auto* Room=NewObject<UStaticMeshComponent>(this,NAME_None,RF_Transient|RF_DuplicateTransient);
    Room->SetupAttachment(GetRootComponent());
    Room->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
    Room->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Room->SetCastShadow(false);
    Room->SetRelativeScale3D(FVector(500));
    Room->SetMaterial(0,Optics);
    Room->RegisterComponent();
    const auto* Args=FCommandLine::Get();
    if(GetWorld()->IsGameWorld() && FParse::Param(Args,TEXT("RenderOffscreen")) &&
        !FParse::Param(Args,TEXT("TideUnpaced")) && GDynamicRHI->GetInterfaceType()==ERHIInterfaceType::D3D12)
        Flow->Pacer=MakeShared<FTidePacer,ESPMode::ThreadSafe>();
    Flow->bDense=FParse::Param(Args,TEXT("TideDense"));
    Flow->bAudit=FParse::Param(Args,TEXT("TideAudit"));
    Flow->bSecondary=!FParse::Param(Args,TEXT("TideNoSecondary"));
    UE_LOG(LogTemp,Display,TEXT("TIDE_CONFIG paced=%d dense=%d whitewater=%d audit=%d"),
        Flow->Pacer.IsValid(),Flow->bDense,Flow->bSecondary,Flow->bAudit);
    Flow->bReady=true;
    LastError.Empty();
    UE_LOG(LogTemp,Display,TEXT("TIDE_READY FLIP 204800 / 80x40x40"));
}
void ADreamTide::Tick(float Dt)
{
    Super::Tick(Dt);
    if(IsRunningCommandlet() || !FApp::CanEverRender() || (GetWorld()->WorldType!=EWorldType::Editor && !GetWorld()->IsGameWorld())) return;
    if(!Flow)
    {
        Setup();
        if(!LastError.IsEmpty()) UE_LOG(LogTemp,Error,TEXT("TIDE_INIT %s"),*LastError);
    }
    auto& S=*Flow;
    if(!S.bReady) return;
    bool Reset=S.Previous!=Scenario;
    if(Reset)
    {
        S.Previous=Scenario; S.Debt=Time=Tilt=0; S.StepIndex=0;
        UE_LOG(LogTemp,Display,TEXT("TIDE_CASE %d"),Scenario);
    }
    const bool Moving=!bPaused && GetWorld()->IsGameWorld();
    const bool Listen=Moving && OnAcoustics.IsBound();
    if(Reset || Listen!=S.bListening)
    {
        ++S.Generation;
        S.bListening=Listen;
        if(Reset){S.LastPacket=0; FMemory::Memzero(S.LastCounts);}
        if(OnAcoustics.IsBound()) OnAcoustics.Broadcast({});
    }
    constexpr double Step=1./72.;
    // Preserve substep debt across hitches. Never submit more than four steps
    // in a frame. After a long suspension, bound recovery to half a second.
    if(Moving && !Reset) S.Debt=FMath::Min(.5,S.Debt+Dt);
    const uint32 Before=S.StepIndex;

    TArray<FDreamPipelineInvocation> Batch;
    auto Call=[&](FName Stage)
    {
        auto& C=Batch.AddDefaulted_GetRef();
        C.Trigger=Stage;
        auto& Inputs=C.Uploads.AddDefaulted_GetRef();
        Inputs.Name=TEXT("Pilot");
        const FVector4f Control=Stage==TEXT("listen") ? FVector4f(FVector3f(ListenerCells),0.f) :
            FVector4f(Splash.X,Splash.Y,Helm,Throttle);
        const FVector4f Data[]={FVector4f(Scenario,Tilt,Time,float(Step)),Control,
            FVector4f(float(S.bDense),float(S.bSecondary),float(S.StepIndex),float(S.bAudit || Listen))};
        Inputs.Bytes.Append(reinterpret_cast<const uint8*>(Data),sizeof(Data));
    };
    if(Reset) Call(TEXT("reset"));
    while(Moving && S.Debt>=Step && S.StepIndex-Before<4)
    {
        S.Debt-=Step;Time=float(++S.StepIndex*Step);
        const float Rock=Scenario==2?.44f*FMath::Sin(2.45f*Time)*FMath::Min(1.f,Time):0.f;
        Tilt=FMath::Lerp(Tilt,Rock+.55f*Torque,.12f);
        if(Time>.38f || Scenario==2 || Scenario==4)
        {
            Call(TEXT("solve"));
            Splash=FVector2D(-100,-100);
        }
    }
    if(!Batch.IsEmpty())
    {
        Call(TEXT("surface"));
        Batch.Last().ExternalTextures.Add(TEXT("LiquidAtlas"),Fog);
        Batch.Last().ExternalTextures.Add(TEXT("FluxMap"),Light);
        if(Listen && S.StepIndex/3!=Before/3 && S.PendingSound<4)
        {
            Call(TEXT("listen"));
            ListenToTide(*this,S,Batch.Last());
        }
        if(S.bAudit && S.StepIndex/36!=Before/36)
        {
            Call(TEXT("audit"));
            Batch.Last().Events.Add(TEXT("Telemetry"),[Case=Scenario,TickId=S.StepIndex](FDreamPipelineEvents&& Data)
            {
                if(Data.Bytes.Num()!=64 || !Data.Error.IsEmpty())
                {
                    UE_LOG(LogTemp,Error,TEXT("TIDE_AUDIT_FAILED %s"),*Data.Error);
                    return;
                }
                uint32 D[16];
                FMemory::Memcpy(D,Data.Bytes.GetData(),sizeof(D));
                UE_LOG(LogTemp,Display,TEXT("TIDE_STATS case=%d step=%u bricks=%u wet=%u hash=%u invalid=%u spray=%u foam=%u bubbles=%u alive=%u launched=%u landed=%u surfaced=%u submerged=%u expired=%u"),Case,TickId,D[0],D[1],D[2],D[3],D[4],D[5],D[6],D[7],D[8],D[9],D[10],D[11],D[12]);
            });
        }
        if(!S.GPU.ExecuteBatch(MoveTemp(Batch),LastError))
        {
            S.bReady=false;
            OnAcoustics.Broadcast({});
            UE_LOG(LogTemp,Error,TEXT("TIDE_FAILED %s"),*LastError);
        }
    }
    if(S.Pacer)
    {
        ENQUEUE_RENDER_COMMAND(TideFrameWindow)([Pacer=S.Pacer](FRHICommandListImmediate& Cmd){Pacer->Advance(Cmd);});
    }
    Optics->SetScalarParameterValue(TEXT("Clock"),Time);
    Optics->SetScalarParameterValue(TEXT("Tilt"),Tilt);
    Optics->SetScalarParameterValue(TEXT("White"),bFoam?1.f:0.f);
    Optics->SetScalarParameterValue(TEXT("Caustic"),bCaustics?1.f:0.f);
    Optics->SetScalarParameterValue(TEXT("Boat"),Scenario==4?1.f:0.f);
}
ADreamTideMode::ADreamTideMode()
{
    DefaultPawnClass=ADreamTideCamera::StaticClass();
    HUDClass=ADreamTideHUD::StaticClass();
}
ADreamTideCamera::ADreamTideCamera()
{
    PrimaryActorTick.bCanEverTick=true;
    auto* Cam=CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
    SetRootComponent(Cam);
    Cam->AspectRatio=1;
    Cam->bOverrideAspectRatioAxisConstraint=true;
    Cam->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    Cam->bConstrainAspectRatio=false;
    Cam->SetFieldOfView(32.f);
    auto& PP=Cam->PostProcessSettings;
    PP.bOverride_AutoExposureMethod=PP.bOverride_AutoExposureApplyPhysicalCameraExposure=true;
    PP.AutoExposureMethod=AEM_Manual;
    PP.AutoExposureApplyPhysicalCameraExposure=false;
    PP.bOverride_AutoExposureBias=PP.bOverride_MotionBlurAmount=PP.bOverride_BloomIntensity=true;
    PP.AutoExposureBias=0;PP.MotionBlurAmount=0;PP.BloomIntensity=.18f;
}
void ADreamTideCamera::SetLensDistance(float Cells)
{
    if(!FMath::IsFinite(Cells)) return;
    bTour=false;
    Radius=FMath::Clamp(Cells,13.f,230.f);
}
void ADreamTideCamera::BeginPlay()
{
    Super::BeginPlay();
    for(TActorIterator<ADreamTide> It(GetWorld());It;++It){Tank=*It;break;}
    if(!Tank) Tank=GetWorld()->SpawnActor<ADreamTide>();
    AddTickPrerequisiteActor(Tank);
    const TCHAR* Args=FCommandLine::Get();
    bCheck=FParse::Param(Args,TEXT("TideCheck"));
    bVideo=FParse::Param(Args,TEXT("TideFilm"));
    bTour=bCheck || bVideo || FParse::Param(Args,TEXT("TideTour"));
    if(FParse::Param(Args,TEXT("TideSlosh")))
    {
        Tank->RunCase(2);
        bTour=false;
    }
    bHud=!bVideo && !FParse::Param(Args,TEXT("TideClean"));
    if(bCheck || bVideo)
    {
#if WITH_EDITOR
        if(GShaderCompilingManager) GShaderCompilingManager->FinishAllCompilation();
#endif
        IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Validation/Tide")),true);
        Tank->bPaused=true;
    }
}
void ADreamTideCamera::Tick(float Dt)
{
    Super::Tick(Dt);
    if(!Tank) return;
    auto* PC=Cast<APlayerController>(GetController());
    if(PC && !bCheck && !bVideo)
    {
        auto Press=[PC](FKey K){return PC->WasInputKeyJustPressed(K);};
        auto Down=[PC](FKey K){return PC->IsInputKeyDown(K);};
        if(Press(EKeys::H)) bHud=!bHud;
        if(Press(EKeys::SpaceBar)) Tank->bPaused=!Tank->bPaused;
        if(Press(EKeys::C)) Tank->bCaustics=!Tank->bCaustics;
        if(Press(EKeys::F)) Tank->bFoam=!Tank->bFoam;
        if(Press(EKeys::T)) bTour=!bTour;
        if(Press(EKeys::R)) Tank->RunCase(Tank->Scenario);
        const FKey Cases[]={EKeys::One,EKeys::Two,EKeys::Three,EKeys::Four};
        for(int i=0;i<4;++i) if(Press(Cases[i]))
        {
            Tank->RunCase(i+1);bTour=false;Radius=i==3?89:140;El=i==3?50:23;Az=0;
        }
        Tank->Torque=Down(EKeys::E)-Down(EKeys::Q);
        Tank->Helm=Down(EKeys::D)-Down(EKeys::A);
        Tank->Throttle=Down(EKeys::W)-Down(EKeys::S);
        float X=0,Y=0;
        if(Down(EKeys::RightMouseButton)) PC->GetInputMouseDelta(X,Y);
        float Wheel=Press(EKeys::MouseScrollDown)-Press(EKeys::MouseScrollUp);
        if(X || Y || Wheel) bTour=false;
        Az+=X;
        El=FMath::Clamp(El+Y,-15.f,89.f);
        if(Wheel) SetLensDistance(Radius+Wheel*6);
        if(Press(EKeys::LeftMouseButton))
        {
            FVector O,D;
            if(PC->DeprojectMousePositionToWorld(O,D))
            {
                O/=10.;
                const FRotator Undo(0,0,FMath::RadiansToDegrees(Tank->Tilt));
                O=Undo.RotateVector(O);D=Undo.RotateVector(D);
                if(FMath::Abs(D.Z)>.001)
                {
                    const FVector P=O+D*((-12.-O.Z)/D.Z);
                    Tank->SplashAt(FVector2D((P.Y+40)/80.,(P.X+20)/40.));
                }
            }
        }
    }
    if(bCheck || bVideo) Tank->bPaused=Frame<0;
    if(!Tank->bPaused) Timer+=Dt;
    if(bTour)
    {
        if(Tank->Time>=6.5f) Tank->RunCase(Tank->Scenario%4+1);
        bool Close=Tank->Scenario==4;
        El=Close?57:23+4*FMath::Sin(Timer*.67f);
        Az=Close?12:9*FMath::Sin(Timer*.6f);
        Radius=Close?87:134;
    }
    const FVector Eye=-FRotator(-El,Az,0).Vector()*Radius*10.;
    SetActorLocationAndRotation(Eye,(-Eye).Rotation());
    // Lens.hlsl moves the virtual camera inside the tank on a close dolly.
    FVector Ear(Eye.Y*.1,Eye.X*.1,Eye.Z*.1);
    if(Radius<38)
    {
        Ear=FVector(Ear.X,Ear.Y,.001).GetSafeNormal()*FMath::Min(17.f,Radius);
        Ear.Z=-16.;
    }
    else if(Tank->Scenario==4) Ear.Z-=11.;
    Tank->ListenerCells=FRotator(FMath::RadiansToDegrees(-Tank->Tilt),0,0).RotateVector(Ear)+FVector(40,20,20);
    if((bCheck || bVideo) && !GIsEditor)
    {
        const bool Key=Frame==3 || Frame==26 || Frame==53 || Frame==84 || Frame==113 || Frame==166 || Frame==279 || Frame==355 ||
            Frame==396 || Frame==419 || Frame==458 || Frame==545 || Frame==669 || Frame==744;
        if(Frame>=0 && (bVideo || Key))
        {
            const auto Name=FString::Printf(TEXT("Validation/Tide/%s_%04d.png"),bVideo?TEXT("Film"):TEXT("Test"),Frame);
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/Name),false,false,false);
            if(Key) UE_LOG(LogTemp,Display,TEXT("TIDE_SHOT %d case=%d t=%.2f"),Frame,Tank->Scenario,Tank->Time);
        }
        if(++Frame>=(bVideo && !bTour ? 360 : 780)) FPlatformMisc::RequestExit(false);
    }
}
void ADreamTideHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* Observer=PlayerOwner?Cast<ADreamTideCamera>(PlayerOwner->GetPawn()):nullptr;
    if(!Observer || !Observer->bHud || !Observer->Tank || !Canvas) return;
    auto& T=*Observer->Tank;
    const float S=Canvas->SizeX/1440.f;
    const TCHAR* Name[]={TEXT("单侧溃坝"),TEXT("摇摆水槽"),TEXT("对向冲击"),TEXT("动力浮艇")};
    const FLinearColor Ink(.008f,.024f,.033f,.83f),Mint(.34f,.94f,.85f),Paper(.93f,.98f,1);
    DrawRect(Ink,24*S,24*S,342*S,65*S);
    DrawRect(Mint,24*S,24*S,3*S,65*S);
    DrawText(FString::Printf(TEXT("T I D E    /    0%d    %s"),T.Scenario,Name[FMath::Clamp(T.Scenario-1,0,3)]),Paper,40*S,32*S,GEngine->GetMediumFont(),1.2f*S);
    DrawText(FString::Printf(TEXT("3D FLIP    204,800     %s    %.2f s"),T.bPaused?TEXT("暂停"):Observer->bTour?TEXT("巡航"):TEXT("手动"),T.Time),Mint,40*S,60*S,GEngine->GetMediumFont(),S);
    DrawRect(Ink,24*S,Canvas->SizeY-57*S,1392*S,35*S);
    DrawText(TEXT("1–4  场景      左键  激浪      Q/E  倾斜      WASD  驾船      右键 / 滚轮  观察      F  白水      C  焦散      空格  暂停      R  重置      T  巡航      H  隐藏"),Paper,40*S,Canvas->SizeY-49*S,GEngine->GetMediumFont(),1.03f*S);
}
