#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Logistics/DreamLogistics.h"
#include "DreamPipelineGPU.h"
#include "DynamicRHI.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

namespace DreamLogisticsPerf
{
constexpr int32 Warmup = 16;
constexpr int32 Samples = 64;

struct FInterval
{
    FRenderQueryRHIRef Begin, End;
    double QueueUs = 0;
};

bool Measure(FAutomationTestBase& Test, int32 Count, FString& Csv)
{
    DreamLogistics::FNetwork Network;
    Network.Reset(Count);
    FDreamPipelineGPU GPU;
    FString Error;
    if (!Network.InitGPU(GPU, Error)) { Test.AddError(Error); return false; }
    for (int32 I = 0; I < Warmup; ++I)
        if (!Network.StepGPU(GPU, Error)) { Test.AddError(Error); return false; }

    TArray<FInterval> Timers;
    Timers.SetNum(Samples);
    ENQUEUE_RENDER_COMMAND(LogisticsAllocateTimers)([&Timers](FRHICommandListImmediate&)
    {
        for (FInterval& Timer : Timers)
        {
            Timer.Begin = RHICreateRenderQuery(RQT_AbsoluteTime);
            Timer.End = RHICreateRenderQuery(RQT_AbsoluteTime);
        }
    });
    FlushRenderingCommands();
    TArray<double> SubmitUs, QueueUs, CpuUs;
    SubmitUs.Reserve(Samples);
    QueueUs.Reserve(Samples);
    CpuUs.Reserve(Samples);
    for (const FInterval& Timer : Timers)
    {
        if (!Timer.Begin || !Timer.End) { Test.AddError(TEXT("Missing GPU timestamp query")); return false; }
        ENQUEUE_RENDER_COMMAND(LogisticsBegin)([Q = Timer.Begin](FRHICommandListImmediate& Cmd) { Cmd.EndRenderQuery(Q); });
        const double Start = FPlatformTime::Seconds();
        if (!Network.StepGPU(GPU, Error)) { Test.AddError(Error); return false; }
        SubmitUs.Add((FPlatformTime::Seconds() - Start) * 1.e6);
        ENQUEUE_RENDER_COMMAND(LogisticsEnd)([Q = Timer.End](FRHICommandListImmediate& Cmd) { Cmd.EndRenderQuery(Q); });
    }

    // Resolve the whole series together so no inspection or CPU wait splits a step.
    ENQUEUE_RENDER_COMMAND(LogisticsReadTimers)([&Timers](FRHICommandListImmediate& Cmd)
    {
        Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
        for (FInterval& Timer : Timers)
        {
            uint64 Begin = 0, End = 0;
            if (RHIGetRenderQueryResult(Timer.Begin, Begin, true) &&
                RHIGetRenderQueryResult(Timer.End, End, true) && End > Begin)
                Timer.QueueUs = double(End - Begin);
        }
    });
    FlushRenderingCommands();
    for (const FInterval& Timer : Timers)
    {
        if (Timer.QueueUs <= 0) { Test.AddError(TEXT("Invalid graphics-queue timestamp pair")); return false; }
        QueueUs.Add(Timer.QueueUs);
    }

    // CPU state is still the original seed. Replay the exact same 80 quanta.
    for (int32 I = 0; I < Warmup; ++I) Network.Step();
    for (int32 I = 0; I < Samples; ++I)
    {
        const double Start = FPlatformTime::Seconds();
        Network.Step();
        CpuUs.Add((FPlatformTime::Seconds() - Start) * 1.e6);
    }
    if (!Network.MatchesGPU(GPU, Error)) { Test.AddError(Error); return false; }
    for (int32 I = 0; I < Samples; ++I)
        Csv += FString::Printf(TEXT("%d,%d,%.3f,%.3f,%.0f\n"),
            Count, Warmup + I + 1, CpuUs[I], SubmitUs[I], QueueUs[I]);

    CpuUs.Sort();
    SubmitUs.Sort();
    QueueUs.Sort();
    const auto Median = [](const TArray<double>& Data) { return .5 * (Data[Samples / 2 - 1] + Data[Samples / 2]); };
    constexpr int32 P95 = (Samples * 95 + 99) / 100 - 1;
    Test.AddInfo(FString::Printf(TEXT("sites=%d | us/quantum P50/P95 | CPU %.2f/%.2f | DCS enqueue %.2f/%.2f | GPU queue %.2f/%.2f | parity OK"),
        Count, Median(CpuUs), CpuUs[P95], Median(SubmitUs), SubmitUs[P95], Median(QueueUs), QueueUs[P95]));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamLogisticsScale, "DreamComputeShader.Logistics.Scale",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamLogisticsScale::RunTest(const FString&)
{
    if (!GSupportsTimestampRenderQueries)
    {
        AddError(TEXT("Graphics queue timestamps unavailable"));
        return false;
    }
    AddInfo(FString::Printf(TEXT("%s | %.2f s/quantum | %d warmup, %d samples | simulation only, final validation excluded"),
        *GRHIAdapterName, DreamLogistics::Quantum, DreamLogisticsPerf::Warmup, DreamLogisticsPerf::Samples));
    FString Csv(TEXT("sites,quantum,cpu_us,dcs_submit_us,gpu_queue_us\n"));
    for (int32 Count : {1024, 16384, 65536})
        if (!DreamLogisticsPerf::Measure(*this, Count, Csv)) return false;
    const FString Dir = FPaths::ProjectSavedDir() / TEXT("Validation/Logistics");
    IFileManager::Get().MakeDirectory(*Dir, true);
    return TestTrue(TEXT("Write logistics timing samples"),
        FFileHelper::SaveStringToFile(Csv, *(Dir / TEXT("Timing.csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
}
#endif
