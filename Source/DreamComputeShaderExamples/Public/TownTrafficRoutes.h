#pragma once

#include "MedievalTownRules.h"

// Matches RouteNode in Villagers.dcomp. Positions are in town-local centimetres.
struct FTownTrafficNode
{
    FVector4f Site; // road surface XYZ; -1 west bank, 0 river, +1 east bank
    FVector4f Flow; // next hop west/east (-1 when unreachable), remaining distances west/east
};
static_assert(sizeof(FTownTrafficNode) == 32);

struct DREAMCOMPUTESHADEREXAMPLES_API FTownTrafficRoutes
{
    static constexpr int32 Capacity = 2048;
    static constexpr int32 MainBridge = 10;
    static constexpr int32 BypassBridge = 11;
    static constexpr uint32 NoMarket = MAX_uint32;

    static FVector2D WestLocation() { return FVector2D(-730, -495); }
    static FVector2D EastLocation() { return FVector2D(2110, -285); }
    static TArray<FTownStroke> MarketStrokes();

    TArray<FTownTrafficNode> Nodes;
    uint32 WestMarket = NoMarket;
    uint32 EastMarket = NoMarket;
    bool Build(const FTownRoadNetwork& Graph, FString& Error);
    double MarketDistance() const;
};
