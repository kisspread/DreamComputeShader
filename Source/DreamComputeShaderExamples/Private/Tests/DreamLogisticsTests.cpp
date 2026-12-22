#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Logistics/DreamLogistics.h"
#include "DreamPipelineGPU.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamRemoteNetwork, "DreamComputeShader.Logistics.Headless",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamRemoteNetwork::RunTest(const FString&)
{
    using namespace DreamLogistics;
    FNetwork Model;
    Model.Reset(64);
    Model.Slots=32;
    const auto Opening=Model.Balance();
    for(int I=0;I<8;++I) Model.Step();
    TestEqual(TEXT("No delivery before the 8-slot trip"),Model.Read(1).Empty,0u);
    Model.Step();
    TestEqual(TEXT("Site 0 feeds site 1"),Model.Read(1).Empty,1u);
    TestEqual(TEXT("No same-tick reuse"),Model.Read(1).Full,0u);
    Model.Step();
    TestEqual(TEXT("Previous arrival can be filled"),Model.Read(1).Full,1u);
    Model.Slots=0;
    const uint64 Before=Model.Checksum();
    for(int I=0;I<40;++I) Model.Step();
    TestTrue(TEXT("Outage freezes stock, belt, pump and meter"),Before==Model.Checksum());

    Model.Slots=32;
    Model.CutCircuit=1;
    const auto PoweredBefore=Model.Read(32).Powered;
    for(int I=0;I<260;++I) Model.Step();
    const auto Stopped=Model.Read(32);
    TestEqual(TEXT("Downstream has no local power"),Stopped.Powered,PoweredBefore);
    TestEqual(TEXT("Upstream fills finite tank"),Stopped.Water,CapacityL);
    TestEqual(TEXT("Belt backs up at destination"),Stopped.Empty,BinCapacity);
    const auto Locked=Model.Read(31);
    for(int I=0;I<32;++I) Model.Step();
    TestEqual(TEXT("Pump throttles at capacity"),Model.Read(31).Drawn,Locked.Drawn);
    TestEqual(TEXT("Stops injecting into blocked belt"),Model.Read(31).Blanks,Locked.Blanks);
    TestEqual(TEXT("Keeps the loaded belt"),Model.Read(31).Belt,Locked.Belt);
    TestTrue(TEXT("Belt not discarded on stop"),(Locked.Belt&128u)!=0);

    Model.CutCircuit=MaxSites;
    Model.bCollect=false;
    for(int I=0;I<64;++I) Model.Step();
    TestEqual(TEXT("No pickups: product warehouse fills"),Model.Read(32).Full,BinCapacity);
    const auto SoldBefore=Model.Read(32).Shipped;
    Model.bCollect=true;
    Model.bPump=false;
    const auto Remaining=Model.Read(32).Water;
    for(int I=0;I<32;++I) Model.Step();
    TestTrue(TEXT("Stock drains after power returns"),Model.Read(32).Water<Remaining);
    TestTrue(TEXT("Collector resumes"),Model.Read(32).Shipped>SoldBefore);
    const auto Final=Model.Balance();
    TestTrue(TEXT("Every litre and can accounted for"),Opening.Liters==Final.Liters && Final.Cans==Opening.Cans);

    Model.Reset(32);
    Model.Slots=1;
    for(int I=0;I<32;++I) Model.Step();
    for(int I=0;I<32;++I)
        TestEqual(TEXT("Round-robin fairness"),Model.Read(I).Powered,1u);

    Model.Reset(MaxSites);
    const auto Start=Model.Balance();
    const double Begin=FPlatformTime::Seconds();
    for(int I=0;I<240;++I) Model.Step();
    const double Elapsed=FPlatformTime::Seconds()-Begin;
    const auto End=Model.Balance();
    AddInfo(FString::Printf(TEXT("No actors or rendering | sites=%d 60 simulated seconds, collected=%llu, water delta=%lld L, packaging delta=%lld, CPU mean=%.4f ms/quantum"),
        Model.Num(),End.Collected,End.Liters-Start.Liters,End.Cans-Start.Cans,Elapsed*1000/240));
    TestTrue(TEXT("Production without a view"),End.Collected>0 && End.Liters==Start.Liters && End.Cans==Start.Cans);
    TestTrue(TEXT("No oversubscription of power budget"),End.PowerTicks<=uint64(240)*Model.Slots*(MaxSites/CircuitWidth));
    for(int I=0;I<Model.Num();++I)
    {
        const auto& S=Model.Read(I);
        if(S.Water>CapacityL || S.Empty>BinCapacity || S.Full>BinCapacity || S.Belt>255)
        {
            AddError(TEXT("Capacity violation"));
            break;
        }
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamLogisticsParity,"DreamComputeShader.Logistics.Parity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamLogisticsParity::RunTest(const FString&)
{
    using namespace DreamLogistics;
    FString Error;
    for(int Sites : {1,31,32,37,128,2051})
    {
        FNetwork CPU;
        CPU.Reset(Sites);
        for(int i=0;i<11;++i) CPU.Step();
        FDreamPipelineGPU GPU;
        if(!CPU.InitGPU(GPU,Error)) {AddError(Error);return false;}
        for(int i=0;i<160;++i)
        {
            CPU.bCollect=i<36 || i>=86;
            CPU.bPump=i<106 || i>135;
            CPU.CutCircuit=i>=20 && i<50 ? 1 : MaxSites;
            CPU.Slots=i<12 ? 0 : i<80 ? 32 : i<140 ? 13 : 3;
            if(!CPU.StepGPU(GPU,Error)) {AddError(Error);return false;}
            CPU.Step();
            if ((i==11 || i==12 || i==13 || i==19 || i==20 || i==24 || i==35 || i==49 || i==85 || i==139 || i==159) && !CPU.MatchesGPU(GPU,Error))
            {
                AddError(FString::Printf(TEXT("%d stations: %s"),Sites,*Error));
                return false;
            }
        }
    }
    return !HasAnyErrors();
}
#endif
