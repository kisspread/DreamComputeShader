#include "DreamLogisticsDemo.h"
#include "DreamLogistics.h"
#include "DreamStationView.h"
#include "DreamPipelineGPU.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

struct FLogisticsSession
{
    DreamLogistics::FNetwork World;
    TUniquePtr<FDreamPipelineGPU> Mirror;
    double Debt=0;
    FString Error;
    uint32 CheckedAt=0;
    void Compare()
    {
        if(!Mirror) return;
        if(!World.MatchesGPU(*Mirror,Error))
        {
            UE_LOG(LogTemp,Error,TEXT("LOGISTICS_COMPARE_FAILED %s"),*Error);
            Mirror.Reset();
            return;
        }
        CheckedAt=World.Tick();
        UE_LOG(LogTemp,Display,TEXT("LOGISTICS_PARITY tick=%u sites=%d"),CheckedAt,World.Num());
    }
};

ADreamLogisticsMode::ADreamLogisticsMode()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.bStartWithTickEnabled=true;
    DefaultPawnClass=ADreamLogisticsCamera::StaticClass();
    HUDClass=ADreamLogisticsHUD::StaticClass();
}

void ADreamLogisticsMode::InitGame(const FString& Level,const FString& Options,FString& Error)
{
    Super::InitGame(Level,Options,Error);
    // Entry has no authored spawn point. Do not change the project's maps or defaults.
    GetWorld()->SpawnActor<APlayerStart>();
    Session=MakeShared<FLogisticsSession>();
    int32 Count=4096;
    FParse::Value(FCommandLine::Get(),TEXT("LogisticsSites="),Count);
    Session->World.Reset(FMath::Clamp(Count,64,DreamLogistics::MaxSites));
    if(FApp::CanEverRender() && !GUsingNullRHI && FParse::Param(FCommandLine::Get(),TEXT("LogisticsCompare")))
    {
        Session->Mirror=MakeUnique<FDreamPipelineGPU>();
        if(!Session->World.InitGPU(*Session->Mirror,Session->Error))
        {
            UE_LOG(LogTemp,Error,TEXT("LOGISTICS_INIT_FAILED %s"),*Session->Error);
            Session->Mirror.Reset();
        }
    }
    UE_LOG(LogTemp,Display,TEXT("LOGISTICS_READY sites=%d mirror=%d"),Session->World.Num(),Session->Mirror.IsValid());
}

void ADreamLogisticsMode::Tick(float Dt)
{
    Super::Tick(Dt);
    if(!Session) return;
    auto& Lab=*Session;
    Lab.Debt+=Dt;
    // Bound catch-up work without discarding any outstanding quanta.
    for(int32 Step=0;Step<8 && Lab.Debt>=DreamLogistics::Quantum;++Step)
    {
        Lab.Debt-=DreamLogistics::Quantum;
        if(Lab.Mirror && !Lab.World.StepGPU(*Lab.Mirror,Lab.Error))
        {
            UE_LOG(LogTemp,Error,TEXT("LOGISTICS_SUBMIT_FAILED %s"),*Lab.Error);
            Lab.Mirror.Reset();
        }
        Lab.World.Step();
    }
}

namespace LogisticsPreview
{
constexpr double Spacing=3600.;
constexpr double Enter=590.;
constexpr double Exit=810.;
double SiteX(int32 Site) {return (Site-31)*Spacing;}
}

ADreamLogisticsCamera::ADreamLogisticsCamera()
{
    PrimaryActorTick.bCanEverTick=true;
    auto* Lens=CreateDefaultSubobject<UCameraComponent>(TEXT("Inspector"));
    SetRootComponent(Lens);
    Lens->AspectRatio=1;
    Lens->bOverrideAspectRatioAxisConstraint=true;
    Lens->SetAspectRatioAxisConstraint(AspectRatio_MaintainYFOV);
    Lens->bConstrainAspectRatio=false;
    Lens->SetFieldOfView(32.5f);
    auto& PP=Lens->PostProcessSettings;
    PP.bOverride_AutoExposureMethod=PP.bOverride_AutoExposureApplyPhysicalCameraExposure=true;
    PP.bOverride_AutoExposureBias=PP.bOverride_MotionBlurAmount=PP.bOverride_BloomIntensity=true;
    PP.AutoExposureMethod=AEM_Manual;
    PP.AutoExposureApplyPhysicalCameraExposure=false;
    PP.AutoExposureBias=0;
    PP.MotionBlurAmount=0;
    PP.BloomIntensity=.13f;
}

void ADreamLogisticsCamera::BeginPlay()
{
    Super::BeginPlay();
    if(!FApp::CanEverRender() || GUsingNullRHI) return;
    Stage=GetWorld()->SpawnActor<AActor>();
    auto* Root=NewObject<USceneComponent>(Stage);
    Stage->SetRootComponent(Root);
    Root->RegisterComponent();
    auto* Floor=NewObject<UStaticMeshComponent>(Stage);
    Floor->SetMobility(EComponentMobility::Movable);
    Floor->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane")));
    Floor->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,
        TEXT("/DreamComputeShader/Examples/PipelineLab/Cistern/M_ShopFloor.M_ShopFloor")));
    Floor->SetWorldScale3D(FVector(1500,1500,1));
    Floor->SetWorldLocation(FVector(0,0,-10.1));
    Floor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Floor->RegisterComponent();
    for(int I=0;I<2;++I)
    {
        auto* Light=NewObject<UDirectionalLightComponent>(Stage);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(I==0);
        Light->SetIntensity(I==0?3.5f:.7f);
        Light->SetWorldRotation(I==0?FRotator(-53,-141,0):FRotator(-28,43,0));
        Light->SetLightColor(I==0?FLinearColor(1,.91f,.78f):FLinearColor(.6f,.8f,1));
        Light->SetLightSourceAngle(3.4f);
        Light->RegisterComponent();
    }
    bCheck=FParse::Param(FCommandLine::Get(),TEXT("LogisticsCheck")) && !GIsEditor;
    if(bCheck) IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Validation/Logistics")),true);
}

void ADreamLogisticsCamera::EndPlay(const EEndPlayReason::Type Reason)
{
    if(View) {View->Release(); View.Reset();}
    if(IsValid(Stage)) Stage->Destroy();
    Super::EndPlay(Reason);
}

void ADreamLogisticsCamera::SetView(int32 Index,FLogisticsSession& Lab)
{
    if(Index==Visible) return;
    if(View)
    {
        LeftSite=Visible;
        StepAtExit=Lab.World.Tick();
        ShippedAtExit=Lab.World.Read(LeftSite).Shipped;
        View->Release();
        View.Reset();
        if (bCheck && Stage->FindComponentByClass<UProceduralMeshComponent>())
            UE_LOG(LogTemp,Error,TEXT("LOGISTICS_RELEASE_FAILED"));
        UE_LOG(LogTemp,Display,TEXT("LOGISTICS_DETACH site=%d tick=%u shipped=%u"),LeftSite,StepAtExit,ShippedAtExit);
    }
    Visible=Index;
    if(Visible!=INDEX_NONE)
    {
        Selected=Visible;
        View=MakeShared<FDreamStationView>();
        View->Build(Stage,FVector(LogisticsPreview::SiteX(Index),0,0));
        const auto& S=Lab.World.Read(Index);
        if (Index==LeftSite)
        {
            ShippedAway=S.Shipped-ShippedAtExit;
            UE_LOG(LogTemp,Display,TEXT("LOGISTICS_RETURN site=%d awayTicks=%u shippedAway=%u"),
                Index,Lab.World.Tick()-StepAtExit,ShippedAway);
        }
        if (bCheck && !Stage->FindComponentByClass<UProceduralMeshComponent>())
            UE_LOG(LogTemp,Error,TEXT("LOGISTICS_REBUILD_FAILED"));
        UE_LOG(LogTemp,Display,TEXT("LOGISTICS_ATTACH site=%d tick=%u shipped=%u water=%u"),Index,Lab.World.Tick(),S.Shipped,S.Water);
    }
}

void ADreamLogisticsCamera::Tick(float Dt)
{
    Super::Tick(Dt);
    auto* Mode=GetWorld()->GetAuthGameMode<ADreamLogisticsMode>();
    if(!IsValid(Stage) || !Mode || !Mode->Session) return;
    using namespace LogisticsPreview;
    auto& Lab=*Mode->Session;
    auto& Network=Lab.World;
    ++Frame;
    if(bCheck)
    {
        if(Frame==225) TravelX=Spacing*.5;
        if(Frame==585) TravelX=0;
        if(Frame==710) TravelX=Spacing;
        if(Frame==770) Network.CutCircuit=1;
        if(Frame==1020) {Network.CutCircuit=DreamLogistics::MaxSites; Network.bCollect=false;}
    }
    else if(auto* PC=Cast<APlayerController>(GetController()))
    {
        const auto Press=[PC](FKey Key){ return PC->WasInputKeyJustPressed(Key); };
        if(Press(EKeys::One)) TravelX=0;
        if(Press(EKeys::Two)) TravelX=Spacing;
        if(Press(EKeys::Tab)) TravelX=View?SiteX(Visible)+Spacing*.5:SiteX(Selected);
        TravelX+=1400.*Dt*(PC->IsInputKeyDown(EKeys::D)-PC->IsInputKeyDown(EKeys::A));
        TravelX=FMath::Clamp(TravelX,SiteX(20),SiteX(42));
        Yaw+=Dt*50*(PC->IsInputKeyDown(EKeys::Right)-PC->IsInputKeyDown(EKeys::Left));
        Pitch=FMath::Clamp(Pitch+Dt*42.f*(PC->IsInputKeyDown(EKeys::Up)-PC->IsInputKeyDown(EKeys::Down)),12.f,75.f);
        Distance=FMath::Clamp(Distance+40.f*(Press(EKeys::MouseScrollDown)-Press(EKeys::MouseScrollUp)),550.f,1320.f);
        if(Press(EKeys::SpaceBar)) Network.Slots=Network.Slots==24?8:Network.Slots==8?0:Network.Slots==0?32:24;
        if(Press(EKeys::X)) Network.CutCircuit=Network.CutCircuit==1?DreamLogistics::MaxSites:1;
        if(Press(EKeys::C)) Network.bCollect=!Network.bCollect;
        if(Press(EKeys::F)) Network.bPump=!Network.bPump;
        if(Press(EKeys::V)) Lab.Compare();
    }

    const int32 Nearest=31+FMath::RoundToInt(TravelX/Spacing);
    const double Radius=Visible==Nearest ? Exit : Enter;
    SetView(FMath::Abs(TravelX-SiteX(Nearest))<Radius ? Nearest:INDEX_NONE,Lab);
    if(View)
    {
        const auto& S=Network.Read(Visible);
        View->Update(double(S.Water)/DreamLogistics::CapacityL,S.Belt,S.Empty,S.Full,Network.IsPowered(Visible),
                     Network.Tick()*DreamLogistics::Quantum+Lab.Debt);
    }
    const FRotator Look(-Pitch,Yaw,0);
    SetActorLocationAndRotation(FVector(TravelX,0,73)-Look.Vector()*Distance,Look);
    if(bCheck)
    {
        if(Frame==200 || Frame==540 || Frame==670 || Frame==980 || Frame==1230)
        {
            Lab.Compare();
            const auto& S=Network.Read(31);
            UE_LOG(LogTemp,Display,TEXT("LOGISTICS_CHECK frame=%d tick=%u view=%d site31Water=%u site31Shipped=%u"),
                   Frame,Network.Tick(),Visible,S.Water,S.Shipped);
            FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/
                FString::Printf(TEXT("Validation/Logistics/Station_%04d.png"),Frame)),false,false,false);
        }
        if(Frame>=1240) FPlatformMisc::RequestExit(false);
    }
}

void ADreamLogisticsHUD::DrawHUD()
{
    Super::DrawHUD();
    auto* Camera=PlayerOwner?Cast<ADreamLogisticsCamera>(PlayerOwner->GetPawn()):nullptr;
    const auto* Mode=GetWorld()->GetAuthGameMode<ADreamLogisticsMode>();
    if(!Camera || !Canvas || !Mode || !Mode->Session) return;
    const auto& Lab=*Mode->Session;
    const auto& Net=Lab.World;
    const float Scale=FMath::Clamp(Canvas->SizeX/1440.f,.68f,1.6f);
    const float Width=Canvas->SizeX/Scale, Height=Canvas->SizeY/Scale;
    const FLinearColor Card(.009f,.018f,.032f,.90f),Paper(.91f,.97f,1),Cyan(.16f,.9f,.78f),Amber(1,.59f,.13f);
    auto Box=[&](float X,float Y,float W,float H,FLinearColor Color){ DrawRect(Color,X*Scale,Y*Scale,W*Scale,H*Scale); };
    auto Line=[&](FString Str,float X,float Y,FLinearColor Color,float Size=1.f){
        DrawText(Str,Color,X*Scale,Y*Scale,GEngine->GetMediumFont(),Scale*Size);
    };
    Box(22,21,396,91,Card);
    Box(22,21,4,91,Cyan);
    Line(FString::Printf(TEXT("TRANSFER   /   %d SITES     %05.1f s"),Net.Num(),Net.Tick()*.25),39,34,Paper,1.15f);
    Line(FString::Printf(TEXT("Power   %u / 32       Pump  %s       Pickup  %s"),Net.Slots,Net.bPump?TEXT("ON"):TEXT("OFF"),
         Net.bCollect?TEXT("ON"):TEXT("OFF")),39,62,Cyan);
    Line(FString::Printf(TEXT("Grid 1   %s     /     %s"),Net.CutCircuit==1?TEXT("OFFLINE"):TEXT("ONLINE"),
        !Lab.Error.IsEmpty()?TEXT("DCS ERROR"):Lab.Mirror?TEXT("CPU + DCS CHECK"):TEXT("CPU")),39,84,Amber);
    if (Lab.Mirror && Lab.CheckedAt)
    {
        Box(22,114,396,33,Card);
        Line(FString::Printf(TEXT("All sites matched at step %u"), Lab.CheckedAt),39,122,Cyan);
    }
    Box(Width-377,21,355,128,Card);
    const auto& S=Net.Read(Camera->Selected);
    Line(FString::Printf(TEXT("SITE %02d    /    %s"),Camera->Selected,Camera->Visible<0?TEXT("REMOTE"):TEXT("LOCAL")),
         Width-359,34,Camera->Visible<0?Amber:Cyan,1.16f);
    Line(FString::Printf(TEXT("Tank   %u L       /       Shipped   %u"),S.Water,S.Shipped),Width-359,64,Paper);
    Line(FString::Printf(TEXT("Empty   %u / 8          Full   %u / 8"),S.Empty,S.Full),Width-359,88,Paper);
    for(int32 i=0;i<8;++i) Box(Width-358+39*i,119,32,10,S.Belt&(1u<<i)?Amber:FLinearColor(.11f,.15f,.18f));
    if(Camera->LeftSite==Camera->Selected)
    {
        Box(Width-377,151,355,39,Card);
        const uint32 Away=Camera->Visible<0 ? S.Shipped-Camera->ShippedAtExit : Camera->ShippedAway;
        Line(FString::Printf(TEXT("Shipped while away    +%u"),Away),Width-359,162,Amber);
    }
    if(Camera->Visible<0)
    {
        Box(Width*.5f-212,Height*.5f-45,424,90,Card);
        Line(TEXT("NO STATION MESHES IN RANGE"),Width*.5f-167,Height*.5f-27,Paper,1.23f);
        Line(TEXT("Inventory is live.   TAB to return."),Width*.5f-143,Height*.5f+6,Cyan);
    }
    Box(22,Height-59,Width-44,37,Card);
    Line(TEXT("1 / 2   Stations      TAB   Leave / return      A D   Travel      SPACE   Power      X   Grid 1      C   Pickup      F   Pump      V   Check DCS"),41,Height-48,Paper,.96f);
}
