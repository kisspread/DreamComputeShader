#include "DreamCisternLab.h"
#include "DreamCisternComponent.h"
#include "DreamCisternDock.h"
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

bool UDreamCisternComponent::IsReady() const { return Runtime && Runtime->bReady; }

TSharedPtr<IDreamWaterCircuit> UDreamCisternComponent::CreateCircuit()
{
    return MakeShared<FCisternDock>();
}

void UDreamCisternComponent::Setup()
{
    Runtime=MakeShared<FCisternRuntime>();
    if (auto* Example = Cast<ADreamCisternLab>(GetOwner())) Example->Runtime = Runtime;
    auto& R=*Runtime;
    const TCHAR* Args=FCommandLine::Get();
    FParse::Value(Args,TEXT("CisternCount="),Device().TankCount);
    Device().TankCount=FMath::Clamp(Device().TankCount,1,DreamCistern::MaxTanks);
    R.bPerf=FParse::Param(Args,TEXT("CisternPerf"));
    Device().bBypass |= FParse::Param(Args,TEXT("CisternBypass"));
    R.Model.Reset(Device().TankCount,Device().bBypass);
    auto Part=[this](bool Shadow,int Priority=0)
    {
        auto* M=NewObject<UProceduralMeshComponent>(GetOwner(),NAME_None,RF_Transient|RF_DuplicateTransient);
        Parts.Add(M);
        M->SetupAttachment(GetOwner()->GetRootComponent());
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
        Device().PipelineError=TEXT("Run Scripts/Build/BuildCistern.py to build the Cistern example.");
        UE_LOG(LogTemp,Error,TEXT("%s"),*Device().PipelineError);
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
    R.Effects.Setup(R.Jet,Liquids[3],Liquids[4],Device().TankCount);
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
        Device().Valve=1;
        R.Model.Target=1;
        // All captures start with a fully wet zone and active jets. Run only the CPU model for warm-up.
        for(int i=0;i<600;++i) R.Model.Step();
    }
    Present(0);
    UE_LOG(LogTemp,Display,TEXT("CISTERN_READY tanks=%d tray=128x80 water=%.3f L"),Device().TankCount,R.Model.Initial);
}

void UDreamCisternComponent::ReloadWater()
{
    if(!Runtime || !Runtime->bReady) return;
    auto Plugin=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if(!Plugin) return;
    const FString Path=Plugin->GetBaseDir()/TEXT("DreamSource/Compute/Cistern/Cistern.dcomp");
    const bool bLoaded = Runtime->Pipeline.GetPlan()
        ? Runtime->Pipeline.LoadFile(Path,Device().PipelineError)
        : Runtime->Pipeline.LoadSharedFile(Path,Device().PipelineError);
    if (!bLoaded)
    {
        UE_LOG(LogTemp,Error,TEXT("CISTERN_COMPILE_FAILED %s"),*Device().PipelineError);
        return;
    }
    Runtime->bLogged=false;
    UE_LOG(LogTemp,Display,TEXT("CISTERN_COMPILED %s"),*Runtime->Pipeline.GetPlan()->ProgramHash);
}

void UDreamCisternComponent::UpdateFloor(double Delta,bool bReset)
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
        if(Device().PipelineError!=Error) UE_LOG(LogTemp,Error,TEXT("CISTERN_FAILED %s"),*Error);
        Device().PipelineError=Error;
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

void UDreamCisternComponent::Present(double Delta)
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

void UDreamCisternComponent::ResetWater()
{
    if(!Runtime || !Runtime->bReady) return;
    auto& R=*Runtime;
    R.Model.Reset(R.Tanks.Num(),Device().bBypass);
    R.SoundHits.Reset();
    R.SoundSteps=0;
    R.ListenUntil=R.DrainLitres=0;
    R.Effects.Clear();
    R.Accumulator=R.FloorCache=R.DroppedSeconds=R.Cooldown=0;
    R.bSleeping=true;
    Device().Valve=0;
    Device().bSupply=Device().bDrain=Device().bPaused=false;
    UpdateFloor(0,true);
    Present(0);
}

double UDreamCisternComponent::StoredLiters() const {return Runtime ? Runtime->Model.Tanks[0].Water:0;}
double UDreamCisternComponent::FloorLiters() const {return Runtime ? Runtime->Model.Grid.Volume():0;}
double UDreamCisternComponent::ContainerLiters(int32 Index) const
{
    return Runtime && Index>=0 && Index<DreamCistern::VesselCount ? Runtime->Model.Pots[Index].Water:0;
}
double UDreamCisternComponent::BalanceErrorLiters() const {return Runtime ? Runtime->Model.Error():0;}
FVector UDreamCisternComponent::ContainerLocation(int32 Index) const
{
    if(!Runtime || Index<0 || Index>=DreamCistern::VesselCount) return FVector::ZeroVector;
    const auto& V=Runtime->Model.Pots[Index];
    return GetOwner()->GetActorTransform().TransformPosition(FVector(V.Pos,V.Bottom));
}

void UDreamCisternComponent::Advance(float Delta)
{
    auto& R=*Runtime;
    const double Start=FPlatformTime::Seconds();
    auto& M=R.Model;
    M.Target=FMath::Clamp(double(Device().Valve),0.,1.);
    M.bMains=Device().bSupply;
    M.bDrain=Device().bDrain;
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
            const double Before=M.Drained;
            M.Step();
            if(M.Time<=R.ListenUntil && R.SoundSteps<12)
            {
                R.SoundHits.Append(M.Impacts);
                ++R.SoundSteps;
                R.DrainLitres+=M.Drained-Before;
            }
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

void ADreamCisternLab::SampleWater(bool bDetail,TArray<FCisternSignal>& Out) const
{
    using namespace DreamCistern;
    Out.Reset();
    if(!Runtime || !Runtime->bReady) return;
    auto& R=*Runtime;
    const auto& M=R.Model;
    const double Window=R.SoundSteps*Dt;
    const double Drain=R.DrainLitres;
    const bool Fresh=M.Time<=R.ListenUntil;
    R.SoundSteps=0; R.DrainLitres=0;
    R.ListenUntil=bDetail && !bPaused ? M.Time+.2 : 0.;
    if(!bDetail || bPaused || !Fresh || R.bSleeping) R.SoundHits.Reset();
    if(bPaused || R.bSleeping || M.bRemote) return;
    const FTransform& Space=GetActorTransform();
    auto Emit=[&](FVector P,FVector N,FName Kind,FName Medium,double Speed,double Rate,double Fill)
    {
        if(Rate>0.) Out.Add({Space.TransformPosition(P),Space.TransformVectorNoScale(N),
            Kind,Medium,float(Speed),float(Rate),float(Fill)});
    };
    double Flow=0, Momentum=0;
    for(const FTank& Tank:M.Tanks)
    {
        Flow+=Tank.Rate; Momentum+=Tank.ExitSpeed*Tank.Rate;
        if(bDetail)
        {
            Emit(Tank.Nozzle(),FVector(Tank.Axis(),0),TEXT("Jet"),TEXT("Pipe"),Tank.ExitSpeed,Tank.Rate,Tank.Opening);
            if(FMath::Abs(M.Target-Tank.Opening)>.001)
                Emit(Tank.Nozzle(),FVector::UpVector,TEXT("Valve"),TEXT("Metal"),170.,5.*Tank.Scale,Tank.Opening);
        }
    }
    if(!bDetail)
    {
        Emit(FVector(0,0,45),FVector::UpVector,TEXT("Bed"),NAME_None,Momentum/FMath::Max(.01,Flow),Flow,0.);
        return;
    }
    if(Window>0.)
    {
        for(const auto& Hit:R.SoundHits)
        {
            const bool InPot=Hit.Receiver!=INDEX_NONE;
            const double Fill=InPot ? M.Pots[Hit.Receiver].Water/M.Pots[Hit.Receiver].Capacity() :
                FMath::Clamp(Hit.Point.Z/5.,0.,1.);
            Emit(Hit.Point,FVector::UpVector,Hit.Lane>=MaxTanks ? TEXT("Spill") : TEXT("Impact"),
                InPot ? TEXT("Vessel") : TEXT("Floor"),Hit.Speed,Hit.Liters/Window,Fill);
        }
        Emit(FVector(273,-142,0),FVector::UpVector,TEXT("Drain"),TEXT("Pipe"),200.,Drain/Window,0.);
    }
    R.SoundHits.Reset();
}

double UDreamCisternComponent::OutletLitersPerSecond() const
{
    return IsReady() && !Runtime->Model.Tanks.IsEmpty() ? Runtime->Model.Tanks[0].Rate : 0;
}

bool UDreamCisternComponent::TryGetImpact(FVector& WorldPoint, float& LitersPerSecond) const
{
    if (!IsReady() || Runtime->Model.bRemote || Device().bPaused || (Runtime->bSleeping && Runtime->Model.Tanks[0].Rate <= 0))
        return false;
    const DreamCistern::FImpact* Best = nullptr;
    for (const auto& Hit : Runtime->Model.Impacts)
        if (Hit.Lane == 0 && (!Best || Hit.Liters > Best->Liters)) Best = &Hit;
    if (!Best || Best->Liters <= 0) return false;
    WorldPoint = Device().GetActorTransform().TransformPosition(Best->Point);
    LitersPerSecond = float(Best->Liters / DreamCistern::Dt);
    return true;
}
