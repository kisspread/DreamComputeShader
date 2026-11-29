#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamWatershed.h"
#include "DynamicRHI.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayInEditorDataTypes.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Tests/AutomationEditorCommon.h"

namespace ReachTiming
{
constexpr int32 StepsPerBlock = 12;
constexpr int32 MeasuredBlocks = 11;
constexpr float Dt = 1.f / 60.f;

bool Steps(ADreamWatershed& River, int32 Count)
{
    for (int32 I=0; I<Count; ++I) if (!River.StepSimulation(Dt)) return false;
    return true;
}

// Timestamp only the commands submitted by the solver. Restore, readbacks, and viewport draws run elsewhere.
bool TimedBlock(ADreamWatershed& River, double& MsPerStep)
{
    FRenderQueryRHIRef Begin;
    ENQUEUE_RENDER_COMMAND(ReachBeginTiming)([&Begin](FRHICommandListImmediate& Cmd)
    {
        Begin=RHICreateRenderQuery(RQT_AbsoluteTime);
        Cmd.EndRenderQuery(Begin);
    });
    const bool Good=Steps(River, StepsPerBlock);
    double Milliseconds=0;
    ENQUEUE_RENDER_COMMAND(ReachEndTiming)([&Begin,&Milliseconds](FRHICommandListImmediate& Cmd)
    {
        const auto End=RHICreateRenderQuery(RQT_AbsoluteTime);
        Cmd.EndRenderQuery(End);
        Cmd.SubmitCommandsHint();
        Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
        uint64 A=0, B=0;
        if (RHIGetRenderQueryResult(Begin,A,true) && RHIGetRenderQueryResult(End,B,true) && B>A)
            Milliseconds=double(B-A)/1000.0;
    });
    FlushRenderingCommands();
    MsPerStep=Milliseconds/StepsPerBlock;
    return Good && Milliseconds>0;
}

bool Measure(FAutomationTestBase& Test, ADreamWatershed& River, int32 Scenario, FString& Csv)
{
    River.bRunSimulation=false;
    if (Scenario<2)
    {
        for (const FName Key : {FName(TEXT("SourceA")),FName(TEXT("SourceB")),FName(TEXT("Drain")),
                                FName(TEXT("StageEnabled")),FName(TEXT("Outlet"))}) River.Parameters.Add(Key,0);
    }
    if (!River.RestartReach(Scenario<2)) {Test.AddError(River.RiverMessage); return false;}
    River.Parameters.Add(TEXT("DenseMode"),0);
    if (Scenario==1) River.PulseAt(FVector2D(0.31,0.48),60.f);
    if (!Steps(River,20) || !River.CaptureCheckpoint()) {Test.AddError(River.LastError); return false;}
    const TCHAR* ScenarioName=Scenario==0?TEXT("dry"):Scenario==1?TEXT("local_pulse"):TEXT("saved_reach");
    TArray<double> Times[2];
    int32 FirstTiles[2]={0,0}, LastTiles[2]={0,0};
    for (int32 Round=-2;Round<MeasuredBlocks;++Round)
    {
        for (int32 Order=0;Order<2;++Order)
        {
            // Alternate A/B ordering. Compare identical starting fields in each timed twelve-step block.
            const int32 Dense=(Order+Round+2)%2;
            if (!River.RestoreCheckpoint()) {Test.AddError(River.RiverMessage); return false;}
            River.Parameters.Add(TEXT("DenseMode"),Dense);
            if (!Steps(River,2)) {Test.AddError(River.LastError);return false;}
            const TArray<int32> Before=River.InspectIntegers(TEXT("TileCount"));
            if (Before.Num()!=1) {Test.AddError(TEXT("Missing tile count before the timing interval"));return false;}
            double Ms=0;
            if (!TimedBlock(River,Ms)) {Test.AddError(TEXT("Invalid solver submission or GPU timestamp"));return false;}
            const TArray<int32> After=River.InspectIntegers(TEXT("TileCount"));
            if (After.Num()!=1) {Test.AddError(TEXT("Missing tile count after the timing interval"));return false;}
            if (Round<0) continue;
            FirstTiles[Dense]=Before[0]; LastTiles[Dense]=After[0]; Times[Dense].Add(Ms);
            Csv+=FString::Printf(TEXT("%s,%s,%d,%d,%d,%d,%.6f\n"),ScenarioName,Dense?TEXT("dense"):TEXT("compact"),
                                    Round,StepsPerBlock,Before[0],After[0],Ms);
        }
    }
    Test.TestEqual(TEXT("Dense control dispatches every tile"),LastTiles[1],384);
    if (Scenario==0) Test.TestEqual(TEXT("A dry source-free reach schedules no flux groups"),LastTiles[0],0);
    if (Scenario==1) Test.TestTrue(TEXT("A localized disturbance leaves tiles asleep"),LastTiles[0]>0 && LastTiles[0]<384);
    for (int32 Dense=0;Dense<2;++Dense)
    {
        Times[Dense].Sort();
        Test.AddInfo(FString::Printf(TEXT("%s | %s | %s | tiles %d -> %d / 384 | GPU queue %.3f ms per fixed step, range %.3f..%.3f; median of %d blocks x %d steps"),
            *GRHIAdapterName,ScenarioName,Dense?TEXT("forced full grid"):TEXT("compact"),FirstTiles[Dense],LastTiles[Dense],
            Times[Dense][MeasuredBlocks/2],Times[Dense][0],Times[Dense].Last(),MeasuredBlocks,StepsPerBlock));
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWatershedTiming,"DreamComputeShader.Watershed.SparseTimings",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::PerfFilter|EAutomationTestFlags::NonNullRHI)
bool FWatershedTiming::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress() || !GSupportsTimestampRenderQueries) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Scenario=0,Deadline=FPlatformTime::Seconds()+90.,
        Csv=FString(TEXT("scenario,scheduling,block,steps_per_block,tiles_before,tiles_after,queue_ms_per_step\n"))]() mutable
    {
        UWorld* World=GEditor->PlayWorld;
        ADreamWatershed* River=nullptr;
        if (World) for (TActorIterator<ADreamWatershed> It(World);It;++It) {River=*It;break;}
        if (!River || !River->FlowWetMap || !River->BedCaptureCount)
        {
            if (FPlatformTime::Seconds()<Deadline) return false;
            AddError(TEXT("Waiting for the captured Stonewater Reach timed out"));return true;
        }
        if (!ReachTiming::Measure(*this,*River,Scenario,Csv)) return true;
        if (++Scenario<3) return false;
        const FString Dir=FPaths::ProjectSavedDir()/TEXT("Validation/StonewaterReach");
        IFileManager::Get().MakeDirectory(*Dir,true);
        TestTrue(TEXT("Save raw solver timings"),FFileHelper::SaveStringToFile(Csv,*(Dir/TEXT("sparse-timings.csv"))));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
