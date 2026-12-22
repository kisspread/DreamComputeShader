#include "DreamCisternLab.h"
#include "DreamCisternProps.h"
#include "DreamCisternRuntime.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "RHI.h"
#include "UnrealClient.h"

ADreamCisternLab::ADreamCisternLab()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickGroup=TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Tray")));
}

void ADreamCisternLab::Setup()
{
    Runtime=MakeShared<FCisternRuntime>();
    auto& R=*Runtime;
    const TCHAR* Args=FCommandLine::Get();
    FParse::Value(Args,TEXT("CisternCount="),TankCount);
    TankCount=FMath::Clamp(TankCount,1,DreamCistern::MaxTanks);
    R.bPerf=FParse::Param(Args,TEXT("CisternPerf"));
    bBypass |= FParse::Param(Args,TEXT("CisternBypass"));
    R.Model.Reset(TankCount,bBypass);
    auto Part=[this](bool Shadow,int Priority=0)
    {
        auto* M=NewObject<UProceduralMeshComponent>(this,NAME_None,RF_Transient|RF_DuplicateTransient);
        Parts.Add(M);
        M->SetupAttachment(RootComponent);
        M->SetCastShadow(Shadow);
        M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        M->SetCanEverAffectNavigation(false);
        M->SetTranslucentSortPriority(Priority);
        M->RegisterComponent();
        return M;
    };
    auto Material=[](const TCHAR* Name)
    {
        const FString Path=FString::Printf(TEXT("/DreamComputeShader/Examples/PipelineLab/Cistern/%s.%s"),Name,Name);
        return LoadObject<UMaterialInterface>(nullptr,*Path);
    };
    auto* Metal=Material(TEXT("M_Plant"));
    auto* Glass=Material(TEXT("M_Glass"));
    auto* Fluid=Material(TEXT("M_Liquid"));
    auto* Sheet=Material(TEXT("M_Flood"));
    if(!Metal || !Glass || !Fluid || !Sheet)
    {
        PipelineError=TEXT("Run Scripts/BuildCistern.py to build the Cistern example.");
        UE_LOG(LogTemp,Error,TEXT("%s"),*PipelineError);
        return;
    }
    for(int i=0;i<=4;++i)
    {
        auto* M=UMaterialInstanceDynamic::Create(Fluid,this);
        M->SetScalarParameterValue(TEXT("Kind"),float(i));
        Liquids.Add(M);
    }
    BuildCisternTray(Part(true),Metal);
    for(const auto& Tank:R.Model.Tanks)
    {
        auto* Body=Part(true);
        auto* Panes=Part(false,5);
        auto* Wheel=Part(true);
        auto* Water=Part(false,1);
        BuildCisternTank(Body,Panes,Wheel,Metal,Glass);
        DreamCistern::BuildTankLiquid(Water,Liquids[0],Liquids[1]);
        const FVector Base(Tank.Center,0);
        const FRotator Facing(0,FMath::RadiansToDegrees(Tank.Yaw),0);
        const FTransform World(Facing,Base,FVector(Tank.Scale));
        Body->SetRelativeTransform(World);
        Panes->SetRelativeTransform(World);
        Wheel->SetRelativeTransform(FTransform(Facing,World.TransformPosition(FVector(88,22,64)),FVector(Tank.Scale)));
        Water->SetRelativeLocationAndRotation(Base+FVector(0,0,45*Tank.Scale),Facing);
        R.Tanks.Add({Water,Wheel});
    }
    for(int i=0;i<DreamCistern::VesselCount;++i)
    {
        const auto& Pot=R.Model.Pots[i];
        R.Pots[i]=Part(true);
        BuildCisternVessel(R.Pots[i],Metal,Pot.Radius,Pot.Height,i);
        R.Surfaces[i]=Part(false,2);
        auto* Face=UMaterialInstanceDynamic::Create(Fluid,this);
        Face->SetScalarParameterValue(TEXT("Kind"),2.f);
        DreamCistern::BuildCisternDisc(R.Surfaces[i],Face);
    }
    R.Jet=Part(false,3);
    R.Effects.Setup(R.Jet,Liquids[3],Liquids[4],TankCount);
    R.Ground=Part(false);
    auto Target=[this]()
    {
        auto* RT=NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
        RT->ClearColor=FLinearColor::Transparent;
        RT->bSupportsUAV=true;
        RT->AddressX=RT->AddressY=TA_Clamp;
        RT->Filter=TF_Bilinear;
        RT->InitCustomFormat(256,160,PF_FloatRGBA,true);
        RT->UpdateResourceImmediate(true);
        return RT;
    };
    HeightMap=Target();
    NormalMap=Target();
    auto* Flood=UMaterialInstanceDynamic::Create(Sheet,this);
    Flood->SetTextureParameterValue(TEXT("HeightMap"),HeightMap);
    Flood->SetTextureParameterValue(TEXT("NormalMap"),NormalMap);
    Liquids.Add(Flood);
    DreamCistern::BuildFloorSheet(R.Ground,Flood);
    R.Ground->SetVisibility(false);
    R.bReady=true;
    ReloadWater();
    if (R.bPerf && !FParse::Param(Args,TEXT("CisternIdle")))
    {
        Valve=1;
        R.Model.Target=1;
        // All captures start with a fully wet zone and active jets. Run only the CPU model for warm-up.
        for(int i=0;i<600;++i) R.Model.Step();
    }
    Present(0);
    UE_LOG(LogTemp,Display,TEXT("CISTERN_READY tanks=%d tray=128x80 water=%.3f L"),TankCount,R.Model.Initial);
}

void ADreamCisternLab::ReloadWater()
{
    if(!Runtime || !Runtime->bReady) return;
    auto Plugin=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if(!Plugin) return;
    const FString Path=Plugin->GetBaseDir()/TEXT("DreamSource/Compute/Cistern/Cistern.dcs");
    if (!Runtime->Pipeline.LoadFile(Path,PipelineError))
    {
        UE_LOG(LogTemp,Error,TEXT("CISTERN_COMPILE_FAILED %s"),*PipelineError);
        return;
    }
    Runtime->bLogged=false;
    UE_LOG(LogTemp,Display,TEXT("CISTERN_COMPILED %s"),*Runtime->Pipeline.GetPlan()->ProgramHash);
}

void ADreamCisternLab::UpdateFloor(double Delta,bool bReset)
{
    auto& R=*Runtime;
    if(!R.Pipeline.GetPlan()) return;
    FDreamPipelineInvocation Call;
    Call.Trigger=bReset ? TEXT("reset"):TEXT("tick");
    Call.ExternalTextures.Add(TEXT("HeightMap"),HeightMap);
    Call.ExternalTextures.Add(TEXT("NormalMap"),NormalMap);
    if(!bReset)
    {
        Call.Scalars.Add(TEXT("Dt"),Delta);
        Call.Scalars.Add(TEXT("Clock"),R.Model.Time);
        R.Model.Grid.Pack(R.Snapshot);
        auto& Cells=Call.Uploads.AddDefaulted_GetRef();
        Cells.Name=TEXT("Cells");
        Cells.Bytes.Append(reinterpret_cast<const uint8*>(R.Snapshot.GetData()),R.Snapshot.Num()*sizeof(FVector4f));
        auto& Hulls=Call.Uploads.AddDefaulted_GetRef();
        Hulls.Name=TEXT("Hulls");
        for(const auto& V:R.Model.Pots)
        {
            const FVector4f Row(float(V.Pos.X),float(V.Pos.Y),float(V.Radius-1.5),float(V.Bottom+V.Height));
            Hulls.Bytes.Append(reinterpret_cast<const uint8*>(&Row),sizeof(Row));
        }
    }
    FString Error;
    TArray<FDreamPipelineInvocation> Batch;
    Batch.Add(MoveTemp(Call));
    if(!R.Pipeline.ExecuteBatch(MoveTemp(Batch),Error))
    {
        if(PipelineError!=Error) UE_LOG(LogTemp,Error,TEXT("CISTERN_FAILED %s"),*Error);
        PipelineError=Error;
        return;
    }
    if(!bReset)
    {
        ++R.Updates;
        if(!R.bLogged)
        {
            UE_LOG(LogTemp,Display,TEXT("CISTERN_FLOOD\n%s"),*R.Pipeline.DumpLastSubmission());
            R.bLogged=true;
        }
    }
}

void ADreamCisternLab::Present(double Delta)
{
    auto& R=*Runtime;
    for(int i=0;i<R.Tanks.Num();++i)
    {
        const auto& T=R.Model.Tanks[i];
        R.Tanks[i].Wheel->SetRelativeRotation(FRotator(T.Opening*300,FMath::RadiansToDegrees(T.Yaw),0));
        R.Tanks[i].Water->SetRelativeScale3D(FVector(T.Scale,T.Scale,T.Surface()-45*T.Scale));
    }
    for(int i=0;i<DreamCistern::VesselCount;++i)
    {
        const auto& V=R.Model.Pots[i];
        R.Pots[i]->SetRelativeLocationAndRotation(FVector(V.Pos,V.Bottom),FRotator(0,V.Heading,0));
        R.Surfaces[i]->SetVisibility(V.Water>.03);
        auto* Top=CastChecked<UMaterialInstanceDynamic>(R.Surfaces[i]->GetMaterial(0));
        Top->SetScalarParameterValue(TEXT("Clock"),float(R.Model.Time));
        Top->SetVectorParameterValue(TEXT("Hit"),FLinearColor(float(.5+.5*V.Hit.X/V.Radius),
            float(.5+.5*V.Hit.Y/V.Radius),float(V.Agitation),0.f));
        const double Radius=(V.Radius-1.5)*(.75+.25*(V.Level()-1.5)/(V.Height-1.5));
        R.Surfaces[i]->SetRelativeScale3D(FVector(Radius,Radius,1));
        R.Surfaces[i]->SetRelativeLocation(FVector(V.Pos,V.Bottom+V.Level()));
    }
    for(const auto& M:Liquids) M->SetScalarParameterValue(TEXT("Clock"),float(R.Model.Time));
    R.Ground->SetVisibility(R.Model.bFloorActive);
    if(R.Model.bFloorActive) UpdateFloor(Delta,false);
    R.Effects.Render(R.Jet,R.Model);
}

void ADreamCisternLab::ResetWater()
{
    if(!Runtime || !Runtime->bReady) return;
    auto& R=*Runtime;
    R.Model.Reset(R.Tanks.Num(),bBypass);
    R.Effects.Clear();
    R.Accumulator=R.FloorCache=R.DroppedSeconds=R.Cooldown=0;
    R.bSleeping=true;
    Valve=0;
    bSupply=bDrain=bPaused=false;
    UpdateFloor(0,true);
    Present(0);
}

double ADreamCisternLab::StoredLiters() const {return Runtime ? Runtime->Model.Tanks[0].Water:0;}
double ADreamCisternLab::FloorLiters() const {return Runtime ? Runtime->Model.Grid.Volume():0;}
double ADreamCisternLab::ContainerLiters(int32 Index) const
{
    return Runtime && Index>=0 && Index<DreamCistern::VesselCount ? Runtime->Model.Pots[Index].Water:0;
}
double ADreamCisternLab::BalanceErrorLiters() const {return Runtime ? Runtime->Model.Error():0;}
FVector ADreamCisternLab::ContainerLocation(int32 Index) const
{
    if(!Runtime || Index<0 || Index>=DreamCistern::VesselCount) return FVector::ZeroVector;
    const auto& V=Runtime->Model.Pots[Index];
    return GetActorTransform().TransformPosition(FVector(V.Pos,V.Bottom));
}

void ADreamCisternLab::Tick(float Delta)
{
    Super::Tick(Delta);
    if(!FApp::CanEverRender() || GUsingNullRHI || GetNetMode()==NM_DedicatedServer ||
        (!GetWorld()->IsGameWorld() && GetWorld()->WorldType!=EWorldType::Editor)) return;
    if(!Runtime) Setup();
    auto& R=*Runtime;
    if(!R.bReady || DriveCircuit(Delta) || bPaused) return;
    const double Start=FPlatformTime::Seconds();
    auto& M=R.Model;
    M.Target=FMath::Clamp(double(Valve),0.,1.);
    M.bMains=bSupply;
    M.bDrain=bDrain;
    const double MaxDelta=DreamCistern::Dt*6;
    R.DroppedSeconds+=FMath::Max(0.,R.Accumulator+Delta-MaxDelta);
    R.Accumulator=FMath::Min(MaxDelta,R.Accumulator+Delta);
    const int32 Count=FMath::FloorToInt((R.Accumulator+1.e-8)/DreamCistern::Dt);
    R.Accumulator=FMath::Max(0.,R.Accumulator-Count*DreamCistern::Dt);
    const bool Driven=M.Target!=M.Tanks[0].Opening || (M.Target>0 && M.Tanks[0].Surface()>64.00001) ||
        !M.Flight.IsEmpty() || (M.bDrain && M.bFloorActive) ||
        (M.bMains && M.Tanks[0].Water<M.Tanks[0].MaxWater()) || M.Held!=INDEX_NONE;
    if(Driven)
    {
        R.bSleeping=false;
        R.Cooldown=M.bFloorActive ? 9. : 1.5;
    }
    else R.Cooldown-=Count*DreamCistern::Dt;
    if (Count && !R.bSleeping)
    {
        for(int i=0;i<Count;++i)
        {
            M.Step();
            R.Effects.Advance(M);
        }
        Present(Count*DreamCistern::Dt);
        if((R.Frame%12)==0) R.FloorCache=FloorLiters();
        if(!Driven && R.Cooldown<=0 && (!M.bFloorActive || ((R.Frame%30)==0 && M.Grid.IsStill())))
        {
            R.bSleeping=true;
            R.FloorCache=FloorLiters();
        }
    }
    ++R.Frame;
    const double MS=(FPlatformTime::Seconds()-Start)*1000.;
    R.SolverMS=FMath::Lerp(R.SolverMS,MS,.1);
    if(R.bPerf && R.Frame==402 && !GIsEditor)
    {
        const FString Name=FString::Printf(TEXT("Validation/Cistern/Bank%d%s.png"),R.Tanks.Num(),M.Target>0?TEXT("Open"):TEXT("Idle"));
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/Name),false,false,false);
    }
    if(R.bPerf && R.Frame>90 && R.Frame<=390)
    {
        R.Timings.Add(MS);
        if(R.Frame==390)
        {
            R.Timings.Sort();
            UE_LOG(LogTemp,Display,TEXT("CISTERN_COST tanks=%d samples=300 GTmedian=%.5f GTp95=%.5f updates=%d errorL=%.9g dropped=%.6f"),
                R.Tanks.Num(),R.Timings[149],R.Timings[284],R.Updates,M.Error(),R.DroppedSeconds);
        }
    }
}
