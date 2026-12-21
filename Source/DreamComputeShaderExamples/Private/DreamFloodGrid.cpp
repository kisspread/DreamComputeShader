#include "DreamFloodGrid.h"

namespace DreamFlood
{
constexpr float Gravity = 981.0f;
constexpr float MaxSpeed = 225.0f;
constexpr float Film = 0.00001f;

// Flat-bed local-inertial approximation. The face area comes from the two
// neighbouring depths. The deep-water cap bounds the numerical wave speed
// only for unusually concentrated splats; it never clips stored water.
FORCEINLINE float Face(float Q, float L, float R, float GDtDx, float Dt)
{
    if (L < 0 || R < 0 || FMath::Max(L,R) < Film) return 0.f;
    const float Mean = FMath::Min(0.5f*(L+R),24.f);
    const float Accelerated = Q + GDtDx*Mean*(L-R);
    const float Donor = Accelerated >= 0.f ? L : R;
    const float Friction = 0.85f + (0.36f + 0.006f*FMath::Abs(Q))/(Mean+0.12f);
    const float Limit = MaxSpeed*Donor;
    return FMath::Clamp(Accelerated/(1.f+Dt*Friction),-Limit,Limit);
}
}

void FDreamFloodGrid::Reset()
{
    Cells.SetNumUninitialized(Count);
    Foam.SetNumUninitialized(Count);
    NewFoam.SetNumUninitialized(Count);
    FMemory::Memzero(Cells.GetData(), Count*sizeof(FCell));
    FMemory::Memzero(Foam.GetData(), Count*sizeof(float));
    FMemory::Memzero(NewFoam.GetData(), Count*sizeof(float));
    // One solid ghost cell around the tray removes edge branches from the solver.
    for (int32 X=0; X<Pitch; ++X) Cells[X].H = Cells[Count-Pitch+X].H = -1;
    for (int32 Y=1; Y<=Height; ++Y) Cells[Y*Pitch].H = Cells[Y*Pitch+Width+1].H = -1;
    Active = FIntRect(Width+1,Height+1,1,1);
}

FVector2D FDreamFloodGrid::ToGrid(FVector2D P)
{
    return FVector2D(FMath::Clamp(P.X/CellCm+Width*0.5+0.5, 0.5, Width+0.5),
                     FMath::Clamp(P.Y/CellCm+Height*0.5+0.5, 0.5, Height+0.5));
}

FIntRect FDreamFloodGrid::Footprint(FVector2D P, double R)
{
    return FIntRect(FMath::Max(1,FMath::FloorToInt(P.X-R)), FMath::Max(1,FMath::FloorToInt(P.Y-R)),
                    FMath::Min(Width+1,FMath::CeilToInt(P.X+R)+1), FMath::Min(Height+1,FMath::CeilToInt(P.Y+R)+1));
}

int32 FDreamFloodGrid::NearestIndex(FVector2D Point)
{
    const FVector2D P = ToGrid(Point);
    return Pitch*FMath::Clamp(FMath::RoundToInt(P.Y),1,Height) + FMath::Clamp(FMath::RoundToInt(P.X),1,Width);
}

void FDreamFloodGrid::SetSolidDisc(FVector2D Center, double Radius)
{
    if (Radius<=0 || !FMath::IsFinite(Radius) || Center.ContainsNaN()) return;
    const FVector2D P = Center/CellCm + FVector2D(Width*0.5+0.5,Height*0.5+0.5);
    const double R = Radius/CellCm;
    const FIntRect Rect = Footprint(P,R);
    for (int32 Y=Rect.Min.Y; Y<Rect.Max.Y; ++Y)
    for (int32 X=Rect.Min.X; X<Rect.Max.X; ++X)
    {
        auto& C = Cells[Y*Pitch+X];
        if (C.H==0 && FMath::Square(X-P.X)+FMath::Square(Y-P.Y)<=R*R) C.H=-1;
    }
}

void FDreamFloodGrid::Add(FVector2D Point, double Liters, FVector2D Velocity, double Radius)
{
    if (Liters<=0 || !FMath::IsFinite(Liters) || !FMath::IsFinite(Radius) || Point.ContainsNaN() || Velocity.ContainsNaN()) return;
    const FVector2D P = ToGrid(Point);
    const double R = FMath::Clamp(Radius/CellCm,0.0,2.0*Width);
    const FIntRect Rect = Footprint(P,R);
    const double R2 = R*R;
    const auto Weight = [&](int32 X,int32 Y)
    {
        return FMath::Square(FMath::Max(0.0,R2-FMath::Square(X-P.X)-FMath::Square(Y-P.Y)));
    };
    double Sum=0;
    for (int32 Y=Rect.Min.Y; Y<Rect.Max.Y; ++Y)
    for (int32 X=Rect.Min.X; X<Rect.Max.X; ++X)
        if (Cells[Y*Pitch+X].H>=0) Sum+=Weight(X,Y);

    const FVector2D V = Velocity.GetSafeNormal()*FMath::Min(Velocity.Size(),double(DreamFlood::MaxSpeed));
    const float Aeration = FMath::Min(1.f, 0.22f + float(V.Size())*0.005f);
    const auto Deposit = [&](int32 X, int32 Y, double H)
    {
        const int32 I = Y*Pitch+X;
        auto& C = Cells[I];
        C.H+=H;
        // Inject outward momentum only into open faces. Reverse motion lives
        // on the neighbouring cell's east or north face.
        if (V.X>0 && Cells[I+1].H>=0) C.East+=float(H*V.X);
        if (V.X<0 && Cells[I-1].H>=0) Cells[I-1].East+=float(H*V.X);
        if (V.Y>0 && Cells[I+Pitch].H>=0) C.North+=float(H*V.Y);
        if (V.Y<0 && Cells[I-Pitch].H>=0) Cells[I-Pitch].North+=float(H*V.Y);
        Foam[I] = FMath::Min(1.f,Foam[I]+Aeration*float(H/C.H));
        Active.Min.X=FMath::Min(Active.Min.X,X);
        Active.Min.Y=FMath::Min(Active.Min.Y,Y);
        Active.Max.X=FMath::Max(Active.Max.X,X+1);
        Active.Max.Y=FMath::Max(Active.Max.Y,Y+1);
    };
    const double AddedDepth = Liters/LitersPerCm;
    if (Sum>1.e-20)
    {
        for (int32 Y=Rect.Min.Y; Y<Rect.Max.Y; ++Y)
        for (int32 X=Rect.Min.X; X<Rect.Max.X; ++X)
        {
            const double W=Weight(X,Y);
            if (W>0 && Cells[Y*Pitch+X].H>=0) Deposit(X,Y,AddedDepth*(W/Sum));
        }
        return;
    }
    // Sub-cell source or a fully occluded footprint. Search only when the
    // closest cell is solid; ordinary radial deposits touch no distant cells.
    int32 Best=NearestIndex(Point);
    if (Cells[Best].H<0)
    {
        double BestDist=DBL_MAX;
        for (int32 Y=1; Y<=Height; ++Y)
        for (int32 X=1; X<=Width; ++X)
        {
            if (Cells[Y*Pitch+X].H<0) continue;
            const double D=FMath::Square(X-P.X)+FMath::Square(Y-P.Y);
            if (D<BestDist) {BestDist=D; Best=Y*Pitch+X;}
        }
    }
    if (ensureMsgf(Cells[Best].H>=0,TEXT("The tray has no open cells"))) Deposit(Best%Pitch,Best/Pitch,AddedDepth);
}

double FDreamFloodGrid::Take(FVector2D Point, double Liters, double Radius)
{
    if (Liters<=0 || !FMath::IsFinite(Liters) || !FMath::IsFinite(Radius) || Point.ContainsNaN()) return 0;
    const FVector2D P = ToGrid(Point);
    const double R=FMath::Clamp(Radius/CellCm,0.0,2.0*Width);
    const FIntRect Rect=Footprint(P,R);
    const int32 Center=NearestIndex(Point);
    const auto Inside=[&](int32 X,int32 Y)
    {
        const int32 I=Y*Pitch+X;
        return Cells[I].H>0 && (I==Center || FMath::Square(X-P.X)+FMath::Square(Y-P.Y)<=R*R);
    };
    double Total=0;
    for (int32 Y=Rect.Min.Y; Y<Rect.Max.Y; ++Y)
    for (int32 X=Rect.Min.X; X<Rect.Max.X; ++X)
        if (Inside(X,Y)) Total+=Cells[Y*Pitch+X].H;
    if (Total<=0) return 0;
    const double Removed=FMath::Min(Total*LitersPerCm,Liters);
    const double Kept=1.0-Removed/(Total*LitersPerCm);
    for (int32 Y=Rect.Min.Y; Y<Rect.Max.Y; ++Y)
    for (int32 X=Rect.Min.X; X<Rect.Max.X; ++X)
    {
        if (!Inside(X,Y)) continue;
        KeepFraction(Y*Pitch+X,Kept);
    }
    return Removed;
}

void FDreamFloodGrid::KeepFraction(int32 I, double Fraction)
{
    Cells[I].H*=Fraction;
    if (Cells[I].East>0) Cells[I].East*=float(Fraction);
    if (Cells[I].North>0) Cells[I].North*=float(Fraction);
    if (Cells[I-1].East<0) Cells[I-1].East*=float(Fraction);
    if (Cells[I-Pitch].North<0) Cells[I-Pitch].North*=float(Fraction);
    if (Cells[I].H==0) Foam[I]=0;
}

double FDreamFloodGrid::SpillEdges(double RimCm)
{
    if (!FMath::IsFinite(RimCm) || RimCm<0) return 0;
    double Excess=0;
    const auto Spill=[&](int32 I)
    {
        if (Cells[I].H<=RimCm) return;
        Excess+=Cells[I].H-RimCm;
        KeepFraction(I,RimCm/Cells[I].H);
        Cells[I].H=RimCm;
    };
    for (int32 X=1; X<=Width; ++X)
    {
        Spill(Pitch+X);
        Spill(Height*Pitch+X);
    }
    for (int32 Y=2; Y<Height; ++Y)
    {
        Spill(Y*Pitch+1);
        Spill(Y*Pitch+Width);
    }
    return Excess*LitersPerCm;
}

void FDreamFloodGrid::Step(double Dt)
{
    if (Dt<=0 || !FMath::IsFinite(Dt) || Active.Min.X>=Active.Max.X) return;
    const int32 Steps=FMath::Max(1,FMath::CeilToInt(Dt*60.0-1.e-7));
    for (int32 S=0; S<Steps; ++S) Advance(Dt/Steps);
}

void FDreamFloodGrid::Advance(double Dt)
{
    const float Fdt=float(Dt);
    const float GDtDx=float(DreamFlood::Gravity*Dt/CellCm);
    const double DtDx=Dt/CellCm;
    const float Decay=1.f/(1.f+Fdt*1.55f);
    // Only the ring immediately outside the previous wet rectangle can be
    // reached in one donor-limited step.
    const int32 X0=FMath::Max(Active.Min.X-1,1);
    const int32 Y0=FMath::Max(Active.Min.Y-1,1);
    const int32 X1=FMath::Min(Active.Max.X+1,Width+1);
    const int32 Y1=FMath::Min(Active.Max.Y+1,Height+1);
    FCell* const Grid=Cells.GetData();
    for (int32 Y=Y0; Y<Y1; ++Y)
    for (int32 I=Y*Pitch+X0; I<Y*Pitch+X1; ++I)
    {
        FCell& C=Grid[I];
        C.East=DreamFlood::Face(C.East,float(C.H),float(Grid[I+1].H),GDtDx,Fdt);
        C.North=DreamFlood::Face(C.North,float(C.H),float(Grid[I+Pitch].H),GDtDx,Fdt);
    }

    // Limit all outgoing faces by a common fraction of the water available
    // in their one donor. The signed face stays shared, including at dry fronts.
    for (int32 Y=Y0; Y<Y1; ++Y)
    for (int32 I=Y*Pitch+X0; I<Y*Pitch+X1; ++I)
    {
        FCell& C=Grid[I];
        if (C.H<=0) continue;
        float& West=Grid[I-1].East;
        float& South=Grid[I-Pitch].North;
        const float Out=FMath::Max(0.f,C.East)+FMath::Max(0.f,C.North)-FMath::Min(0.f,West)-FMath::Min(0.f,South);
        if (Out*DtDx>C.H*0.98)
        {
            const float Scale=float(C.H*0.98/(Out*DtDx));
            if (C.East>0) C.East*=Scale;
            if (C.North>0) C.North*=Scale;
            if (West<0) West*=Scale;
            if (South<0) South*=Scale;
        }
    }

    FIntRect Next(Width+1,Height+1,1,1);
    for (int32 Y=Y0; Y<Y1; ++Y)
    {
        int32 Left=X1, Right=X0-1;
        for (int32 X=X0; X<X1; ++X)
        {
            const int32 I=Y*Pitch+X;
            FCell& C=Grid[I];
            const float W=X==X0 ? 0.f : Grid[I-1].East;
            const float S=Y==Y0 ? 0.f : Grid[I-Pitch].North;
            const float E=C.East, N=C.North;
            if (C.H<0 || (C.H==0 && E==0 && W==0 && S==0 && N==0))
            {
                NewFoam[I]=0;
                continue;
            }
            const double Before=C.H;
            C.H+=(double(W)-E+double(S)-N)*DtDx;
            if (C.H<DreamFlood::Film)
            {
                // Retain even the smallest film in the mass ledger.
                NewFoam[I]=0;
                continue;
            }
            Left=FMath::Min(Left,X);
            Right=X;
            const float F=Foam[I];
            const double Mixing=double(FMath::Max(W,0.f))*(Foam[I-1]-F) + double(FMath::Max(S,0.f))*(Foam[I-Pitch]-F)
                -double(FMath::Min(E,0.f))*(Foam[I+1]-F) -double(FMath::Min(N,0.f))*(Foam[I+Pitch]-F);
            const float Aerate=FMath::Min(.15f, float(FMath::Max(0.0,C.H-Before))*0.12f);
            NewFoam[I]=FMath::Clamp((F+float(Mixing*DtDx/C.H))*Decay+Aerate,0.f,1.f);
        }
        if (Right>=Left)
        {
            Next.Min.X=FMath::Min(Next.Min.X,Left);
            Next.Max.X=FMath::Max(Next.Max.X,Right+1);
            Next.Min.Y=FMath::Min(Next.Min.Y,Y);
            Next.Max.Y=Y+1;
        }
    }
    Swap(Foam,NewFoam);
    Active=Next;
}

bool FDreamFloodGrid::IsStill() const
{
    for (int Y=1;Y<=Height;++Y)
    for (int I=Y*Pitch+1;I<=Y*Pitch+Width;++I)
    {
        const auto& A=Cells[I];
        if (A.H<0) continue;
        if (FMath::Abs(A.East)>.16 || FMath::Abs(A.North)>.16 ||
            (Cells[I+1].H>=0 && FMath::Abs(Cells[I+1].H-A.H)>.055) ||
            (Cells[I+Pitch].H>=0 && FMath::Abs(Cells[I+Pitch].H-A.H)>.055))
            return false;
    }
    return true;
}

double FDreamFloodGrid::Volume() const
{
    double H=0;
    for (const FCell& C:Cells) H+=FMath::Max(0.0,C.H);
    return H*LitersPerCm;
}

double FDreamFloodGrid::Depth(FVector2D Point) const
{
    return FMath::Max(0.0,Cells[NearestIndex(Point)].H);
}

FVector2D FDreamFloodGrid::CellVelocity(int32 I) const
{
    const FCell& C=Cells[I];
    if (C.H<0.001) return FVector2D::ZeroVector;
    const double Scale=0.5/FMath::Max(C.H,0.15);
    constexpr double Limit=DreamFlood::MaxSpeed;
    return FVector2D(FMath::Clamp((C.East+Cells[I-1].East)*Scale,-Limit,Limit),
                     FMath::Clamp((C.North+Cells[I-Pitch].North)*Scale,-Limit,Limit));
}

FVector2D FDreamFloodGrid::Velocity(FVector2D Point) const
{
    return CellVelocity(NearestIndex(Point));
}

void FDreamFloodGrid::Pack(TArray<FVector4f>& Dest) const
{
    Dest.SetNumUninitialized(Width*Height,EAllowShrinking::No);
    int32 J=0;
    for (int32 Y=1; Y<=Height; ++Y)
    for (int32 I=Y*Pitch+1; I<=Y*Pitch+Width; ++I)
    {
        const FVector2D V=CellVelocity(I);
        Dest[J++]=FVector4f(float(Cells[I].H),float(V.X),float(V.Y),Foam[I]);
    }
}

void FDreamFloodGrid::RestoreVolume(double Litres)
{
    int32 Open=0;
    for(int y=1;y<=Height;y++) for(int x=1;x<=Width;x++)
        Open+=Cells[y*Pitch+x].H>=0;
    const double DepthCm=FMath::Max(0.,Litres)/(FMath::Max(Open,1)*LitersPerCm);
    // A flat floor reaches hydrostatic equilibrium away from the observer.
    // Discard stale face fluxes and foam, preserve the obstacle raster.
    for(int i=0;i<Cells.Num();i++)
    {
        const bool Solid=Cells[i].H<0;
        Cells[i]={Solid?-1.:DepthCm,0,0};
        Foam[i]=NewFoam[i]=0;
    }
    Active=FIntRect(1,1,Width+1,Height+1);
}
