#if WITH_DEV_AUTOMATION_TESTS

#include "Cistern/DreamFloodGrid.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamFloodBudget, "DreamComputeShader.Cistern.FloorBudget",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamFloodBudget::RunTest(const FString&)
{
    FDreamFloodGrid Grid;
    Grid.Step(1.0/60);
    TestEqual(TEXT("Dry tray stays empty"),Grid.Volume(),0.0);
    const FVector2D Corner(-317.5,-197.5), Middle(2.5,2.5), Rest=FVector2D::ZeroVector;
    Grid.Add(Corner,1.5,Rest,0); // 60 cm at the rim, spill 40 cm over an area of 25 cm²
    Grid.Add(Middle,1.5,Rest,0);
    TestEqual(TEXT("Only excess above edge leaves, corners counted once"),Grid.SpillEdges(20),1.0,1.e-10);
    TestEqual(TEXT("Interior does not spill remotely"),Grid.Depth(Middle),60.0,1.e-10);
    TestEqual(TEXT("Rim retains 20 cm"),Grid.Depth(Corner),20.0,1.e-10);
    TestEqual(TEXT("No second spill from an unchanged state"),Grid.SpillEdges(20),0.0);
    TestEqual(TEXT("Local drain cannot take more than its footprint"),Grid.Take(Corner,20,1),0.5,1.e-10);
    TestEqual(TEXT("Local drain does not reach interior"),Grid.Volume(),1.5,1.e-10);

    Grid.Reset();
    Grid.SetSolidDisc(FVector2D::ZeroVector,42.0);
    Grid.Add(FVector2D::ZeroVector,0.35,Rest,2);
    TestEqual(TEXT("Impacts on solids relocate without losing water"), Grid.Volume(),0.35,1.e-10);
    TestEqual(TEXT("Solid stays dry"),Grid.Depth(FVector2D::ZeroVector),0.0);

    double Expected=0.35;
    TArray<FVector4f> Packed;
    for (int32 Step=0; Step<600; ++Step)
    {
        const double Amount=Step<360 ? 1.2 : 0.0;
        Grid.Add(FVector2D(-66,27),Amount,FVector2D(290,-72),12);
        Expected+=Amount;
        Grid.Step(1.0/60);
        const double Removed=Grid.Take(FVector2D(-136,47),0.12,20);
        if (!(Removed>=0 && Removed<=0.12)) {AddError(TEXT("Drain overdraw")); return false;}
        Expected-=Removed+Grid.SpillEdges(20);
        if ((Step+1)%30==0)
        {
            Grid.Pack(Packed);
            if (Packed.Num()!=FDreamFloodGrid::Width*FDreamFloodGrid::Height) return false;
            for (const FVector4f& V:Packed)
            {
                if (!FMath::IsFinite(V.X) || !FMath::IsFinite(V.Y) || !FMath::IsFinite(V.Z) ||
                    !FMath::IsFinite(V.W) || (V.X<0 && V.X!=-1) || V.W<0 || V.W>1)
                {
                    AddError(TEXT("Invalid depth, flow or foam after concentrated jet impact"));
                    return false;
                }
            }
        }
    }
    TestEqual(TEXT("Floor mass matches source, rim losses and drain"),Grid.Volume(),Expected,1.e-6);
    TestTrue(TEXT("Drain received water"),Expected < 432.34);
    TestEqual(TEXT("DCS footprint has negative depth for solid cells"),
        Packed[(FDreamFloodGrid::Height/2)*FDreamFloodGrid::Width+FDreamFloodGrid::Width/2].X,-1.f);
    TestEqual(TEXT("Full drain returns all water"),Grid.Take(Middle,10000,500),Expected,1.e-6);
    Grid.Step(1.0/60);
    TestEqual(TEXT("Drained tray remains empty"),Grid.Volume(),0.0,1.e-10);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamFloodWaves, "DreamComputeShader.Cistern.FloorWaves",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamFloodWaves::RunTest(const FString&)
{
    FDreamFloodGrid Grid;
    // One full column of solid cells separates two closed compartments.
    for (int32 Y=0; Y<FDreamFloodGrid::Height; ++Y)
        Grid.SetSolidDisc(FVector2D(2.5,-197.5+Y*5),2.4);

    const FVector2D Source(-77.5,2.5);
    Grid.Add(Source,25,FVector2D(120,0),25);
    TestTrue(TEXT("Injected momentum points downstream"),Grid.Velocity(Source).X>0);
    TestEqual(TEXT("Probe dry before first wave"),Grid.Depth(FVector2D(-27.5,2.5)),0.0);
    double Front=0;
    for (int32 Step=0; Step<300; ++Step)
    {
        Grid.Step(1.0/60);
        Front=FMath::Max(Front,Grid.Depth(FVector2D(-27.5,2.5)));
    }
    TestTrue(TEXT("Wave wets a dry probe 50 cm away"),Front>0.05);
    TestEqual(TEXT("Wall is watertight"),Grid.Take(FVector2D(112.5,2.5),100,109),0.0);
    TestEqual(TEXT("Closed tray retains entire pulse"),Grid.Volume(),25.0,1.e-7);
    return true;
}
#endif
