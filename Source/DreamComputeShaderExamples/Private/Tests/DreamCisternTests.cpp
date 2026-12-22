#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Cistern/DreamCisternModel.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamCisternTransfer,"DreamComputeShader.Cistern.FlowAndAccounting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamCisternTransfer::RunTest(const FString&)
{
    using namespace DreamCistern;
    FModel M;
    M.Reset();
    M.Step();
    TestEqual(TEXT("Closed tank is dry"),M.Grid.Volume(),0.);
    M.Target=1.;
    for (int32 i=0;i<10;++i) M.Step();
    TestTrue(TEXT("Airborne inventory precedes impact"),M.AirLiters()>0 && M.Caught==0);
    const auto Start=M.Pots[3].Pos;
    double Peak=0,MaxBob=0,MaxError=0;
    for(int32 i=0;i<900;++i)
    {
        M.Step();
        if (i==50) Peak=M.Tanks[0].Rate;
        MaxBob=FMath::Max(MaxBob,M.Pots[3].Bottom);
        if(i%30==0) MaxError=FMath::Max(MaxError,FMath::Abs(M.Error()));
    }
    const double Movement=(M.Pots[3].Pos-Start).Size();
    AddInfo(FString::Printf(TEXT("Single 15s: %.4f L/s to %.4f L/s. Pot %.3f, basin %.3f, copper %.3f, bowl %.3f L. Overflow %.3f L. Floor %.3f L. Bowl moved %.2f cm, lift %.2f cm. max residual %.9g L"),
        Peak,M.Tanks[0].Rate,M.Pots[0].Water,M.Pots[1].Water,M.Pots[2].Water,M.Pots[3].Water,
        M.Spilled,M.Grid.Volume(),Movement,MaxBob,MaxError));
    TestTrue(TEXT("Lower head reduces rate"),M.Tanks[0].Rate<Peak-1);
    TestTrue(TEXT("Fills and spills"),M.Pots[0].Water>100 && M.Spilled>300 && M.Grid.Volume()>300);
    TestTrue(TEXT("Receives overflow"),M.Pots[1].Water>1 && M.Pots[2].Water>1);
    TestTrue(TEXT("Yellow bowl floats and drifts"),MaxBob>0.4 && Movement>5);
    TestTrue(TEXT("Steady mass balance"),MaxError<.001);
    M.Target=0;
    for(int32 i=0;i<100;++i) M.Step();
    TestTrue(TEXT("Closed and settled"),M.Flight.IsEmpty() && M.Tanks[0].Rate==0);
    M.bDrain=true;
    for(int32 i=0;i<240;++i) M.Step();
    TestTrue(TEXT("Grate drain accounted"),M.Drained>0 && FMath::Abs(M.Error())<.001);
    auto& Bowl=M.Pots[3];
    const double EmptyDraft=Bowl.Draft();
    Bowl.Water=Bowl.Capacity();
    TestTrue(TEXT("Ballast makes floating harder"),Bowl.Draft()>EmptyDraft+2);
    // The valve cannot siphon liquid below the effective outlet height.
    FTank T;
    T.Water=T.MaxWater();
    double Added=0;
    for(int32 i=0;i<8000;++i) T.Discharge(1,false,Added);
    TestTrue(TEXT("Head reaches cutoff"),FMath::IsNearlyEqual(T.Surface(),64.,1.e-5) && T.Rate<.001);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamCisternLoad,"DreamComputeShader.Cistern.SharedTray",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamCisternLoad::RunTest(const FString&)
{
    using namespace DreamCistern;
    FModel Model;
    for(int32 Count : {1,20})
    {
        Model.Reset(Count,true);
        Model.Target=1;
        Model.bMains=true;
        for(int i=0;i<420;++i) Model.Step();
        TArray<double> Times;
        for(int i=0;i<24;++i)
        {
            const double A=FPlatformTime::Seconds();
            for(int j=0;j<16;++j) Model.Step();
            Times.Add((FPlatformTime::Seconds()-A)*1000/16);
        }
        Times.Sort();
        AddInfo(FString::Printf(TEXT("%d active: CPU model ms/step median %.4f, p95 block %.4f, injected %.3f L, error %.9g L, parcels %d"),
            Count,(Times[11]+Times[12])*.5,Times[22],Model.Added,Model.Error(),Model.Flight.Num()));
        TestTrue(TEXT("Maintained source, direct jet and conservation"),Model.Added>800 && Model.Grid.Volume()>500 &&
                 FMath::Abs(Model.Tanks[0].Water-Model.Tanks[0].MaxWater())<.001 && FMath::Abs(Model.Error())<.001);
    }
    return !HasAnyErrors();
}
#endif
