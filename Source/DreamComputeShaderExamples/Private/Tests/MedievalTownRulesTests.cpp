#if WITH_DEV_AUTOMATION_TESTS

#include "MedievalTownRules.h"
#include "Misc/AutomationTest.h"

namespace
{
using Kind = ETownSiteKind;
FVector2D XY(const FTownSite& Site) { return FVector2D(Site.A.X,Site.A.Y); }
FVector2D Axis(const FTownSite& Site) { return FVector2D(FMath::Cos(Site.B.W),FMath::Sin(Site.B.W)); }
bool Is(const FTownSite& Site,Kind K) { return int32(Site.A.W)==int32(K); }
FTownStroke Stroke(ETownBrush Brush,int32 Id,FVector2D A,FVector2D B)
{
    FTownStroke S; S.Brush=Brush; S.Id=Id; S.Points={A,B}; return S;
}
int32 Count(const TArray<FTownSite>& Sites,Kind K)
{
    int32 Total=0;
    for (const auto& S:Sites) if (Is(S,K)) ++Total;
    return Total;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTownStructuralRules, "DreamComputeShader.Town.StructuralRules",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTownStructuralRules::RunTest(const FString&)
{
    const TArray<FTownStroke> Drawing=MedievalTown::DemoStrokes();
    TArray<FTownSite> Sites,Repeat;
    FTownRoadNetwork Graph;
    MedievalTown::Build(Drawing,Sites,&Graph);
    MedievalTown::Build(Drawing,Repeat);
    TestTrue(TEXT("Saved strokes fully reproduce identical site records"),
        Sites.Num()==Repeat.Num() && FMemory::Memcmp(Sites.GetData(),Repeat.GetData(),Sites.Num()*sizeof(FTownSite))==0);
    TestTrue(TEXT("Town includes multiple house rows"),Count(Sites,Kind::House)>=7);
    int32 DoorFlights=0,GalleryDecks=0,ShortPlinths=0;
    for (const FTownSite& S:Sites)
    {
        DoorFlights += Is(S,Kind::Stairs) && S.D.Z==4;
        GalleryDecks += Is(S,Kind::Landing) && S.D.Z==14;
        ShortPlinths += Is(S,Kind::Pillar) && S.C.X==1;
    }
    TestEqual(TEXT("Each raised door has an actual stair flight"),Count(Sites,Kind::House),DoorFlights);
    TestTrue(TEXT("Neighbouring porches share a traversable gallery"),GalleryDecks>0);
    TestTrue(TEXT("Near-grade corners use short masonry footings"),ShortPlinths>0);
    TestTrue(TEXT("Demo includes shore abutments and a riverbed pier"),Count(Sites,Kind::Pier)>=3);
    TestTrue(TEXT("A bridge carries a continuous road across the river"),Count(Sites,Kind::Bridge)>=3);
    TArray<int32> Degree;
    Degree.Init(0,Graph.Nodes.Num());
    for (const auto& E:Graph.Edges) { ++Degree[E.X]; ++Degree[E.Y]; }
    TestTrue(TEXT("Crossing and snapped road branches create traversable junctions"),
        Degree.ContainsByPredicate([](int32 N){return N>=3;}));
    bool Style[3]={false,false,false};
    bool HighPost=false,CorrectFeet=true,CorrectStairs=true,HasBedPier=false,FillGrounded=true;
    int32 FilledApproaches=0;
    int32 CountryLamps=0,TownLamps=0;
    for (const FTownSite& S:Sites)
    {
        const FVector2D P=XY(S);
        if (Is(S,Kind::Road))
        {
            Style[FMath::Clamp(int32(S.C.Y),0,2)]=true;
            if (S.C.Z>15.) ++FilledApproaches;
            const FVector2D U=Axis(S),V(-U.Y,U.X);
            for (double T:{-.49,0.,.49}) for (double Across:{-.5,0.,.5})
            {
                const FVector2D Q=P+U*(T*(S.B.X-1.))+V*(Across*S.B.Y);
                FillGrounded &= S.A.Z+T*S.C.X+Across*S.C.W-S.C.Z<=MedievalTown::GroundZ(Q.X,Q.Y)+1.8;
            }
        }
        if (Is(S,Kind::Lamp)) { if (S.C.Y==2) ++TownLamps; else ++CountryLamps; }
        const double Ground=MedievalTown::GroundZ(P.X,P.Y);
        if (Is(S,Kind::Pillar)||Is(S,Kind::Pier))
        {
            CorrectFeet &= S.A.Z <= Ground+.05 && S.B.Z>0;
            if (Is(S,Kind::Pillar))
            {
                const bool MeetsDeck=Sites.ContainsByPredicate([&](const FTownSite& D){
                    const bool Matches=S.D.Z==14 ? D.D.Z==14 && int32(D.D.W)/128==int32(S.D.W)/128
                        : D.D.Z==3 && int32(D.D.W)/64==int32(S.D.W)/64;
                    return Matches && Is(D,Kind::Landing) && D.D.Y==S.D.Y && FMath::Abs(D.A.Z-(S.A.Z+S.B.Z))<.05;
                });
                CorrectFeet &= MeetsDeck; HighPost |= S.B.Z>90;
            }
            else
            {
                const bool MeetsDeck=Sites.ContainsByPredicate([&](const FTownSite& D){
                    return Is(D,Kind::Bridge) && D.D.Y==S.D.Y && (P-XY(D)).Size()<.51*D.B.X+1. &&
                        FMath::Abs(D.A.Z-S.A.Z-S.B.Z)<.05;
                });
                CorrectFeet &= MeetsDeck;
                HasBedPier |= Ground<0.;
            }
        }
        if (Is(S,Kind::Stairs) && S.D.Z==4)
        {
            const FVector2D Foot=P-Axis(S)*(.5*S.B.X);
            CorrectStairs &= S.C.X>=1 && S.B.Z/S.C.X<=19.01 && S.B.X/S.C.X>=29.99 &&
                FMath::Abs(S.A.Z-MedievalTown::GroundZ(Foot.X,Foot.Y))<.1;
            const bool MeetsDoor=Sites.ContainsByPredicate([&](const FTownSite& H){
                return Is(H,Kind::House) && H.D.Y==S.D.Y && H.D.W==S.D.W &&
                    FMath::Abs((S.A.Z+S.B.Z)-H.A.Z)<.05;
            });
            CorrectStairs &= MeetsDoor;
        }
    }
    TestTrue(TEXT("Timber supports and river piers meet a deck and embed into terrain"),CorrectFeet && HighPost && HasBedPier);
    TestTrue(TEXT("Stairs reach the door from dry grade with bounded risers and tread depth"),CorrectStairs);
    TestTrue(TEXT("Raised road approaches have fill reaching the surveyed terrain"),FillGrounded && FilledApproaches>0);
    TestTrue(TEXT("Road passes through meadow, woods and settled land"),Style[0]&&Style[1]&&Style[2]);
    TestTrue(TEXT("Both country lanterns and town street lamps exist"),CountryLamps>0 && TownLamps>0);
    AddInfo(FString::Printf(TEXT("Houses=%d pillars=%d flights=%d deck strips=%d piers=%d fields=%d walls=%d road edges=%d"),
        Count(Sites,Kind::House),Count(Sites,Kind::Pillar),Count(Sites,Kind::Stairs),Count(Sites,Kind::Bridge),
        Count(Sites,Kind::Pier),Count(Sites,Kind::Grass),Count(Sites,Kind::Wall),Graph.Edges.Num()));
    double Samples[9];
    for (double& Sample:Samples)
    {
        const double Start=FPlatformTime::Seconds();
        MedievalTown::Build(Drawing,Repeat,&Graph);
        Sample=(FPlatformTime::Seconds()-Start)*1000.;
    }
    TArray<double> Ordered;
    Ordered.Append(Samples,UE_ARRAY_COUNT(Samples));
    Ordered.Sort();
    AddInfo(FString::Printf(TEXT("CPU full drawing solve after warmup (including road topology, excluding upload/GPU): "
        "median=%.3f ms, range=%.3f..%.3f ms, n=%d, sites=%d, gallery parts=%d, short masonry footings=%d"),
        Ordered[4],Ordered[0],Ordered.Last(),Ordered.Num(),Sites.Num(),GalleryDecks,ShortPlinths));

    TArray<FTownStroke> Edition={Stroke(ETownBrush::Houses,42,{-3200,-800},{-1900,-800})};
    MedievalTown::Build(Edition,Sites);
    const FTownSite* First=Sites.FindByPredicate([](const FTownSite& S){return Is(S,Kind::House);});
    if (!TestNotNull(TEXT("Initial row contains editable houses"),First)) return false;
    const FTownSite OldHouse=*First;
    const FVector2D Centre=XY(OldHouse);
    Edition.Add(Stroke(ETownBrush::Road,43,Centre+FVector2D(0,-900),Centre+FVector2D(0,900)));
    MedievalTown::Build(Edition,Sites);
    TestFalse(TEXT("Road painting clears the occupied building footprint"),
        Sites.ContainsByPredicate([&](const FTownSite& Site){return Is(Site,Kind::House) && XY(Site).Equals(Centre,1.);}));
    TestTrue(TEXT("A crossed house is relocated to a verge when space permits"),
        Sites.ContainsByPredicate([&](const FTownSite& S){return Is(S,Kind::House) && S.D.Y==OldHouse.D.Y && S.D.W==OldHouse.D.W;}));

    double Y=0.;
    const FVector2D Water(MedievalTown::RiverX(Y),Y);
    Edition={Stroke(ETownBrush::Road,50,Water+FVector2D(-850,0),Water)};
    MedievalTown::Build(Edition,Sites,&Graph);
    TestEqual(TEXT("Painting a road only halfway across water cannot build a floating bridge"),Count(Sites,Kind::Bridge),0);
    TestFalse(TEXT("Road graph stays on the bank"),
        Graph.Nodes.ContainsByPredicate([](FVector2D P){return MedievalTown::GroundZ(P.X,P.Y)<-.5;}));

    Edition={Stroke(ETownBrush::Road,51,{-2800,-700},{-1500,-700}),
             Stroke(ETownBrush::Road,52,{-2150,-1400},{-2150,-748})};
    MedievalTown::Build(Edition,Sites,&Graph);
    int32 Junction=INDEX_NONE;
    for(int32 I=0;I<Graph.Nodes.Num();++I) if (Graph.Nodes[I].Equals({-2150,-700},.5)) Junction=I;
    int32 Links=0;
    for (const FIntPoint& E:Graph.Edges) if (E.X==Junction || E.Y==Junction) ++Links;
    TestEqual(TEXT("Near-miss endpoint snaps onto the other road and forms a T-junction"),Links,3);

    Edition={Stroke(ETownBrush::Road,61,{-3200,-1350},{-1850,-1350}),
             Stroke(ETownBrush::Wall,62,{-3200,-1810},{-1850,-1810}),
             Stroke(ETownBrush::Houses,63,{-3200,-670},{-1850,-670})};
    MedievalTown::Build(Edition,Repeat);
    for (auto& Line:Edition)
    {
        const FVector2D A=Line.Points[0];
        Line.Points.Reset();
        for (int32 I=0;I<=30;++I) Line.Points.Add(A+FVector2D(45.*I,0));
    }
    MedievalTown::Build(Edition,Sites);
    TestTrue(TEXT("45 cm cursor samples and only the two endpoints produce identical geometry and IDs for all brushes"),
        Sites.Num()==Repeat.Num() && FMemory::Memcmp(Sites.GetData(),Repeat.GetData(),Sites.Num()*sizeof(FTownSite))==0);
    Edition={Stroke(ETownBrush::Wall,64,{-3200,-1810},{-1850,-1810})};
    Edition[0].Points={{-3200,-1810},{-2190,-1810},{-2610,-1810},{-1850,-1810}};
    MedievalTown::Build(Edition,Sites);
    double Measured=0.;
    for (const FTownSite& S:Sites) if (Is(S,Kind::Wall)) Measured+=S.B.X-.8;
    TestTrue(TEXT("Simplification keeps collinear brush reversals"),FMath::Abs(Measured-2190.)<.1);
    return true;
}
#endif
