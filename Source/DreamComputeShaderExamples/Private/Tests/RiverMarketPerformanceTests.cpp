#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamTownTraffic.h"
#include "DynamicRHI.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayInEditorDataTypes.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Tests/AutomationEditorCommon.h"

namespace RiverMarketPerf
{
constexpr int32 Warmup=16;
constexpr int32 Samples=64;
constexpr float Step=1.f/30.f;

struct FSample
{
    FRenderQueryRHIRef Begin,End;
    double QueueUs=0;
};

// All work between the timestamp pairs is submitted by StepSimulation on the graphics queue.
// Read queries only after the entire sample series. No per-frame buffer inspections or waits.
bool Measure(FAutomationTestBase& Test, ADreamTownTraffic& Sim, int32 Count, bool Dense, bool EditBridge, FString& Csv)
{
    if (!Sim.RestartTraffic(Count,Dense)) { Test.AddError(Sim.LastError); return false; }
    Sim.bRunSimulation=false;
    for (int I=0;I<Warmup;++I) if (!Sim.StepSimulation(Step)) {Test.AddError(Sim.LastError);return false;}
    auto Pop=Sim.InspectIntegers(TEXT("Population"));
    if (!Test.TestTrue(TEXT("Benchmark population is live"),Pop.Num()==4 && Pop[0]==Count)) return false;

    TArray<FSample> Times;
    Times.SetNum(Samples);
    ENQUEUE_RENDER_COMMAND(MarketAllocateTimers)([&Times](FRHICommandListImmediate&)
    {
        for (auto& S:Times) {S.Begin=RHICreateRenderQuery(RQT_AbsoluteTime); S.End=RHICreateRenderQuery(RQT_AbsoluteTime);}
    });
    FlushRenderingCommands();
    TArray<double> SubmitUs, EditUs;
    for (int I=0; I<Times.Num(); ++I)
    {
        const auto& S=Times[I];
        double EditCost=0;
        if (EditBridge)
        {
            const double EditStart=FPlatformTime::Seconds();
            if (!Sim.SetCrossing(10,(I%2)!=0)) { Test.AddError(TEXT("Could not alternate the main bridge")); return false; }
            EditCost=(FPlatformTime::Seconds()-EditStart)*1.e6;
        }
        EditUs.Add(EditCost);
        ENQUEUE_RENDER_COMMAND(MarketBeginSample)([Q=S.Begin](FRHICommandListImmediate& Cmd){Cmd.EndRenderQuery(Q);});
        const double Start=FPlatformTime::Seconds();
        if (!Sim.StepSimulation(Step)) {Test.AddError(Sim.LastError); return false;}
        SubmitUs.Add((FPlatformTime::Seconds()-Start)*1.e6);
        ENQUEUE_RENDER_COMMAND(MarketEndSample)([Q=S.End](FRHICommandListImmediate& Cmd){Cmd.EndRenderQuery(Q);});
    }
    ENQUEUE_RENDER_COMMAND(MarketReadTimers)([&Times](FRHICommandListImmediate& Cmd)
    {
        Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
        for (auto& S:Times)
        {
            uint64 A=0,B=0;
            if (RHIGetRenderQueryResult(S.Begin,A,true) && RHIGetRenderQueryResult(S.End,B,true) && B>A)
                S.QueueUs=double(B-A);
        }
    });
    FlushRenderingCommands();
    TArray<double> QueueUs;
    const TCHAR* Pattern=Dense?TEXT("crowded"):TEXT("distributed");
    const TCHAR* Change=EditBridge?TEXT("toggle_bridge"):TEXT("steady");
    for (int I=0;I<Samples;++I)
    {
        const auto& S=Times[I];
        if (S.QueueUs<=0) { Test.AddError(TEXT("D3D12 timestamp pair was unavailable")); return false; }
        Csv+=FString::Printf(TEXT("%d,%s,%s,%d,%.0f,%.2f,%.2f\n"),Count,Pattern,Change,I,S.QueueUs,SubmitUs[I],EditUs[I]);
        QueueUs.Add(S.QueueUs);
    }
    QueueUs.Sort(); SubmitUs.Sort(); EditUs.Sort();
    Test.AddInfo(FString::Printf(TEXT("%d %s %s: simulation graphics queue P50=%.3f ms P95=%.3f ms; CPU submit P50=%.3f ms; GT edit P95=%.3f ms; %d samples"),
        Count,Pattern,Change,QueueUs[31]/1000.,QueueUs[60]/1000.,SubmitUs[31]/1000.,EditUs[60]/1000.,Samples));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRiverMarketTimings,"DreamComputeShader.RiverMarket.SimulationTimings",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::PerfFilter|EAutomationTestFlags::NonNullRHI)
bool FRiverMarketTimings::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress() || !GSupportsTimestampRenderQueries) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_RiverMarket");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Deadline=FPlatformTime::Seconds()+90,
        Case=0, Csv=FString(TEXT("population,spawn_pattern,route_change,sample,gpu_queue_us,cpu_submission_us,cpu_edit_us\n"))]() mutable
    {
        UWorld* W=GEditor->PlayWorld;
        ADreamTownTraffic* Sim=nullptr;
        if (W) for (TActorIterator<ADreamTownTraffic> It(W);It;++It){Sim=*It;break;}
        if (!Sim || Sim->MarketDistanceCm<=0)
        {
            if (FPlatformTime::Seconds()<Deadline) return false;
            AddError(TEXT("Missing running market with connected destinations")); return true;
        }
        if (!Case) AddInfo(FString::Printf(TEXT("Adapter %s; fixed 1/30 s simulation; no rendering in timestamp window"),*GRHIAdapterName));
        const int32 Counts[]={144,2048,10000};
        const bool EditBridge=Case==6;
        if (!RiverMarketPerf::Measure(*this,*Sim,EditBridge?10000:Counts[Case/2],(Case%2)!=0,EditBridge,Csv)) return true;
        if (++Case<7) return false;
        const FString Dir=FPaths::ProjectSavedDir()/TEXT("Validation/RiverMarket");
        IFileManager::Get().MakeDirectory(*Dir,true);
        TestTrue(TEXT("Write individual timing samples"),FFileHelper::SaveStringToFile(Csv,*(Dir/TEXT("timings.csv"))));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}


// This second test measures elapsed time between consecutive on-screen game viewport draws.
// RHI frame cycles are the engine-wide GPU frame timing, not a second timestamp of the movement pass.
#include "Camera/CameraActor.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

namespace RiverMarketPerf
{
constexpr int32 RenderWarmup=36;
constexpr int32 RenderSamples=72;
constexpr int32 Populations[]={144,2048,10000};
struct FDrawSample { uint64 Frame; double WallMs; double EngineGpuMs; };

struct FRenderSeries
{
    TWeakObjectPtr<UGameViewportClient> Client;
    FDelegateHandle DrawHandle;
    TArray<TPair<IConsoleVariable*, FString>> SavedCVars;
    TArray<FDrawSample> Samples;
    FString Csv=TEXT("population,spawn_pattern,viewport_width,viewport_height,engine_frame,draw_interval_ms,engine_gpu_frame_ms\n");
    FIntPoint Size=FIntPoint::ZeroValue;
    uint64 PreviousFrame=MAX_uint64;
    double PreviousTime=0.;
    int32 Warm=0, Case=0, ResizeRetries=0;
    bool bFixedSizeRequested = false;

    void Attach(UGameViewportClient& GameClient)
    {
        Client=&GameClient;
        Size=GameClient.Viewport->GetSizeXY();
        for (const TCHAR* Name : {TEXT("t.MaxFPS"),TEXT("r.VSync"),TEXT("r.VSyncEditor")})
        {
            IConsoleVariable* Var=IConsoleManager::Get().FindConsoleVariable(Name);
            if (!Var) continue;
            SavedCVars.Emplace(Var,Var->GetString());
            Var->SetWithCurrentPriority(0);
        }
        DrawHandle=GameClient.OnDrawn().AddRaw(this,&FRenderSeries::OnDraw);
    }
    ~FRenderSeries()
    {
        if (Client.IsValid()) Client->OnDrawn().Remove(DrawHandle);
        for (const auto& Saved:SavedCVars) Saved.Key->SetWithCurrentPriority(*Saved.Value);
    }
    void OnDraw()
    {
        if (PreviousFrame==GFrameCounter) return;
        PreviousFrame=GFrameCounter;
        const double Now=FPlatformTime::Seconds();
        if (Warm>=0 && Warm++>=RenderWarmup && Samples.Num()<RenderSamples)
        {
            const uint32 Cycles=RHIGetGPUFrameCycles();
            Samples.Add({GFrameCounter,(Now-PreviousTime)*1000.,Cycles ? FPlatformTime::ToMilliseconds(Cycles) : 0.});
        }
        PreviousTime=Now;
    }
    bool StartCase(FAutomationTestBase& Test,ADreamTownTraffic& Traffic)
    {
        Samples.Reset(RenderSamples);
        Warm=0;
        Traffic.bRunSimulation=true;
        if (Traffic.RestartTraffic(Populations[Case/2],(Case%2)!=0)) return true;
        Test.AddError(Traffic.LastError); return false;
    }
    void FinishCase(FAutomationTestBase& Test)
    {
        const int32 Count=Populations[Case/2];
        const TCHAR* Pattern=Case%2 ? TEXT("crowded") : TEXT("distributed");
        TArray<double> Wall,Gpu;
        for (const auto& S:Samples)
        {
            Wall.Add(S.WallMs);
            if (S.EngineGpuMs>0.) Gpu.Add(S.EngineGpuMs);
            Csv+=FString::Printf(TEXT("%d,%s,%d,%d,%llu,%.3f,%s\n"),Count,Pattern,Size.X,Size.Y,S.Frame,S.WallMs,
                S.EngineGpuMs>0. ? *FString::Printf(TEXT("%.3f"),S.EngineGpuMs) : TEXT(""));
        }
        Wall.Sort(); Gpu.Sort();
        auto Quantile=[](const TArray<double>& Values,double Fraction)
        {
            return Values[FMath::Clamp(FMath::CeilToInt(Values.Num()*Fraction)-1,0,Values.Num()-1)];
        };
        const FString GpuResult=Gpu.Num()==Samples.Num()
            ? FString::Printf(TEXT("RHI GPU frame P50=%.3f P95=%.3f ms"),Quantile(Gpu,.50),Quantile(Gpu,.95))
            : FString::Printf(TEXT("RHI GPU frame timing incomplete (%d/%d valid); see raw samples"),Gpu.Num(),Samples.Num());
        Test.AddInfo(FString::Printf(TEXT("%d %s %dx%d: rendered PIE draw interval P50=%.3f P95=%.3f ms, %s"),
            Count,Pattern,Size.X,Size.Y,Quantile(Wall,.50),Quantile(Wall,.95),*GpuResult));
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRiverMarketRenderedTimings,"DreamComputeShader.RiverMarket.RenderedTimings",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::PerfFilter|EAutomationTestFlags::NonNullRHI)

bool FRiverMarketRenderedTimings::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_RiverMarket");
    auto* Settings=DuplicateObject<ULevelEditorPlaySettings>(GetDefault<ULevelEditorPlaySettings>(),GetTransientPackage());
    Settings->NewWindowWidth=1280; Settings->NewWindowHeight=720;
    Request.EditorPlaySettings=Settings;
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Run=MakeShared<RiverMarketPerf::FRenderSeries>(),
        Deadline=FPlatformTime::Seconds()+180.]()
    {
        if (FPlatformTime::Seconds()>Deadline) { AddError(TEXT("Timed out waiting for rendered market frames")); return true; }
        UWorld* World=GEditor->PlayWorld;
        UGameViewportClient* Client=World ? World->GetGameViewport() : nullptr;
        if (!Client || !Client->Viewport || Client->Viewport->GetSizeXY().GetMin()<100) return false;
        ADreamTownTraffic* Traffic=nullptr;
        for (TActorIterator<ADreamTownTraffic> It(World);It;++It){Traffic=*It;break;}
        APlayerController* PC=World->GetFirstPlayerController();
        if (!PC || !Cast<ACameraActor>(PC->GetViewTarget()) || !Traffic || Traffic->MarketDistanceCm<=0) return false;
        if (!Run->DrawHandle.IsValid())
        {
            // Offscreen PIE can report the decorated client area, even after a requested window size.
            // Fix the actual viewport for this session only, before the complete six-case series.
            if (!Run->bFixedSizeRequested)
            {
                FSceneViewport* Viewport = Client->GetGameViewport();
                if (!Viewport) return false;
                Viewport->SetFixedViewportSize(1280,720);
                Run->bFixedSizeRequested = true;
                return false;
            }
            if (Client->Viewport->GetSizeXY() != FIntPoint(1280,720))
            {
                if (++Run->ResizeRetries >= 90)
                {
                    AddError(FString::Printf(TEXT("Could not lock a 1280x720 draw surface, got %s"),
                        *Client->Viewport->GetSizeXY().ToString()));
                    return true;
                }
                return false;
            }
            Run->Attach(*Client);
            AddInfo(FString::Printf(TEXT("Rendered standalone PIE window %dx%d; camera %s; adapter %s; wall includes editor/game/render/present, RHI frames include all GPU work"),
                Run->Size.X,Run->Size.Y,*PC->GetViewTarget()->GetActorNameOrLabel(),*GRHIAdapterName));
            return !Run->StartCase(*this,*Traffic);
        }
        if (Run->Samples.Num()<RiverMarketPerf::RenderSamples) return false;
        if (Client->Viewport->GetSizeXY()!=Run->Size) {AddError(TEXT("Viewport resized during rendered timing"));return true;}
        auto Pop=Traffic->InspectIntegers(TEXT("Population"));
        if (!TestTrue(TEXT("Rendered workload has requested people"),Pop.Num()==4 && Pop[0]==RiverMarketPerf::Populations[Run->Case/2]))
            return true;
        Run->FinishCase(*this);
        if (++Run->Case<6) return !Run->StartCase(*this,*Traffic);
        const FString Dir=FPaths::ProjectSavedDir()/TEXT("Validation/RiverMarket");
        IFileManager::Get().MakeDirectory(*Dir,true);
        TestTrue(TEXT("Write raw rendered draw intervals and RHI frames"),FFileHelper::SaveStringToFile(Run->Csv,*(Dir/TEXT("rendered-timings.csv"))));
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
