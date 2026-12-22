#include "DreamCisternModel.h"

namespace DreamCistern
{
double FTank::Discharge(double TargetOpening, bool bMains, double& Added)
{
    // Above a slowly varying free surface, approximate a vented, short outlet.
    // Opening varies effective area. The contraction factor and speed loss are separate.
    Opening += FMath::Clamp(TargetOpening-Opening,-Dt*3.,Dt*3.);
    const double Area = 130.*156.*Scale*Scale;
    const double Head = FMath::Max(0., Surface()-64.*Scale);
    ExitSpeed = .87*FMath::Sqrt(2.*Gravity*Head);
    const double JetArea = .79*UE_DOUBLE_PI*FMath::Square(8.*Scale)*Opening;
    const double Out = FMath::Min(Area*Head, JetArea*ExitSpeed*Dt)/1000.;
    Water -= Out;
    if (bMains)
    {
        const double Refill = FMath::Min(MaxWater()-Water,90.*Dt*FMath::Pow(Scale,2.5));
        Water += Refill;
        Added += Refill;
    }
    Rate = Out/Dt;
    return Out;
}

double FVessel::Capacity() const
{
    // Frustum with base radius 0.75 times the inner lip radius.
    return UE_DOUBLE_PI*FMath::Square(Radius-1.5)*(Height-1.5)*((1.+.75+.75*.75)/3.)/1000.;
}

double FVessel::Level() const
{
    const double R=FMath::Pow(.421875+.578125*FMath::Clamp(Water/Capacity(),0.,1.),1./3.);
    return 1.5+(Height-1.5)*4.*(R-.75);
}

double FVessel::Draft() const
{
    // One litre of fresh water weighs about one kg. Water carried inside is ballast.
    return (MassKg+Water)*1000./(.76*UE_DOUBLE_PI*Radius*Radius);
}

void FModel::Reset(int32 Count, bool bBypass)
{
    Grid.Reset();
    Bulk=0; bRemote=false;
    Tanks.Reset();
    Flight.Reset();
    Impacts.Reset();
    Initial=Added=Drained=OverEdge=Caught=Spilled=Time=Target=0;
    Held=INDEX_NONE;
    bMains=bDrain=bFloorActive=false;
    for (int32 i=0;i<FMath::Clamp(Count,1,MaxTanks);++i)
    {
        FTank& Tank=Tanks.AddDefaulted_GetRef();
        Tank.Center=FVector2D(-200,0);
        if (i)
        {
            const double Sign=i<=10 ? -1. : 1.;
            Tank.Scale=.31;
            Tank.Center=FVector2D(-267+59*((i-1)%10),Sign*169.);
            Tank.Yaw=-Sign*UE_DOUBLE_HALF_PI;
        }
        Tank.Water=Tank.MaxWater();
        Initial+=Tank.Water;
    }
    for (int32 dx : {-1,1}) for (int32 dy : {-1,1})
        Grid.SetSolidDisc(FVector2D(-200+60*dx,73*dy),7.);
    auto Place=[this](int32 i,double x,double y,double r,double h,double kg)
    {
        FVessel& Pot=Pots[i];
        Pot=FVessel{};
        Pot.Pos=FVector2D(x,y);
        Pot.Radius=r;
        Pot.Height=h;
        Pot.MassKg=kg;
    };
    Place(0,24,bBypass?-92:0,44,31,16.);
    Pots[0].bFixed=true;
    Grid.SetSolidDisc(Pots[0].Pos,42.);
    Place(1,96,23,25,14,1.6);
    Place(2,13,75,22,20,6.5);
    Pots[2].Heading=90;
    Place(3,142,-21,17,9,.34);
    Flight.Reserve(480);
    Impacts.Reserve(96);
}

FVector2D FModel::WeirAxis(int32 Port)
{
    static const FVector2D Axes[Weirs] = {
        FVector2D(.9510565,.309017), FVector2D(-.173648,.984808),
        FVector2D(.642788,-.766044), FVector2D(-.927184,-.374607)};
    return Axes[Port];
}

void FModel::Land(FParcel Jet)
{
    const FVector Before=Jet.Point;
    Jet.Point+=Jet.Speed*Dt-FVector(0,0,Gravity*Dt*Dt*.5);
    Jet.Speed.Z-=Gravity*Dt;
    Jet.Age+=Dt;
    const FVector2D XY(Jet.Point.X,Jet.Point.Y);
    const double FloorZ=bRemote ? Bulk/256. : Grid.Depth(XY);
    int32 Receiver=Jet.Inside;
    double Highest=FloorZ;
    for(int32 i=0;Jet.Inside==INDEX_NONE && i<VesselCount;++i)
    {
        const auto& V=Pots[i];
        const double Rim=V.Bottom+V.Height;
        if (Rim<=Highest || Before.Z<Rim || Jet.Point.Z>Rim) continue;
        const FVector At=FMath::Lerp(Before,Jet.Point,(Before.Z-Rim)/(Before.Z-Jet.Point.Z));
        if ((FVector2D(At.X,At.Y)-V.Pos).SizeSquared() < FMath::Square(V.Radius-1.5))
        {
            Receiver=i;
            Highest=Rim;
        }
    }
    const FVector2D Vxy(Jet.Speed.X,Jet.Speed.Y);
    if (Receiver!=INDEX_NONE)
    {
        auto& V=Pots[Receiver];
        // Crossing the aperture is not the same as reaching the liquid.
        // Keep falling until the water surface or tapered inside wall is hit.
        const double Fill=V.Bottom+V.Level();
        const double AtZ=FMath::Clamp((Jet.Point.Z-V.Bottom-1.5)/(V.Height-1.5),0.,1.);
        const double InsideRadius=(V.Radius-1.5)*(.75+.25*AtZ);
        if (Jet.Point.Z>Fill && (XY-V.Pos).SizeSquared()<FMath::Square(InsideRadius))
        {
            Jet.Inside=Receiver;
            Flight.Add(Jet);
            return;
        }
        V.Hit=(XY-V.Pos).GetClampedToMaxSize(.87*InsideRadius);
        V.Agitation=FMath::Min(1.,V.Agitation+Jet.Liters*1.1);
        V.Pending+=Jet.Liters;
        Caught+=Jet.Liters;
        if (!V.bFixed && Held!=Receiver)
            V.Velocity+=(Vxy-V.Velocity)*FMath::Min(.15,Jet.Liters*.24/(V.MassKg+V.Water));
        Jet.Point=FVector(V.Pos+V.Hit,Fill);
    }
    else if (FMath::Abs(XY.X)>320 || FMath::Abs(XY.Y)>200)
    {
        OverEdge+=Jet.Liters;
        return;
    }
    else if (Jet.Point.Z<=FloorZ)
    {
        Jet.Point.Z=FloorZ;
        // Transfer a fraction of the horizontal momentum. Falling water spreads via pressure.
        if(bRemote) Bulk+=Jet.Liters;
        else Grid.Add(XY,Jet.Liters,Vxy.GetClampedToMaxSize(210),FMath::Max(9.,Jet.Radius*2.));
        bFloorActive=true;
    }
    else
    {
        Flight.Add(Jet);
        return;
    }
    Impacts.Add({Jet.Point,Vxy,Jet.Liters,Jet.Speed.Size(),Jet.Lane,Receiver});
}

void FModel::Bound(int32 Index)
{
    auto& V=Pots[Index];
    const double MaxY=(Tanks.Num()>1?139.:198.)-V.Radius;
    auto Constrain=[&]()
    {
        const auto Prev=V.Pos;
        V.Pos.X=FMath::Clamp(V.Pos.X,-119.+V.Radius,318.-V.Radius);
        V.Pos.Y=FMath::Clamp(V.Pos.Y,-MaxY,MaxY);
        if (V.Pos.X!=Prev.X) V.Velocity.X=0;
        if (V.Pos.Y!=Prev.Y) V.Velocity.Y=0;
    };
    Constrain();
    for(int32 i=0;i<VesselCount;++i)
    {
        if (i==Index) continue;
        FVector2D Delta=V.Pos-Pots[i].Pos;
        const double Gap=V.Radius+Pots[i].Radius+2;
        const double D=Delta.Size();
        if (D>=Gap) continue;
        const FVector2D N=D>.001 ? Delta/D : FVector2D(1,0);
        V.Pos+=N*(Gap-D);
        V.Velocity-=N*FMath::Min(0.,V.Velocity.Dot(N));
    }
    Constrain();
}

void FModel::MovePot(int32 Index,FVector2D Point)
{
    if(Index<=0 || Index>=VesselCount) return;
    auto& V=Pots[Index];
    const FVector2D Original=V.Pos;
    V.Pos=Point;
    V.Velocity=FVector2D::ZeroVector;
    Bound(Index);
    for(int32 i=0;i<VesselCount;++i)
        if (i!=Index && (V.Pos-Pots[i].Pos).Size()<V.Radius+Pots[i].Radius) {V.Pos=Original;break;}
}

void FModel::VesselStep(int32 Index)
{
    auto& V=Pots[Index];
    const double Capacity=V.Capacity();
    V.Agitation*=.93;
    V.Water+=V.Pending;
    V.Pending=0;
    const double Overflow=FMath::Max(0.,V.Water-Capacity);
    V.Water-=Overflow;
    V.SpillRate=Overflow/Dt;
    if (Overflow>0)
    {
        Spilled+=Overflow;
        constexpr double Shares[Weirs]={.36,.22,.28,.14};
        for (int32 j=0;j<Weirs;++j)
        {
            const double Jitter=.042*FMath::Sin(Time*4.8+j)+.028*FMath::Sin(Time*8.41+3*j);
            const auto N=WeirAxis(j).GetRotated(FMath::RadiansToDegrees(Jitter));
            const double L=Overflow*Shares[j];
            // A forward spill keeps more of the jet's momentum. The other
            // sides drain in wide sheets close to the lip.
            const double Speed=(Index==0 && j<2 ?
                FMath::Clamp(60.+V.SpillRate*.95,60.,134.)*(j==0 ? 1. : .87) : FMath::Clamp(23.+V.SpillRate*.39,25.,58.))
                *(1+.06*FMath::Sin(8.*Time+4*j));
            Flight.Add({FVector(V.Pos+N*(V.Radius+.20),V.Bottom+V.Height+.32),
                        FVector(N*Speed+V.Velocity,3.),L,
                        FMath::Sqrt(1000.*L/(Dt*Speed*UE_DOUBLE_PI)),0.,MaxTanks+Index*Weirs+j});
        }
    }
    if (V.bFixed || bRemote) return;
    const double Waterline=Grid.Depth(V.Pos);
    if (Waterline>V.Height+V.Bottom && V.Water<Capacity)
    {
        const double Amount=FMath::Min(Capacity-V.Water,(Waterline-V.Height-V.Bottom)*Dt*3.);
        const double Taken=Grid.Take(V.Pos,Amount,V.Radius);
        V.Water+=Taken;
        Caught+=Taken;
    }
    const double Draft=V.Draft();
    const double FloatHeight=Draft<V.Height ? FMath::Max(0.,Waterline-Draft) : 0.;
    V.Bob+=(80*(FloatHeight-V.Bottom)-16*V.Bob)*Dt;
    V.Bottom=FMath::Max(0.,V.Bottom+V.Bob*Dt);
    if (Index==Held) return;
    const double Buoyancy=FMath::Clamp(Waterline/Draft,0.,1.);
    const FVector2D Current=Grid.Velocity(V.Pos);
    const double Response=FMath::Min(1.,Dt*5*Buoyancy/(1+.07*(V.MassKg+V.Water)));
    V.Velocity+=(Current-V.Velocity)*Response;
    const double Speed=V.Velocity.Size();
    if (Speed>.00001) V.Velocity*=FMath::Clamp(1.-Dt*(.53+365.*(1-Buoyancy)/Speed),0.,1.);
    V.Velocity=V.Velocity.GetClampedToMaxSize(145.);
    V.Pos+=V.Velocity*Dt;
    V.Heading+=Dt*(V.Velocity.Y*.55+V.Velocity.X*.13);
    Bound(Index);
}

void FModel::Step()
{
    Impacts.Reset();
    Time+=Dt;
    if (Target==0 && !bMains && Flight.IsEmpty() && !bFloorActive && Tanks[0].Opening==0)
    {
        for(auto& Pot:Pots) Pot.Agitation*=.93;
        return;
    }
    // Advance the previous parcels in place. Survivors append after the consumed prefix.
    const int32 Previous=Flight.Num();
    for (int32 i=0;i<Previous;++i) Land(Flight[i]);
    if (Previous) Flight.RemoveAt(0,Previous,EAllowShrinking::No);
    for(int32 i=0;i<Tanks.Num();++i)
    {
        FTank& T=Tanks[i];
        const double L=T.Discharge(Target,bMains,Added);
        if (L>0.)
        {
            const double R=FMath::Sqrt(L*1000./(Dt*T.ExitSpeed*UE_DOUBLE_PI));
            Flight.Add({T.Nozzle(),FVector(T.Axis()*T.ExitSpeed,0.),L,R,0.,i});
        }
    }
    for (int32 i=0;i<VesselCount;++i) VesselStep(i);
    if(bRemote && bFloorActive)
    {
        const double Out=bDrain?FMath::Min(Bulk,Dt*FMath::Min(90.,Bulk*.23)):0.;
        Bulk-=Out;
        Drained+=Out;
        const double Excess=FMath::Max(0.,Bulk-5120.);
        OverEdge+=Excess; Bulk-=Excess;
    }
    else if(bFloorActive)
    {
        if (bDrain) Drained+=Grid.Take(FVector2D(273,-142),90.*Dt,35.);
        Grid.Step(Dt);
        OverEdge+=Grid.SpillEdges(20.);
    }
}

void FModel::ChangeResolution(bool Remote)
{
    if(Remote==bRemote) return;
    if(Remote) Bulk=Grid.Volume();
    else Grid.RestoreVolume(Bulk);
    bRemote=Remote;
}

double FModel::AirLiters() const
{
    double L=0;
    for (const auto& P:Flight) L+=P.Liters;
    return L;
}

double FModel::Accounted() const
{
    double L=Drained+OverEdge+(bRemote?Bulk:Grid.Volume())+AirLiters();
    for(const auto& T:Tanks) L+=T.Water;
    for(const auto& V:Pots) L+=V.Water;
    return L;
}
}
