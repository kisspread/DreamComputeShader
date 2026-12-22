#include "DreamCisternDock.h"
#include "DreamCisternComponent.h"
#include "DreamCisternProps.h"
#include "DreamCisternRuntime.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

struct FSpillDetail
{
    FDreamPipelineGPU Impact;
    UProceduralMeshComponent *Reserve=nullptr,*Cargo=nullptr,*Rotor=nullptr,*Mist=nullptr;
    UProceduralMeshComponent *Fill[2]{},*Ripple[2]{};
    UTextureRenderTarget2D* Atlas=nullptr;
    FVector2D Position={105,-66},Velocity={0,0};
    double Z=0,Spin=0,Active=0,Debt=0;
    bool bReady=false,bCold=true;
    FVector4f Hits[8];
    FSpillDetail(){for(auto& Hit:Hits) Hit=FVector4f(0,0,0,0);}
    float Seed=0;
    int32 N=0;
    void Sample(const DreamCistern::FModel& M)
    {
        for(const auto& H:M.Impacts)
        {
            if(H.Point.X< -33 || H.Point.X>119 || FMath::Abs(H.Point.Y)>55 || H.Point.Z>73) continue;
            if(N>=4)break;
            Hits[2*N]=FVector4f(H.Point.X,H.Point.Y,H.Point.Z,H.Liters*60.);
            Hits[2*N+1]=FVector4f(H.Horizontal.X,H.Horizontal.Y,H.Speed,float(H.Lane));
            ++N;
        }
    }
};

void FCisternDock::Install(ADreamReservoirDevice& Lab)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    View=MakeShared<FSpillDetail>();
    auto& D=*View;
    auto Make=[&](int Order=0)
    {
        auto* Part=NewObject<UProceduralMeshComponent>(&Lab,NAME_None,RF_Transient|RF_DuplicateTransient);
        Device.Parts.Add(Part);
        Part->SetupAttachment(Lab.GetRootComponent());
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCastShadow(Order==0);
        Part->SetTranslucentSortPriority(Order);
        Part->RegisterComponent();
        return Part;
    };
    const FVector Origin(430,-80,0);
    auto* Body=Make();auto* Glass=Make(5);auto* Wheel=Make();
    auto* Plant=LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/Cistern/M_Plant.M_Plant"));
    auto* Pane=LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/Cistern/M_Glass.M_Glass"));
    BuildCisternTank(Body,Glass,Wheel,Plant,Pane);
    Body->SetRelativeLocation(Origin);
    Glass->SetRelativeLocation(Origin);
    Wheel->SetRelativeLocation(Origin+FVector(88,22,64));
    D.Reserve=Make(1);
    D.Reserve->SetRelativeLocation(Origin+FVector(0,0,45));
    DreamCistern::BuildTankLiquid(D.Reserve,Device.Liquids[0],Device.Liquids[1]);
    // Shared unit jets are stretched between the pipe tip and the current
    // waterline. Only delivered quantities drive their cross-sectional area.
    for(int n=0;n<2;++n)
    {
        D.Ripple[n]=Make(3);
        auto* Wet=UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/Cistern/M_Liquid.M_Liquid")),&Lab);
        Wet->SetScalarParameterValue(TEXT("Kind"),2);
        Wet->SetVectorParameterValue(TEXT("Hit"),FLinearColor(.5f,.5f,.92f,0));
        Device.Liquids.Add(Wet);
        DreamCistern::BuildCisternDisc(D.Ripple[n],Wet);
        D.Fill[n]=Make(3);
        DreamCistern::FDynamicWaterMesh Column;
        for(int j=0;j<=12;++j)for(int k=0;k<=16;++k)
        {
            const double t=j/12.,u=k/16.;
            const double Angle=UE_DOUBLE_TWO_PI*u;
            FVector N(FMath::Cos(Angle),FMath::Sin(Angle),0);
            int i=Column.Vertices.Add(N*((1.-.34*t)*(1.+.05*FMath::Sin(3*Angle+t*8.)))-FVector::UpVector*t);
            Column.Normals.Add(N);
            Column.UV.Add({u,t});
            if(j && k)Column.Quad(i-18,i-1,i,i-17);
        }
        Column.Apply(D.Fill[n]);
        D.Fill[n]->SetMaterial(0,Device.Liquids[3]);
    }
    D.Cargo=Make(); D.Rotor=Make();
    BuildReclaimWorks(Make(),D.Cargo,D.Rotor,Plant);
    D.Rotor->SetRelativeLocation({348,-114,44});
    D.Mist=Make(4);
    D.Mist->SetVisibility(false);
    auto* Spray=LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamSimulation/Examples/Reclaim/M_Spray.M_Spray"));
    const auto Plugin=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if(Spray && D.Impact.LoadSharedFile(Plugin->GetBaseDir()/TEXT("DreamSource/Compute/Reclaim/Impact.dcomp"),Lab.PipelineError))
    {
        D.Atlas=NewObject<UTextureRenderTarget2D>(&Lab,NAME_None,RF_Transient);
        Device.DetailAtlas=D.Atlas;
        D.Atlas->bSupportsUAV=true;
        D.Atlas->AddressX=D.Atlas->AddressY=TA_Clamp;
        D.Atlas->Filter=TF_Nearest;
        D.Atlas->ClearColor=FLinearColor::Transparent;
        D.Atlas->InitCustomFormat(128,64,PF_FloatRGBA,true);
        D.Atlas->UpdateResourceImmediate(true);
        auto* Mat=UMaterialInstanceDynamic::Create(Spray,&Lab);
        Device.Liquids.Add(Mat);
        Mat->SetTextureParameterValue(TEXT("Cloud"),D.Atlas);
        DreamCistern::FDynamicWaterMesh Sprites;
        for(int32 i=0;i<8192;++i)
        {
            const int32 Start=Sprites.Vertices.Num();
            for(int k:{0,1,3,2})
            {
                double x=k&1,y=k>>1;
                Sprites.Vertices.Add(FVector(0,x-.5,y-.5));
                Sprites.Normals.Add(FVector::UpVector);
                Sprites.UV.Add({((i%128)+.25+x*.5)/128.,((i/128)+.25+y*.5)/64.});
            }
            Sprites.Quad(Start,Start+1,Start+2,Start+3);
        }
        Sprites.Apply(D.Mist);
        D.Mist->SetBoundsScale(350);
        D.Mist->SetMaterial(0,Mat);
        D.bReady=true;
    }
    else
    {
        if(!Spray) Lab.PipelineError=TEXT("Run BuildReclaim.py");
        UE_LOG(LogTemp,Error,TEXT("RECLAIM_FX %s"),*Lab.PipelineError);
    }
    Reset(Lab);
}
void FCisternDock::Reset(ADreamReservoirDevice& Lab)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    auto& D=*View;
    Lab.ResetWater();
    auto& M=Device.Runtime->Model;
    Initial=M.Initial;
    bRemote=false; DetailSteps=FloorSteps=0;
    Effluent=InAir=InTray=InPots=Flow=Captured=CrateZ=Travel=0;
    D.Spin=D.Z=D.Active=D.Debt=D.Seed=0;D.N=0;D.bCold=true;
    D.Position=FVector2D(105,-66); D.Velocity=FVector2D::ZeroVector;
    D.Mist->SetVisibility(false);
    Lab.SetActorHiddenInGame(false);
}
void FCisternDock::SetRemote(ADreamReservoirDevice& Lab,bool Far)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    if(Far==bRemote)return;
    auto& R=*Device.Runtime;
    R.Model.ChangeResolution(Far);
    bRemote=Far;
    R.Effects.Clear();
    View->bCold=true;View->Active=View->Debt=0;
    Lab.SetActorHiddenInGame(Far);
    if(!Far) Device.UpdateFloor(0,true);
}
double FCisternDock::Accept(ADreamReservoirDevice& Lab,double Litres)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    auto& M=Device.Runtime->Model;
    auto& T=M.Tanks[0];
    const double L=FMath::Clamp(Litres,0.,FMath::Max(0.,T.MaxWater()-T.Water));
    T.Water+=L;M.Added+=L;
    return L;
}
double FCisternDock::OnSite(const ADreamReservoirDevice& Lab) const
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    const auto& M=Device.Runtime->Model;
    return M.Accounted()-M.Drained-M.OverEdge;
}
void FCisternDock::Drag(ADreamReservoirDevice& Lab,int32 Pot,FVector2D Point)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    auto& M=Device.Runtime->Model;
    M.Held=Pot;
    if(Pot>0 && Pot<DreamCistern::VesselCount) M.MovePot(Pot,Point);
}
void FCisternDock::Step(ADreamReservoirDevice& Lab)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    auto& R=*Device.Runtime;
    auto& M=R.Model;
    auto& D=*View;
    M.Target=FMath::Clamp(double(Lab.Valve),0.,1.);
    M.bMains=false; M.bDrain=Lab.bDrain;
    const double Previous=M.Drained+M.OverEdge;
    M.Step();
    Effluent+=M.Drained+M.OverEdge-Previous;
    Captured=M.Caught;
    Flow=M.Tanks[0].Rate;
    InAir=M.AirLiters();
    InPots=0;
    for(const auto& Pot:M.Pots)InPots+=Pot.Water;
    if(bRemote){InTray=M.Bulk;return;}
    R.Effects.Advance(M);
    D.N=0;D.Sample(M);
    if(!M.bFloorActive)return;
    ++FloorSteps;
    const double Depth=M.Grid.Depth(D.Position);
    const double Free=FMath::Max(0.,Depth-1.4);
    D.Z=FMath::Lerp(D.Z,Free,.18);
    CrateZ=D.Z;
    const FVector2D Local=M.Grid.Velocity(D.Position);
    D.Velocity=FMath::Lerp(D.Velocity,Local,.083)*FMath::Clamp(Depth/1.4,0.,1.);
    D.Position+=D.Velocity*DreamCistern::Dt;
    for(const auto& Pot:M.Pots)
    {
        const auto Delta=D.Position-Pot.Pos;
        if(Delta.Size()<Pot.Radius+26.) D.Position=Pot.Pos+Delta.GetSafeNormal()*(Pot.Radius+26.);
    }
    D.Position.X=FMath::Clamp(D.Position.X,-92.,289.);
    D.Position.Y=FMath::Clamp(D.Position.Y,-166.,166.);
    Travel=FVector2D::Distance(D.Position,FVector2D(105,-66));
}
void FCisternDock::Present(ADreamReservoirDevice& Lab,double Dt,double Reservoir,double ToSource,double ToReserve,bool Pumping,bool High)
{
    auto& Device = *CastChecked<UDreamCisternComponent>(Lab.GetReservoir());
    auto& D=*View;
    auto& M=Device.Runtime->Model;
    if(bRemote)return;
    if(Dt>0)
    {
        Device.Present(Dt);
        InTray=M.Grid.Volume();
    }
    D.Reserve->SetVisibility(Reservoir>.02);
    D.Reserve->SetRelativeScale3D({1,1,FMath::Max(.01,Reservoir*1000./(130*156))});
    for(int n=0;n<2;++n)
    {
        const double Rate=n?ToReserve:ToSource;
        const FVector Tip=n?FVector(430,-142,188):FVector(-200,-25,189);
        const double Surface=n?45.+Reservoir*1000./(130.*156.):M.Tanks[0].Surface();
        const double Length=Tip.Z-Surface;
        D.Fill[n]->SetVisibility(Rate>.02 && Length>0);
        D.Ripple[n]->SetVisibility(Rate>.02);
        const double Radius=FMath::Clamp(FMath::Sqrt(Rate*1000./(UE_DOUBLE_PI*430.)),1.,7.);
        D.Fill[n]->SetRelativeLocation(Tip);
        D.Fill[n]->SetRelativeScale3D(FVector(Radius,Radius,FMath::Max(.1,Length+.5)));
        D.Ripple[n]->SetRelativeLocation({Tip.X,Tip.Y,Surface+.24});
        const double R=FMath::Min(n?14.:29.,2.8*Radius+3.+1.8*FMath::Cos(M.Time*13));
        D.Ripple[n]->SetRelativeScale3D({R,R,1});
    }
    if(Pumping)D.Spin+=Dt*495.;
    D.Rotor->SetRelativeRotation(FRotator(D.Spin,0,0));
    D.Cargo->SetRelativeLocationAndRotation(FVector(D.Position,D.Z),
        FRotator(FMath::Sin(M.Time*3)*FMath::Min(D.Z,3.),-13.+Travel*.34,0));
    if(!D.bReady || Dt<=0)return;
    if(D.N && High)D.Active=.78;
    else D.Active=FMath::Max(0.,D.Active-Dt);
    if(!High || D.Active<=0)
    {
        D.bCold=true; D.Debt=0;D.Mist->SetVisibility(false);return;
    }
    D.Debt+=Dt;
    if(D.Debt+1.e-7<1./30.) return;
    const double Slice=FMath::Min(D.Debt,1./30.);
    D.Debt=FMath::Min(.066,D.Debt-Slice);
    TArray<FDreamPipelineInvocation> Calls;
    if(D.bCold){Calls.AddDefaulted_GetRef().Trigger=TEXT("clear");D.bCold=false;}
    auto& C=Calls.AddDefaulted_GetRef();
    C.Trigger=TEXT("impact");
    C.ExternalTextures.Add(TEXT("Sprites"),D.Atlas);
    auto& I=C.Uploads.AddDefaulted_GetRef();
    I.Name=TEXT("Inlets");
    FVector4f Control(float(D.N),float(Slice),D.Seed++,float(M.Grid.Depth({64,0})));
    I.Bytes.Append(reinterpret_cast<const uint8*>(&Control),sizeof(Control));
    I.Bytes.Append(reinterpret_cast<const uint8*>(D.Hits),sizeof(D.Hits));
    FString Error;
    if(D.Impact.ExecuteBatch(MoveTemp(Calls),Error)){D.Mist->SetVisibility(true); ++DetailSteps;}
    else
    {
        D.bReady=false;D.Mist->SetVisibility(false);
        Lab.PipelineError=Error;
        UE_LOG(LogTemp,Error,TEXT("RECLAIM_FAILED %s"),*Error);
    }
}
