#include "MedievalTownRules.h"

#include "Algo/BinarySearch.h"

namespace MedievalTown
{
double RiverX(double Y) { return 720.0 + 300.0 * FMath::Sin(Y / 1250.0) + 145.0 * FMath::Sin(Y / 560.0); }
double RiverHalfWidth(double Y) { return 245.0 + 38.0 * FMath::Cos(Y / 920.0); }
bool IsWater(FVector2D P) { return FMath::Abs(P.X - RiverX(P.Y)) < RiverHalfWidth(P.Y); }

double GroundZ(double X, double Y)
{
    const double FromChannel = FMath::Abs(X - RiverX(Y));
    const double Width = RiverHalfWidth(Y);
    if (FromChannel < Width)
        return -125.0 * (1.0 - FMath::Square(FromChannel / Width));
    const double Hill = FMath::Max(52.0, 225.0 + .062 * Y - .023 * X +
        98.0 * FMath::Sin((X + .65 * Y) / 920.0) + 51.0 * FMath::Cos((Y - .24 * X) / 500.0));
    return Hill * (1.0 - FMath::Exp(-(FromChannel - Width) / 385.0));
}

bool IsForest(FVector2D P)
{
    return P.X > 1690.0 + 365.0 * FMath::Sin(P.Y / 750.0) ||
        P.Y > 1920.0 + 565.0 * FMath::Cos(P.X / 880.0);
}

namespace
{
using V2 = FVector2D;
using K = ETownSiteKind;
constexpr double MaxRoadHalf = 95.0;
constexpr double DeckThickness = 34.0;
constexpr double BayStep = 615.0;

double Z(V2 P) { return GroundZ(P.X, P.Y); }
V2 Left(V2 X) { return V2(-X.Y, X.X); }
double Dot(V2 A, V2 B) { return FVector2D::DotProduct(A, B); }
double Cross(V2 A, V2 B) { return A.X * B.Y - A.Y * B.X; }
double Yaw(V2 X) { return FMath::Atan2(X.Y, X.X); }
bool InBounds(V2 P, double Margin = 0) { return P.GetAbsMax() <= HalfExtent - Margin; }
uint32 Mix(uint32 X)
{
    X ^= X >> 16; X *= 0x7feb352du; X ^= X >> 15; X *= 0x846ca68bu;
    return X ^ (X >> 16);
}
uint32 SiteKey(int32 Id, uint32 Part, uint32 Piece)
{
    return 1u + Mix(uint32(Id) * 0x9e3779b9u ^ Mix(Part + 0x85ebca6bu) ^ Mix(Piece)) % 0x00fffffeu;
}
double Noise(uint32 Seed, uint32 Channel)
{
    return double(Mix(Seed ^ Mix(Channel)) >> 8) / 16777216.0;
}

FTownSite& Add(TArray<FTownSite>& Out, K Kind, V2 P, double Base, V2 X, double L, double W, double H,
    int32 Source, uint32 Part, uint32 Piece)
{
    FTownSite& S = Out.AddDefaulted_GetRef();
    S.A = FVector4f(P.X, P.Y, Base, uint8(Kind));
    S.B = FVector4f(L, W, H, Yaw(X));
    S.C = FVector4f(0,0,0,0);
    S.D = FVector4f(SiteKey(Source, Part, Piece), Source, Part, Piece);
    return S;
}

double Param(V2 P, V2 A, V2 B)
{
    const V2 D = B - A;
    return FMath::Clamp(Dot(P-A, D) / FMath::Max(D.SizeSquared(), UE_SMALL_NUMBER), 0., 1.);
}
V2 Closest(V2 P, V2 A, V2 B) { return FMath::Lerp(A, B, Param(P, A, B)); }

struct FPath
{
    const FTownStroke* Stroke = nullptr;
    TArray<V2> P;
    TArray<double> Arc;
    int32 Id = 0;

    void Measure()
    {
        Arc.SetNum(P.Num());
        Arc[0] = 0.;
        for (int32 I=1; I<P.Num(); ++I) Arc[I] = Arc[I-1] + (P[I]-P[I-1]).Size();
    }
    double Length() const { return Arc.Last(); }
    V2 At(double S) const
    {
        const int32 End = FMath::Clamp(Algo::LowerBound(Arc,S), 1, Arc.Num()-1);
        const double U = FMath::Clamp((S-Arc[End-1]) / FMath::Max(.001, Arc[End]-Arc[End-1]), 0., 1.);
        return FMath::Lerp(P[End-1], P[End], U);
    }
    V2 Tangent(double S) const
    {
        return (At(FMath::Min(Length(),S+9)) - At(FMath::Max(0.,S-9))).GetSafeNormal();
    }
};

void SimplifyStroke(TArray<V2>& Points)
{
    const int32 N=Points.Num();
    if (N<3) return;
    // Viewport sampling is about 45 cm apart. An 8 cm maximum point-to-segment
    // error removes straight-line sampling noise while preserving meaningful bends.
    constexpr double Tolerance=8.;
    TArray<uint8> Keep;
    Keep.Init(0,N);
    Keep[0]=Keep[N-1]=1;
    TArray<FIntPoint> Ranges;
    int32 Start=0;
    for (int32 I=1;I<N-1;++I)
    {
        // A collinear reversal may lie entirely inside the endpoint chord. Keep the
        // turn explicitly so a backtracked brush does not silently lose path length.
        if (Dot(Points[I]-Points[I-1],Points[I+1]-Points[I])<0.)
        {
            Keep[I]=1;
            Ranges.Add(FIntPoint(Start,I));
            Start=I;
        }
    }
    Ranges.Add(FIntPoint(Start,N-1));
    for (int32 R=0;R<Ranges.Num();++R)
    {
        const FIntPoint Span=Ranges[R];
        double Largest=Tolerance*Tolerance;
        int32 Split=INDEX_NONE;
        for (int32 I=Span.X+1;I<Span.Y;++I)
        {
            const double Error=(Points[I]-Closest(Points[I],Points[Span.X],Points[Span.Y])).SizeSquared();
            if (Error>Largest) { Largest=Error; Split=I; }
        }
        if (Split!=INDEX_NONE)
        {
            Keep[Split]=1;
            Ranges.Add(FIntPoint(Span.X,Split));
            Ranges.Add(FIntPoint(Split,Span.Y));
        }
    }
    TArray<V2> Simplified;
    for (int32 I=0;I<N;++I) if (Keep[I]) Simplified.Add(Points[I]);
    Points=MoveTemp(Simplified);
}

TArray<FPath> Paths(const TArray<FTownStroke>& Strokes, ETownBrush Brush)
{
    TArray<FPath> Result;
    for (int32 I = 0; I < Strokes.Num(); ++I)
    {
        const FTownStroke& Stroke = Strokes[I];
        if (Stroke.Brush != Brush) continue;
        FPath P;
        P.Id = Stroke.Id != 0 ? Stroke.Id : I+1;
        P.Stroke = &Stroke;
        for (V2 Point : Stroke.Points)
        {
            if (Point.ContainsNaN()) continue;
            Point.X = FMath::Clamp(Point.X,-HalfExtent,HalfExtent);
            Point.Y = FMath::Clamp(Point.Y,-HalfExtent,HalfExtent);
            if (P.P.IsEmpty() || !P.P.Last().Equals(Point,1.0)) P.P.Add(Point);
        }
        if (P.P.Num() < 2) continue;
        SimplifyStroke(P.P);
        P.Measure();
        Result.Add(MoveTemp(P));
    }
    return Result;
}

// A brush endpoint close to an existing road joins its centreline. Close but parallel streets
// remain separate except at an intentional endpoint. Existing ink retains its exact geometry.
void SnapRoadEnds(TArray<FPath>& Roads)
{
    for (int32 I=1; I<Roads.Num(); ++I)
    {
        FPath& R = Roads[I];
        for (int32 Tip : {0,R.P.Num()-1})
        {
            const V2 P = R.P[Tip];
            V2 Chosen = P;
            double Best = FMath::Square(110.);
            for (int32 J=0; J<I; ++J)
                for (int32 K0=1; K0<Roads[J].P.Num(); ++K0)
                {
                    const V2 Q = Closest(P,Roads[J].P[K0-1],Roads[J].P[K0]);
                    const double D2 = (Q-P).SizeSquared();
                    if (D2 < Best) { Best = D2; Chosen = Q; }
                }
            R.P[Tip] = Chosen;
        }
        R.Measure();
    }
}

struct FRiverSpan { double S, E, Top; bool bBridge; };
struct FStrip { V2 A, B; double ZA, ZB; int32 Id; uint32 Piece; bool bBridge; };
struct FPier { V2 P, X; double Top; int32 Id; uint32 Piece; };
struct FRoadModel { TArray<FStrip> Strips; TArray<FPier> Piers; };

TArray<FRiverSpan> RiverSpans(const FPath& P)
{
    TArray<FRiverSpan> R;
    const double Len=P.Length();
    const int32 Samples=FMath::Max(1,FMath::CeilToInt(Len/30.));
    double Start=0;
    bool bWet=IsWater(P.At(0));
    auto Close = [&](double End)
    {
        const double S=FMath::Max(0.,Start-65.), E=FMath::Min(Len,End+65.);
        const bool bAnchored=Start>=65. && End<=Len-65. && !IsWater(P.At(S)) && !IsWater(P.At(E));
        const V2 A=P.At(S), B=P.At(E);
        const bool bOpposite=(A.X-RiverX(A.Y))*(B.X-RiverX(B.Y))<0.;
        const bool bCanBridge=bAnchored && bOpposite && E-S<1720.;
        R.Add({bCanBridge ? S : Start,bCanBridge ? E : End,
            FMath::Max3(112.,Z(A)+12.,Z(B)+12.), bCanBridge});
    };
    for (int32 I=1; I<=Samples; ++I)
    {
        double Lo=Len*(I-1)/Samples, Hi=Len*I/Samples;
        const bool bNext=IsWater(P.At(Hi));
        if (bNext==bWet) continue;
        for (int32 J=0;J<12;++J)
        {
            const double M=(Lo+Hi)*.5;
            if (IsWater(P.At(M))==bWet) Lo=M; else Hi=M;
        }
        const double Shore=(Lo+Hi)*.5;
        if (bWet) Close(Shore); else Start=Shore;
        bWet=bNext;
    }
    if (bWet) Close(Len);
    return R;
}

void BuildRoad(const FPath& P, FRoadModel& R)
{
    const TArray<FRiverSpan> Wet=RiverSpans(P);
    TArray<double> Breaks=P.Arc;
    for (const auto& W:Wet) { Breaks.Add(W.S); Breaks.Add(W.E); }
    Breaks.Sort();
    auto Surface=[&](double S)
    {
        double Top=Z(P.At(S))+11.;
        for (const auto& W:Wet)
            if (W.bBridge)
            {
                const double Dist=FMath::Max3(W.S-S,S-W.E,0.);
                Top=FMath::Max(Top,W.Top-.19*Dist);
            }
        return Top;
    };
    auto Strips=[&](double S,double E,bool Bridge)
    {
        const int32 N=FMath::Max(1,FMath::CeilToInt((E-S)/145.));
        const V2 A=P.At(S),B=P.At(E);
        for (int32 J=0;J<N;++J)
        {
            const double T0=double(J)/N,T1=double(J+1)/N;
            const double S0=FMath::Lerp(S,E,T0),S1=FMath::Lerp(S,E,T1);
            const V2 Q0=Bridge ? FMath::Lerp(A,B,T0) : P.At(S0);
            const V2 Q1=Bridge ? FMath::Lerp(A,B,T1) : P.At(S1);
            if ((Q1-Q0).Size()<1.) continue;
            R.Strips.Add({Q0,Q1,Surface(S0),Surface(S1),P.Id,uint32(FMath::RoundToInt(S0*4.)),Bridge});
        }
    };
    for (int32 I=1;I<Breaks.Num();++I)
    {
        const double S=Breaks[I-1],E=Breaks[I],M=(S+E)*.5;
        if (E-S<.5 || Wet.ContainsByPredicate([M](const auto& W){return M>=W.S && M<=W.E;})) continue;
        Strips(S,E,false);
    }
    for (const auto& W:Wet)
    {
        if (!W.bBridge) continue;
        Strips(W.S,W.E,true);
        const V2 A=P.At(W.S),B=P.At(W.E);
        const double Len=(B-A).Size();
        const V2 X=(B-A).GetSafeNormal();
        const int32 Bays=FMath::Max(1,FMath::CeilToInt(Len/425.));
        // Include the end abutments as well as interior piers, on the actual bed at each location.
        for (int32 J=0;J<=Bays;++J)
            R.Piers.Add({FMath::Lerp(A,B,double(J)/Bays),X,W.Top-DeckThickness,P.Id,
                uint32(FMath::RoundToInt(W.S))*32u+uint32(J)});
    }
}

struct FHouse
{
    V2 P, X, Y, StairTop, StairUp;
    double L, W, H, Floor, FrontDeck, Run, Rise, FootZ;
    int32 Steps, Style, WindowCount, Id;
    uint32 Lot;
};

struct FRect
{
    V2 P, X;
    double L, W;
};
FRect Body(const FHouse& H) { return {H.P,H.X,H.L,H.W}; }
FRect Porch(const FHouse& H) { return {H.P-H.Y*(.5*(H.W+H.FrontDeck)),H.X,149.,H.FrontDeck}; }
FRect Flight(const FHouse& H) { return {H.StairTop-H.StairUp*(.5*H.Run),H.StairUp,H.Run,126.}; }
bool Overlap(const FRect& A,const FRect& B,double Gap)
{
    const V2 AY=Left(A.X), BY=Left(B.X);
    for (V2 Axis:{A.X,AY,B.X,BY})
    {
        const double Ext=.5*(A.L*FMath::Abs(Dot(A.X,Axis))+A.W*FMath::Abs(Dot(AY,Axis))+
            B.L*FMath::Abs(Dot(B.X,Axis))+B.W*FMath::Abs(Dot(BY,Axis)));
        if (FMath::Abs(Dot(A.P-B.P,Axis))>Ext+Gap) return false;
    }
    return true;
}
const FStrip* ClosestStrip(V2 P,const FRoadModel& Roads,double& Distance)
{
    const FStrip* Result=nullptr;
    double Best=TNumericLimits<double>::Max();
    for (const auto& R:Roads.Strips)
    {
        const double D=(P-Closest(P,R.A,R.B)).SizeSquared();
        if (D<Best) { Best=D; Result=&R; }
    }
    Distance=FMath::Sqrt(Best);
    return Result;
}
double WalkZ(V2 P,const FRoadModel& Roads)
{
    double Dist;
    const FStrip* R=ClosestStrip(P,Roads,Dist);
    if (!R || Dist>MaxRoadHalf) return Z(P);
    return FMath::Max(Z(P),FMath::Lerp(R->ZA,R->ZB,Param(P,R->A,R->B)));
}

bool RoomFor(const FRect& Rect,const FRoadModel& Roads,const TArray<FHouse>& Placed,double Gap)
{
    for (const FStrip& R:Roads.Strips)
    {
        const V2 D=R.B-R.A;
        const FRect Strip={(R.A+R.B)*.5,D.GetSafeNormal(),D.Size(),R.bBridge?225.:2.*MaxRoadHalf};
        if (Overlap(Rect,Strip,Gap)) return false;
    }
    for (const FHouse& O:Placed)
        if (Overlap(Rect,Body(O),Gap) || Overlap(Rect,Porch(O),Gap) || Overlap(Rect,Flight(O),Gap)) return false;
    return true;
}

bool FitHouse(FHouse& H,double Lift,const FRoadModel& Roads,const TArray<FHouse>& Placed)
{
    if (!InBounds(H.P,.65*FMath::Max(H.L,H.W)) || IsWater(H.P)) return false;
    if (!RoomFor(Body(H),Roads,Placed,15.)) return false;
    double Lowest=Z(H.P), Highest=Lowest;
    for (double U:{-.5,0.,.5})
        for (double V:{-.5,0.,.5})
        {
            const V2 P=H.P+H.X*(H.L*U)+H.Y*(H.W*V);
            if (IsWater(P) || !InBounds(P)) return false;
            Lowest=FMath::Min(Lowest,Z(P)); Highest=FMath::Max(Highest,Z(P));
        }
    if (Highest-Lowest>FMath::Min(H.W,H.L)*.52) return false;
    H.Floor=Highest+FMath::Clamp(Lift,0.,240.)+14.;
    double Dist;
    if (const FStrip* R=ClosestStrip(H.P,Roads,Dist))
        if (Dot(Closest(H.P,R->A,R->B)-H.P,H.Y)>0) { H.X=-H.X; H.Y=-H.Y; }
    // Door is in the middle of the front (-Y) wall. Try a straight flight first;
    // approaching the elevated floor is evaluated on the actual slope, not at the lot centre.
    for (int32 Route : {0,1,-1})
    {
        H.FrontDeck=Route==0?79.:130.;
        const FRect Deck=Porch(H);
        if (!RoomFor(Deck,Roads,Placed,1.)) continue;
        H.StairUp=Route==0?H.Y:-double(Route)*H.X;
        H.StairTop=Deck.P-H.StairUp*(Route==0?H.FrontDeck*.5:Deck.L*.5);
        for (int32 Count=1; Count<=28; ++Count)
        {
            H.Run=30.*Count;
            const V2 Foot=H.StairTop-H.StairUp*H.Run;
            if (!InBounds(Foot) || IsWater(Foot)) break;
            const double FootZ=WalkZ(Foot,Roads);
            const double Rise=H.Floor-FootZ;
            if (Rise<0. || Rise>19.*Count) continue;
            if (!RoomFor(Flight(H),Roads,Placed,1.)) break;
            bool bClear=true;
            for (int32 J=1;J<Count;++J)
            {
                const double T=double(J)/Count;
                if (WalkZ(FMath::Lerp(Foot,H.StairTop,T),Roads)>FootZ+T*Rise+3.) { bClear=false; break; }
            }
            if (!bClear) continue;
            H.Rise=Rise; H.FootZ=FootZ; H.Steps=Count;
            return true;
        }
    }
    return false;
}

TArray<FHouse> Houses(const TArray<FPath>& PathsIn,const FRoadModel& Roads)
{
    struct FLot { FHouse H; double Lift; };
    TArray<FLot> Lots;
    TArray<FHouse> Placed;
    for (const FPath& P:PathsIn)
    {
        const int32 Count=FMath::Max(1,FMath::FloorToInt(P.Length()/BayStep));
        for (int32 I=0; I<Count; ++I)
        {
            const double S=Count==1?P.Length()*.5:BayStep*(I+.5);
            const uint32 Seed=SiteKey(P.Id,1,I);
            FHouse H{};
            H.P=P.At(S); H.X=P.Tangent(S); H.Y=Left(H.X);
            H.L=FMath::Lerp(425.,506.,Noise(Seed,3)); H.W=FMath::Lerp(335.,424.,Noise(Seed,7));
            H.H=FMath::Lerp(272.,352.,Noise(Seed,11)); H.Style=int32(Seed%3);
            H.WindowCount=FMath::Clamp(P.Stroke->Windows,0,8); H.Id=P.Id; H.Lot=I;
            Lots.Add({H,P.Stroke->FoundationHeight});
        }
    }
    TArray<FLot> Displaced;
    for (const FLot& Lot:Lots)
    {
        FHouse H=Lot.H;
        if (FitHouse(H,Lot.Lift,Roads,Placed)) Placed.Add(H);
        else Displaced.Add(Lot);
    }
    // Keep the neighbouring valid lots before trying alternate verges for buildings cut by new roads.
    for (const FLot& Lot:Displaced)
    {
        const FHouse& Base=Lot.H;
        double Dist;
        const FStrip* Road=ClosestStrip(Base.P,Roads,Dist);
        if (!Road || Dist>520.) continue;
        const V2 Centre=Closest(Base.P,Road->A,Road->B);
        const V2 Axis=(Road->B-Road->A).GetSafeNormal();
        V2 Side=Left(Axis);
        if (Dot(Base.P-Centre,Side)<0) Side=-Side;
        const double Half=.5*(Base.L*FMath::Abs(Dot(Base.X,Side))+Base.W*FMath::Abs(Dot(Base.Y,Side)));
        bool PlacedLot=false;
        for (double Sign:{1.,-1.})
        {
            for (double Along:{0.,-.36,.36})
            {
                FHouse H=Base;
                H.P=Centre+Sign*Side*(Half+MaxRoadHalf+142.)+Along*Axis*Base.L;
                if (FitHouse(H,Lot.Lift,Roads,Placed)) { Placed.Add(H); PlacedLot=true; break; }
            }
            if (PlacedLot) break;
        }
    }
    return Placed;
}

void EmitHouse(const FHouse& H,TArray<FTownSite>& Out)
{
    const uint32 Key=H.Lot*64;
    auto& House=Add(Out,K::House,H.P,H.Floor,H.X,H.L,H.W,H.H,H.Id,1,Key);
    House.C=FVector4f(H.WindowCount,H.Style,129.+H.Style*28.,0);
    auto Pillar=[&](V2 P,double W,double Top,int32 Index)
    {
        const double Foot=Z(P)-14.;
        const double Gap=Top-Z(P);
        if (Gap<=0.) return;
        const bool ShortStonePlinth=Gap<52.;
        const double Width=ShortStonePlinth?W+12.:W;
        auto& S=Add(Out,K::Pillar,P,Foot,H.X,Width,Width,Top-Foot,H.Id,2,Key+Index);
        S.C.X=ShortStonePlinth?1.f:0.f;
    };
    const double Deck=30.;
    // The whole horizontal floor sits on a structural sill. Posts meet its underside at every load point.
    Add(Out,K::Landing,H.P,H.Floor-Deck,H.X,H.L-4.,H.W-4.,Deck,H.Id,3,Key);
    int32 Post=0;
    const int32 NX=FMath::Max(1,FMath::CeilToInt((H.L-58.)/242.));
    for (int32 I=0;I<=NX;++I)
        for (double Y:{-1.,1.})
            Pillar(H.P+H.X*((double(I)/NX-.5)*(H.L-58.))+H.Y*(Y*(H.W*.5-27.)),
                40.,H.Floor-Deck,Post++);
    const V2 Door=H.P-H.Y*(H.W*.5);
    const V2 Front=Door-H.Y*(H.FrontDeck*.5);
    Add(Out,K::Landing,Front,H.Floor-18.,H.X,149.,H.FrontDeck+4.,18.,H.Id,3,Key+1);
    for (double Sign:{-1.,1.})
        Pillar(Door-H.Y*(H.FrontDeck-9.)+H.X*(Sign*61.),27.,H.Floor-18.,Post++);
    const FRect Stair=Flight(H);
    auto& Steps=Add(Out,K::Stairs,Stair.P,H.FootZ,Stair.X,Stair.L,Stair.W,H.Rise,H.Id,4,Key);
    Steps.C.X=float(H.Steps);
}


double BoxDistance(V2 P,V2 Centre,V2 X,double L,double W)
{
    const V2 D=P-Centre;
    return V2(FMath::Max(0.,FMath::Abs(Dot(D,X))-.5*L),
        FMath::Max(0.,FMath::Abs(Dot(D,Left(X)))-.5*W)).Size();
}

// A narrow gallery joins adjoining porches only where the entire span and its footings are clear.
// A height difference is resolved by an actual intermediate flight with horizontal landings.
struct FGallery { FRect Bounds; double Low,High,LowRun,StepRun; int32 Steps,Id; uint32 Key; };

TArray<FGallery> Galleries(const TArray<FHouse>& Stock,const FRoadModel& Roads)
{
    TArray<FGallery> Result;
    for (const FHouse& First:Stock)
        for (const FHouse& Second:Stock)
        {
            if (First.Id!=Second.Id || Second.Lot!=First.Lot+1 || Dot(First.Y,Second.Y)<.94) continue;
            const FHouse& Lo=First.Floor<Second.Floor?First:Second;
            const FHouse& Hi=First.Floor<Second.Floor?Second:First;
            const V2 D=Porch(Hi).P-Porch(Lo).P;
            const V2 A=Porch(Lo).P+Lo.X*(Dot(D,Lo.X)>0?72.:-72.);
            const V2 B=Porch(Hi).P+Hi.X*(Dot(D,Hi.X)>0?-72.:72.);
            const double L=(B-A).Size(), Rise=Hi.Floor-Lo.Floor;
            if (L<105. || L>650. || Rise>90.) continue;
            const V2 X=(B-A)/L;
            const FRect Deck{(A+B)*.5,X,L,68.};
            const int32 N = Rise>2.?FMath::CeilToInt(Rise/17.):0;
            const double Steps=N*30.,Landing=(L-Steps)*.5;
            if (Landing<48. || !RoomFor(Deck,Roads,{},2.)) continue;
            if (Stock.ContainsByPredicate([&](const FHouse& H)
            {
                const bool EndHouse=&H==&Lo || &H==&Hi;
                return Overlap(Deck,Body(H),1.) || Overlap(Deck,Flight(H),1.) ||
                    (!EndHouse && Overlap(Deck,Porch(H),1.));
            })) continue;
            bool Dry=true;
            for (int32 I=0;I<=12;++I)
            {
                const double T=double(I)/12;
                const V2 Mid=FMath::Lerp(A,B,T);
                const double Top=Lo.Floor+Rise*FMath::Clamp((T*L-Landing)/FMath::Max(1.,Steps),0.,1.);
                for (double Edge:{-34.,34.})
                {
                    const V2 Sample=Mid+Left(X)*Edge;
                    if (IsWater(Sample) || Z(Sample)>Top-2.) Dry=false;
                }
            }
            if (Dry) Result.Add({Deck,Lo.Floor,Hi.Floor,Landing,Steps,N,Lo.Id,First.Lot*128u});
        }
    return Result;
}

void EmitGallery(const FGallery& G,TArray<FTownSite>& Out)
{
    const V2 A=G.Bounds.P-G.Bounds.X*(G.Bounds.L*.5);
    auto At=[&](double S){return A+G.Bounds.X*S;};
    auto Deck=[&](double Start,double End,double ZTop,int32 Piece)
    {
        Add(Out,K::Landing,At(.5*(Start+End)),ZTop-18.,G.Bounds.X,End-Start+1.,68.,18.,G.Id,14,G.Key+Piece);
    };
    if (G.Steps==0) Deck(0.,G.Bounds.L,G.Low,0);
    else
    {
        Deck(0.,G.LowRun,G.Low,0);
        auto& Steps=Add(Out,K::Stairs,At(G.LowRun+G.StepRun*.5),G.Low,G.Bounds.X,G.StepRun,68.,
            G.High-G.Low,G.Id,14,G.Key+1);
        Steps.C.X=G.Steps;
        Deck(G.LowRun+G.StepRun,G.Bounds.L,G.High,2);
    }
    const int32 Bays=FMath::Max(2,FMath::CeilToInt(G.Bounds.L/180.));
    for (int32 I=1;I<Bays;++I)
    {
        // Position supports under the two horizontal landings; their tops touch the timber underside.
        const double S=G.Bounds.L*I/Bays;
        const double Distance=G.Steps>0 && S>=G.LowRun && S<G.LowRun+G.StepRun
            ? (S<G.Bounds.L*.5?G.LowRun-12.:G.LowRun+G.StepRun+12.) : S;
        const V2 P=At(Distance);
        const double Top=(Distance<=G.LowRun || !G.Steps ? G.Low:G.High)-18.;
        const double Bed=Z(P)-12.;
        if (Top<=Z(P)) continue;
        auto& Post=Add(Out,K::Pillar,P,Bed,G.Bounds.X,29.,44.,Top-Bed,G.Id,14,G.Key+3+I);
        Post.C.X=(Top-Z(P)<52.)?1.f:0.f;
    }
}

bool NearBuilding(V2 P,double Clearance,const TArray<FHouse>& Stock)
{
    for (const FHouse& H:Stock)
    {
        if (BoxDistance(P,H.P,H.X,H.L,H.W)<Clearance) return true;
        for (const FRect& R : {Porch(H),Flight(H)})
            if (BoxDistance(P,R.P,R.X,R.L,R.W)<Clearance) return true;
    }
    return false;
}

void MergePaintedRoads(FRoadModel& R)
{
    TArray<FStrip> Union;
    Union.Reserve(R.Strips.Num());
    for (const FStrip& Segment:R.Strips)
    {
        const V2 Delta=Segment.B-Segment.A;
        const double Length=Delta.Size();
        const V2 X=Delta/Length;
        TArray<V2> Covered;
        for (const FStrip& Old:Union)
        {
            if (FMath::Abs(Cross(Old.A-Segment.A,X))>1.5 || FMath::Abs(Cross(Old.B-Segment.A,X))>1.5 ||
                FMath::Abs(Cross((Old.B-Old.A).GetSafeNormal(),X))>.006) continue;
            const double U=Dot(Old.A-Segment.A,X), V=Dot(Old.B-Segment.A,X);
            const double Lo=FMath::Max(0.,FMath::Min(U,V)), Hi=FMath::Min(Length,FMath::Max(U,V));
            if (Hi>Lo+.5) Covered.Add(V2(Lo,Hi));
        }
        if (Covered.IsEmpty()) { Union.Add(Segment); continue; }
        Covered.Sort([](V2 A,V2 B){return A.X<B.X;});
        auto Append=[&](double Lo,double Hi)
        {
            if (Hi-Lo<1.) return;
            FStrip S=Segment;
            S.A=Segment.A+X*Lo; S.B=Segment.A+X*Hi;
            S.ZA=FMath::Lerp(Segment.ZA,Segment.ZB,Lo/Length);
            S.ZB=FMath::Lerp(Segment.ZA,Segment.ZB,Hi/Length);
            S.Piece+=uint32(FMath::RoundToInt(Lo*4.));
            Union.Add(S);
        };
        double Start=0.;
        for (V2 Interval:Covered) { Append(Start,Interval.X); Start=FMath::Max(Start,Interval.Y); }
        Append(Start,Length);
    }
    R.Strips=MoveTemp(Union);
}

void MakeGraph(const FRoadModel& Roads,FTownRoadNetwork& Out)
{
    Out.Nodes.Reset(); Out.Heights.Reset(); Out.Edges.Reset();
    TArray<TArray<double>> Cuts;
    Cuts.SetNum(Roads.Strips.Num());
    for (auto& C:Cuts) C={0.,1.};
    for (int32 I=0;I<Roads.Strips.Num();++I)
    {
        const auto& A=Roads.Strips[I];
        const V2 U=A.B-A.A;
        for (int32 J=0;J<I;++J)
        {
            const auto& B=Roads.Strips[J];
            const V2 V=B.B-B.A;
            const double Den=Cross(U,V);
            if (FMath::Abs(Den)<.001) continue;
            const V2 D=B.A-A.A;
            const double S=Cross(D,V)/Den,T=Cross(D,U)/Den;
            if (S < -.00001 || S>1.00001 || T < -.00001 || T>1.00001) continue;
            // A lower road beneath an elevated deck is a crossing in plan, not a junction.
            if (FMath::Abs(FMath::Lerp(A.ZA,A.ZB,S)-FMath::Lerp(B.ZA,B.ZB,T))>36.) continue;
            Cuts[I].Add(FMath::Clamp(S,0.,1.)); Cuts[J].Add(FMath::Clamp(T,0.,1.));
        }
    }
    TMap<FIntPoint,TArray<int32>> AtPosition;
    TSet<FIntPoint> Edges;
    auto Node=[&](V2 P,double Height)
    {
        const FIntPoint Key(FMath::RoundToInt(P.X*4),FMath::RoundToInt(P.Y*4));
        TArray<int32>& Found=AtPosition.FindOrAdd(Key);
        for (int32 Index:Found) if (FMath::Abs(Out.Heights[Index]-Height)<36.) return Index;
        const int32 Index=Out.Nodes.Add(P);
        Out.Heights.Add(Height); Found.Add(Index);
        return Index;
    };
    for (int32 I=0;I<Roads.Strips.Num();++I)
    {
        const auto& R=Roads.Strips[I];
        auto& C=Cuts[I]; C.Sort();
        int32 Prev=INDEX_NONE;
        for (double T:C)
        {
            const int32 Current=Node(FMath::Lerp(R.A,R.B,T),FMath::Lerp(R.ZA,R.ZB,T));
            if (Prev!=INDEX_NONE && Prev!=Current)
            {
                const FIntPoint E(FMath::Min(Prev,Current),FMath::Max(Prev,Current));
                if (!Edges.Contains(E)) { Edges.Add(E); Out.Edges.Add(E); }
            }
            Prev=Current;
        }
    }
}

int32 LandUse(V2 P,const TArray<FHouse>& Stock)
{
    for (const FHouse& H:Stock)
        if ((H.P-P).SizeSquared()<FMath::Square(840.)) return 2;
    return IsForest(P)?1:0;
}

void WallSites(const TArray<FPath>& Walls,const FRoadModel& Roads,const TArray<FHouse>& Stock,
    const TArray<FGallery>& Walks,TArray<FTownSite>& Out)
{
    auto Allowed=[&](V2 P)
    {
        if (IsWater(P) || NearBuilding(P,33.,Stock)) return false;
        if (Walks.ContainsByPredicate([&](const FGallery& G)
            {return BoxDistance(P,G.Bounds.P,G.Bounds.X,G.Bounds.L,G.Bounds.W)<34.;})) return false;
        double Distance; ClosestStrip(P,Roads,Distance);
        return Distance>MaxRoadHalf+42.;
    };
    for (const FPath& Path:Walls)
    {
        // Split at every ink corner and at road edges. The cut ends remain square gateposts.
        for (int32 Leg=1;Leg<Path.P.Num();++Leg)
        {
            const double Begin=Path.Arc[Leg-1],Len=Path.Arc[Leg]-Begin;
            if (Len<1.) continue;
            const int32 N=FMath::Max(1,FMath::CeilToInt(Len/38.));
            bool Valid=Allowed(Path.At(Begin));
            double Start=0.;
            auto Emit=[&](double End)
            {
                const double Length=End-Start;
                if (Length<24.) return;
                const int32 Pieces=FMath::Max(1,FMath::CeilToInt(Length/211.));
                for (int32 I=0;I<Pieces;++I)
                {
                    const double S=Begin+Start+Length*I/Pieces;
                    const V2 A=Path.At(S),B=Path.At(Begin+Start+Length*(I+1)/Pieces);
                    const V2 Mid=(A+B)*.5;
                    const double H0=Z(A),H1=Z(B);
                    auto& Site=Add(Out,K::Wall,Mid,.5*(H0+H1)-6.,(B-A).GetSafeNormal(),
                        (B-A).Size()+.8,65.,261.,Path.Id,5,uint32(FMath::RoundToInt(S*4.)));
                    Site.C.X=H1-H0; Site.C.Z=.42+.55*Noise(uint32(Site.D.X),14);
                }
            };
            for (int32 I=1;I<=N;++I)
            {
                double Lo=Len*(I-1)/N,Hi=Len*I/N;
                const bool Next=Allowed(Path.At(Begin+Hi));
                if (Next==Valid) continue;
                for (int32 J=0;J<8;++J)
                {
                    const double M=.5*(Lo+Hi);
                    if (Allowed(Path.At(Begin+M))==Valid) Lo=M; else Hi=M;
                }
                const double Bound=(Lo+Hi)*.5;
                if (Valid) Emit(Bound); else Start=Bound;
                Valid=Next;
            }
            if (Valid) Emit(Len);
        }
    }
}

bool NearWall(V2 P,double Margin,const TArray<FTownSite>& Walls)
{
    for (const auto& W:Walls)
    {
        if (int32(W.A.W)!=int32(K::Wall) && W.D.Z!=14.) continue;
        const V2 X(FMath::Cos(W.B.W),FMath::Sin(W.B.W));
        if (BoxDistance(P,V2(W.A.X,W.A.Y),X,W.B.X,W.B.Y)<Margin) return true;
    }
    return false;
}

void EmitRoads(const TArray<FPath>& Painted,const FRoadModel& Roads,const TArray<FHouse>& Stock,
    const TArray<FTownSite>& Walls,TArray<FTownSite>& Out)
{
    for (const auto& R:Roads.Strips)
    {
        const V2 Mid=(R.A+R.B)*.5,X=(R.B-R.A).GetSafeNormal();
        const int32 Habitat=LandUse(Mid,Stock);
        const double H=R.bBridge?DeckThickness:9.;
        const double Width=R.bBridge?225.:(Habitat==2?190.:146.);
        // Millimetric separation at planar intersections keeps coincident top faces from fighting.
        const double ZBias=R.bBridge?0.:.15*(uint32(R.Id)%7u);
        const K Type=R.bBridge?K::Bridge:K::Road;
        auto& S=Add(Out,Type,Mid,.5*(R.ZA+R.ZB)-H+ZBias,X,(R.B-R.A).Size()+1.,
            Width,H,R.Id,uint8(Type),R.Piece);
        S.C.X=R.ZB-R.ZA; S.C.Y=Habitat;
        if (!R.bBridge)
        {
            S.C.W=Z(Mid+Left(X)*(.5*Width))-Z(Mid-Left(X)*(.5*Width));
            double LargestGap=0.;
            for (double Along:{0.,.5,1.})
                for (double Across:{-.5,0.,.5})
                {
                    const V2 Sample=FMath::Lerp(R.A,R.B,Along)+Left(X)*(Across*Width);
                    const double Bottom=FMath::Lerp(R.ZA,R.ZB,Along)-H+ZBias+Across*S.C.W;
                    LargestGap=FMath::Max(LargestGap,Bottom-Z(Sample));
                }
            S.C.Z=LargestGap>1.?float(LargestGap+5.):0.f;
        }
    }
    TArray<V2> UsedPiers;
    for (const auto& P:Roads.Piers)
    {
        if (UsedPiers.ContainsByPredicate([&](V2 Q){return (Q-P.P).SizeSquared()<FMath::Square(30.);} )) continue;
        const double Bottom=Z(P.P)-24.;
        if (P.Top<=Bottom) continue;
        Add(Out,K::Pier,P.P,Bottom,P.X,78.,185.,P.Top-Bottom,P.Id,8,P.Piece);
        UsedPiers.Add(P.P);
    }
    TArray<V2> UsedLamps;
    for (const FPath& Path:Painted)
        for (int32 I=0;215.+I*430.<Path.Length();++I)
        {
            const double S=215.+I*430.;
            const V2 P=Path.At(S),X=Path.Tangent(S);
            const int32 Habitat=LandUse(P,Stock);
            if (IsWater(P)) continue;
            const bool Lamp=Habitat==2 || (I%5==0);
            const V2 Side=Left(X)*((I&1)?1.:-1.);
            const V2 Q=P+Side*(Habitat==2?126.:109.);
            if (IsWater(Q)||!InBounds(Q,12.)||NearBuilding(Q,23.,Stock)||NearWall(Q,22.,Walls)) continue;
            double EdgeDistance;
            ClosestStrip(Q,Roads,EdgeDistance);
            if (EdgeDistance<(Habitat==2?103.:81.)) continue;
            if (Lamp)
            {
                if (UsedLamps.ContainsByPredicate([&](V2 L){return (L-Q).SizeSquared()<FMath::Square(220.);} )) continue;
                UsedLamps.Add(Q);
                auto& L=Add(Out,K::Lamp,Q,Z(Q)-3.,X,38.,38.,176.,Path.Id,11,I);
                L.C.Y=Habitat;
            }
            else
            {
                auto& F=Add(Out,K::Flowers,Q,Z(Q)-1.,X,84.,67.,36.,Path.Id,12,I);
                F.C.Y=Habitat;
            }
        }
}

void Vegetation(const FRoadModel& Roads,const TArray<FHouse>& Stock,const TArray<FTownSite>& Walls,TArray<FTownSite>& Out)
{
    for (int32 I=0;I<29;++I)
        for (int32 J=0;J<29;++J)
        {
            const uint32 Cell=I*29+J,Seed=SiteKey(0,70,Cell);
            const V2 P(-4050+I*289+(Noise(Seed,1)-.5)*177.,-4050+J*289+(Noise(Seed,2)-.5)*177.);
            if (IsWater(P)) continue;
            const bool Tree=IsForest(P)?Noise(Seed,3)<.70:Noise(Seed,3)<.075;
            const double Width=Tree?FMath::Lerp(178.,279.,Noise(Seed,4)):FMath::Lerp(48.,85.,Noise(Seed,4));
            const double Height=Tree?FMath::Lerp(368.,570.,Noise(Seed,5)):FMath::Lerp(24.,38.,Noise(Seed,5));
            const double Margin=Tree?Width*.57:Width*.35;
            if (!InBounds(P,Margin) || NearBuilding(P,Margin,Stock)||NearWall(P,Margin,Walls)) continue;
            double Dist; const FStrip* R=ClosestStrip(P,Roads,Dist);
            if (R && Dist<(R->bBridge?112.5:MaxRoadHalf)+Margin) continue;
            const double Angle=Noise(Seed,6)*2.*PI;
            auto& Site=Add(Out,Tree?K::Tree:K::Grass,P,Z(P)-2.,V2(FMath::Cos(Angle),FMath::Sin(Angle)),
                Width,Width,Height,0,Tree?9:10,Cell);
            Site.C.Y=IsForest(P)?1.:0.;
        }
}
} // namespace

TArray<FTownStroke> DemoStrokes()
{
    TArray<FTownStroke> Result;
    auto Stroke=[&](ETownBrush Brush,std::initializer_list<FVector2D> Points,int32 Windows=3,float Lift=65.f)
    {
        FTownStroke& S=Result.AddDefaulted_GetRef();
        S.Brush=Brush; S.Id=Result.Num(); S.Windows=Windows; S.FoundationHeight=Lift;
        for (FVector2D P:Points) S.Points.Add(P);
    };
    Stroke(ETownBrush::Road,{{-3980,-895},{-3020,-725},{-1930,-490},{-730,-495},{110,-575},{1250,-400},{2110,-285},{2970,-55},{4000,340}});
    Stroke(ETownBrush::Road,{{-1850,-2750},{-1760,-1430},{-1630,535},{-1380,1600},{-1340,2990}});
    Stroke(ETownBrush::Road,{{-3230,655},{-2420,610},{-1630,535},{-775,490},{-290,790}});
    Stroke(ETownBrush::Road,{{2110,-285},{2420,520},{3070,1300},{3380,2150}});
    Stroke(ETownBrush::Houses,{{-3230,-1235},{-470,-925}},4,8);
    Stroke(ETownBrush::Houses,{{-3200,-180},{-470,15}},3,84);
    Stroke(ETownBrush::Houses,{{-3150,1080},{-395,1190}},4,114);
    Stroke(ETownBrush::Wall,{{-3580,-1510},{-3440,-700},{-3445,745},{-3180,1470},{-2050,1640},{-1150,1780},{-380,1565},{-150,1045}});
    Stroke(ETownBrush::Wall,{{-3330,-1510},{-2200,-1630},{-960,-1500},{-220,-1200}});
    return Result;
}

void Build(const TArray<FTownStroke>& Strokes,TArray<FTownSite>& Sites,FTownRoadNetwork* Network)
{
    Sites.Reset();
    TArray<FPath> Roads=Paths(Strokes,ETownBrush::Road);
    SnapRoadEnds(Roads);
    FRoadModel Transport;
    for (const FPath& R:Roads) BuildRoad(R,Transport);
    MergePaintedRoads(Transport);
    if (Network) MakeGraph(Transport,*Network);
    const TArray<FHouse> Stock=Houses(Paths(Strokes,ETownBrush::Houses),Transport);
    const TArray<FGallery> Walks=Galleries(Stock,Transport);
    TArray<FTownSite> Walls;
    WallSites(Paths(Strokes,ETownBrush::Wall),Transport,Stock,Walks,Walls);
    for (const FGallery& G:Walks) EmitGallery(G,Walls);
    for (const FHouse& H:Stock) EmitHouse(H,Sites);
    Sites.Append(Walls);
    EmitRoads(Roads,Transport,Stock,Walls,Sites);
    Vegetation(Transport,Stock,Walls,Sites);
}
} // namespace MedievalTown
