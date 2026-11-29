#if WITH_DEV_AUTOMATION_TESTS

#include "TownTrafficRoutes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTownMarketRouting, "DreamComputeShader.Villagers.MarketRoutes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTownMarketRouting::RunTest(const FString&)
{
    const TArray<FTownStroke> Layout = FTownTrafficRoutes::MarketStrokes();
    const auto BaseTown = MedievalTown::DemoStrokes();
    TestEqual(TEXT("Traffic demo adds its own five road strokes"), Layout.Num(), BaseTown.Num()+5);
    double ViaMain = 0, ViaBypass = 0;
    for (int32 Mask = 0; Mask < 4; ++Mask)
    {
        auto Drawing = Layout;
        Drawing.RemoveAll([Mask](const FTownStroke& S)
        {
            return (S.Id == FTownTrafficRoutes::MainBridge && !(Mask & 1)) ||
                   (S.Id == FTownTrafficRoutes::BypassBridge && !(Mask & 2));
        });
        FTownRoadNetwork Graph;
        TArray<FTownSite> Sites;
        MedievalTown::Build(Drawing, Sites, &Graph);
        FTownTrafficRoutes Routes;
        FString Error;
        if (!TestTrue(TEXT("Valid graph"), Routes.Build(Graph,Error))) return false;
        if (!TestTrue(TEXT("Both market stalls are anchored to roads"), Routes.WestMarket != Routes.NoMarket && Routes.EastMarket != Routes.NoMarket)) return false;
        const float Distance = Routes.Nodes[Routes.WestMarket].Flow.W;
        TestTrue(TEXT("Undirected street graph has reciprocal travel costs"),
            FMath::IsNearlyEqual(Distance, Routes.Nodes[Routes.EastMarket].Flow.Z, .01f));
        if (!Mask)
        {
            TestTrue(TEXT("Disconnected market pair has no next hop or route cost"),
                Routes.Nodes[Routes.WestMarket].Flow.Y == -1 && Distance == -1);
            continue;
        }
        int32 Node = int32(Routes.WestMarket), WetSteps = 0;
        for (int32 Step = 0; Step < Graph.Nodes.Num() && Node != int32(Routes.EastMarket); ++Step)
        {
            const auto& Record = Routes.Nodes[Node];
            const int32 Next = int32(Record.Flow.Y);
            if (!TestTrue(TEXT("Route uses strictly decreasing remaining cost"),
                Routes.Nodes.IsValidIndex(Next) && Routes.Nodes[Next].Flow.W < Record.Flow.W)) return false;
            if (Record.Site.W == 0.f)
            {
                ++WetSteps;
                TestTrue(TEXT("Villagers stay above water on the chosen crossing"),
                    Record.Site.Z >= 110 && ((Mask & 1) ? Record.Site.Y < 0 : Record.Site.Y > 1000));
            }
            Node = Next;
        }
        TestTrue(TEXT("Can walk the route to the opposite market across a live bridge"),
            WetSteps > 0 && Node == int32(Routes.EastMarket));
        if (Mask == 1) ViaMain = Distance;
        if (Mask == 2) ViaBypass = Distance;
        if (Mask == 3) TestTrue(TEXT("When both bridges are open the shorter route wins"), FMath::IsNearlyEqual(double(Distance),ViaMain,.01));
    }
    TestTrue(TEXT("The northern crossing is a genuine longer detour"), ViaBypass > 1.8 * ViaMain);
    FTownTrafficRoutes Empty;
    FString Error;
    TestTrue(TEXT("Empty town publishes zero nodes and two absent markets"),
        Empty.Build({},Error) && Empty.Nodes.IsEmpty() && Empty.WestMarket == Empty.NoMarket && Empty.EastMarket == Empty.NoMarket);
    AddInfo(FString::Printf(TEXT("Market routes: main %.1f cm, bypass %.1f cm, neither -1"), ViaMain, ViaBypass));
    return true;
}

#endif
