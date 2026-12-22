#include "TownTrafficRoutes.h"

namespace
{
FTownStroke Road(int32 Id, std::initializer_list<FVector2D> Points)
{
    FTownStroke Stroke;
    Stroke.Id = Id;
    Stroke.Brush = ETownBrush::Road;
    for (const FVector2D& P : Points) Stroke.Points.Add(P);
    return Stroke;
}
struct FLink { int32 To; double Length; };
struct FVisit
{
    double Distance;
    int32 Node;
    bool operator<(const FVisit& Other) const
    {
        return Distance < Other.Distance || (Distance == Other.Distance && Node < Other.Node);
    }
};

uint32 FindMarket(const TArray<FTownTrafficNode>& Nodes, FVector2D Position, int32 Bank)
{
    uint32 Best = FTownTrafficRoutes::NoMarket;
    // A removed market street is a missing destination. Do not silently bind a stall to some distant road.
    double Closest = FMath::Square(225.);
    for (int32 I = 0; I < Nodes.Num(); ++I)
    {
        const FVector4f& Site = Nodes[I].Site;
        const double D2 = FVector2D::DistSquared(Position, FVector2D(Site.X, Site.Y));
        if (Site.W == Bank && D2 < Closest) { Closest = D2; Best = uint32(I); }
    }
    return Best;
}

void RouteTo(uint32 Market, int32 Destination, const TArray<TArray<FLink>>& Neighbors, TArray<FTownTrafficNode>& Nodes)
{
    if (Market == FTownTrafficRoutes::NoMarket) return;
    TArray<double> Distance;
    Distance.Init(TNumericLimits<double>::Max(), Nodes.Num());
    Distance[Market] = 0;
    Nodes[Market].Flow[Destination] = float(Market);
    Nodes[Market].Flow[2 + Destination] = 0;
    TArray<FVisit> Queue;
    Queue.HeapPush(FVisit{0, int32(Market)});
    while (!Queue.IsEmpty())
    {
        FVisit From;
        Queue.HeapPop(From, EAllowShrinking::No);
        if (From.Distance != Distance[From.Node]) continue;
        for (const FLink& Edge : Neighbors[From.Node])
        {
            const double Candidate = From.Distance + Edge.Length;
            if (Candidate >= Distance[Edge.To]) continue;
            Distance[Edge.To] = Candidate;
            Nodes[Edge.To].Flow[Destination] = float(From.Node);
            Nodes[Edge.To].Flow[2 + Destination] = float(Candidate);
            Queue.HeapPush(FVisit{Candidate, Edge.To});
        }
    }
}
}

TArray<FTownStroke> FTownTrafficRoutes::MarketStrokes()
{
    TArray<FTownStroke> Layout = MedievalTown::DemoStrokes();
    // Each crossing is an independent stroke, with sufficiently long dry approaches for its deck ramp.
    const FVector2D WestEntry(-310,-540), EastEntry(1350,-390);
    const FVector2D WestBypass(260,1080), EastBypass(1940,1080);
    Layout[0] = Road(Layout[0].Id, {{-3980,-895},{-3020,-725},{-1930,-490},WestLocation(),WestEntry});
    Layout.Add(Road(MainBridge, {WestEntry, EastEntry}));
    Layout.Add(Road(BypassBridge, {WestBypass, EastBypass}));
    Layout.Add(Road(12, {EastEntry, EastLocation(), {2970,-55}, {4000,340}}));
    Layout.Add(Road(13, {WestEntry, {-65,50}, {80,620}, WestBypass}));
    Layout.Add(Road(14, {EastEntry, {1570,75}, {1740,650}, EastBypass}));
    return Layout;
}

bool FTownTrafficRoutes::Build(const FTownRoadNetwork& Graph, FString& Error)
{
    Error.Reset();
    if (Graph.Nodes.Num() > Capacity || Graph.Heights.Num() != Graph.Nodes.Num())
    {
        Error = FString::Printf(TEXT("Traffic graph has %d nodes and %d heights; capacity is %d."),
            Graph.Nodes.Num(), Graph.Heights.Num(), Capacity);
        return false;
    }
    TArray<FTownTrafficNode> Result;
    Result.Reserve(Graph.Nodes.Num());
    for (int32 I = 0; I < Graph.Nodes.Num(); ++I)
    {
        const FVector2D P = Graph.Nodes[I];
        const float Bank = MedievalTown::IsWater(P) ? 0.f : (P.X < MedievalTown::RiverX(P.Y) ? -1.f : 1.f);
        Result.Add({FVector4f(P.X, P.Y, Graph.Heights[I], Bank), FVector4f(-1, -1, -1, -1)});
    }
    TArray<TArray<FLink>> Neighbors;
    Neighbors.SetNum(Result.Num());
    for (const FIntPoint Edge : Graph.Edges)
    {
        if (!Result.IsValidIndex(Edge.X) || !Result.IsValidIndex(Edge.Y))
        {
            Error = TEXT("Traffic graph contains an invalid road endpoint.");
            return false;
        }
        const double Run = FVector2D::DistSquared(Graph.Nodes[Edge.X], Graph.Nodes[Edge.Y]);
        const double Length = FMath::Sqrt(Run + FMath::Square(Graph.Heights[Edge.X] - Graph.Heights[Edge.Y]));
        if (Length <= UE_SMALL_NUMBER) continue;
        Neighbors[Edge.X].Add({Edge.Y, Length});
        Neighbors[Edge.Y].Add({Edge.X, Length});
    }
    const uint32 West = FindMarket(Result, WestLocation(), -1);
    const uint32 East = FindMarket(Result, EastLocation(), 1);
    RouteTo(West, 0, Neighbors, Result);
    RouteTo(East, 1, Neighbors, Result);
    WestMarket = West;
    EastMarket = East;
    Nodes = MoveTemp(Result);
    return true;
}

double FTownTrafficRoutes::MarketDistance() const
{
    return WestMarket == NoMarket ? -1. : Nodes[WestMarket].Flow.W;
}
