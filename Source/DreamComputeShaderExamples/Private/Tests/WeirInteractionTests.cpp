#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamWeirGameMode.h"
#include "DreamGridSurface.h"
#include "Editor.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "PlayInEditorDataTypes.h"
#include "Slate/SceneViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeirPlayerInput,"DreamComputeShader.Weir.PlayerInput",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)

bool FWeirPlayerInput::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_WeaversWeir");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Stage=0,Deadline=FPlatformTime::Seconds()+60]() mutable
    {
        if (FPlatformTime::Seconds()>Deadline) { AddError(FString::Printf(TEXT("Timed out at workshop input stage %d"),Stage)); return true;}
        UWorld* W=GEditor->PlayWorld;
        auto* PC=W?Cast<ADreamWeirController>(W->GetFirstPlayerController()):nullptr;
        auto* Client=W?W->GetGameViewport():nullptr;
        auto* V=Client?Client->GetGameViewport():nullptr;
        if (!PC || !V || V->GetSizeXY().GetMin()<100 || !V->GetViewportWidget().IsValid()) return false;
        ADreamGridSurface* Water=nullptr;
        ADreamGridSurface* Sail=nullptr;
        for (TActorIterator<ADreamGridSurface> It(W);It;++It) {if(It->bVertical) Sail=*It; else Water=*It;}
        if (!Water || !Sail || !Water->NormalMap || !Sail->NormalMap) return false;
        auto Key=[PC](FKey K,EInputEvent E){PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,E,E==IE_Pressed?1:0));};
        auto Tap=[&](FKey K){Key(K,IE_Pressed); Key(K,IE_Released);};
        if (!Stage)
        {
            Water->bRunSimulation=false; Sail->bRunSimulation=false;
            Tap(EKeys::R); Tap(EKeys::Two);
            ++Stage; return false;
        }
        if (Stage==1)
        {
            if (!PC->GetViewTarget() || !PC->GetViewTarget()->ActorHasTag(TEXT("WeirBasinCamera"))) return false;
            // Project one real lattice point, then route the click back through the shipped controller.
            FVector2D Pixel;
            const FVector Aim=Water->GetActorTransform().TransformPosition(FVector(-115,-115,0));
            if (!TestTrue(TEXT("Pick point visible from basin camera"),PC->ProjectWorldLocationToScreen(Aim,Pixel))) return true;
            const auto Geometry=V->GetViewportWidget().Pin()->GetCachedGeometry();
            const auto Window=Geometry.LocalToAbsolute((Pixel/FVector2D(V->GetSizeXY()))*Geometry.GetLocalSize());
            FPointerEvent Move(FSlateApplication::CursorPointerIndex,Window,Window,TSet<FKey>(),EKeys::Invalid,0,FModifierKeysState());
            V->OnMouseMove(Geometry,Move); Tap(EKeys::LeftMouseButton);
            if (!TestTrue(TEXT("Click mapped to expected normalized cell"),
                FMath::IsNearlyEqual(Water->Parameters.FindRef(TEXT("HitU")),20./63.,.012) &&
                FMath::IsNearlyEqual(Water->Parameters.FindRef(TEXT("HitV")),20./63.,.012) &&
                Water->Parameters.FindRef(TEXT("PulseSerial"))==1.)) return true;
            if (!TestTrue(TEXT("Four water substeps completed"),Water->AdvanceSimulation(1.f/15))) return true;
            const auto Cells=Water->InspectFloats(TEXT("Water"));
            const int32 I=4*(20*64+20);
            TestTrue(TEXT("Mouse disturbance moved the water surface"),Cells.IsValidIndex(I+3) && FMath::Abs(Cells[I]+Cells[I+3])>.25f);
            Tap(EKeys::W); Tap(EKeys::Three);
            TestFalse(TEXT("W turns baseline wind off"),PC->bWindEnabled);
            if (!Sail->ResetPipeline()) {AddError(Sail->LastError);return true;}
            Key(EKeys::SpaceBar,IE_Pressed);
            ++Stage; return false;
        }
        if (Stage==2)
        {
            if (!PC->IsInputKeyDown(EKeys::SpaceBar) || !PC->GetViewTarget()->ActorHasTag(TEXT("WeirLoomCamera"))) return false;
            for (int I=0;I<12;++I) if (!Sail->AdvanceSimulation(1.f/15)) { AddError(Sail->LastError); return true; }
            const auto Positions=Sail->InspectFloats(TEXT("Particles"));
            double Farthest=0;
            for (int I=1; I<Positions.Num(); I+=4) Farthest=FMath::Max(Farthest,double(Positions[I]));
            TestTrue(TEXT("Held gust moves the mesh even when baseline wind is off"),Farthest>10.);
            Key(EKeys::SpaceBar,IE_Released); ++Stage; return false;
        }
        if (PC->IsInputKeyDown(EKeys::SpaceBar)) return false;
        Tap(EKeys::R);
        TestTrue(TEXT("Reset restores breeze"),PC->bWindEnabled);
        TestTrue(TEXT("A half-second hitch advances at most eight fixed steps"),Sail->AdvanceSimulation(.5f) &&
            FMath::IsNearlyEqual(Sail->DroppedSimulationSeconds,.5-8./60.,1.e-5));
        const float Spacing=Sail->CellSize;
        Sail->CellSize=0;
        AddExpectedMessagePlain(TEXT("Grid output sizes must match"),ELogVerbosity::Warning);
        TestFalse(TEXT("Invalid display geometry rejects initialization"),Sail->ResetPipeline());
        Sail->CellSize=Spacing;
        TestTrue(TEXT("Correcting the host alone retries init on the next advance"),Sail->AdvanceSimulation(1.f/120));
        const auto Recovered=Sail->InspectFloats(TEXT("Particles"));
        TestTrue(TEXT("Recovered state contains the hanging rest positions"),Recovered.Num()==33*25*4 &&
            FMath::IsNearlyEqual(Recovered[0],-160.f) && FMath::IsNearlyEqual(Recovered[Recovered.Num()-2],-240.f));
        Tap(EKeys::One);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

// Time consecutive simulation submissions on the D3D12 graphics queue. Read one pair per
// block, after submission, so material draws and validation readbacks stay outside the interval.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeirSolverTimings,"DreamComputeShader.Weir.SolverTimings",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::PerfFilter|EAutomationTestFlags::NonNullRHI)
bool FWeirSolverTimings::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress() || !GSupportsTimestampRenderQueries) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_WeaversWeir");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Case=0,Deadline=FPlatformTime::Seconds()+90]() mutable
    {
        UWorld* W=GEditor->PlayWorld;
        ADreamGridSurface* Sim=nullptr;
        if (W) for (TActorIterator<ADreamGridSurface> It(W);It;++It)
        {
            It->bRunSimulation=false;
            if (It->bVertical==(Case>=2)) Sim=*It;
        }
        if (!Sim || !Sim->NormalMap)
        {
            if (FPlatformTime::Seconds()<Deadline) return false;
            AddError(TEXT("Missing live D3D12 surface"));return true;
        }
        const int32 Steps=Case%2==0?1:4;
        const float Frame=Steps/60.f;
        if (!Sim->ResetPipeline()) {AddError(Sim->LastError);return true;}
        if (!Sim->bVertical)
        {
            Sim->Parameters.Add(TEXT("HitU"),.35); Sim->Parameters.Add(TEXT("HitV"),.5);
            Sim->Parameters.Add(TEXT("PulseSerial"),1+Sim->Parameters.FindRef(TEXT("PulseSerial")));
        }
        for (int I=0;I<12;++I) if (!Sim->AdvanceSimulation(Frame)) {AddError(Sim->LastError);return true;}
        constexpr int FramesPerBlock=12;
        TArray<double> BlockMs;
        for (int Block=0;Block<11;++Block)
        {
            FRenderQueryRHIRef Begin;
            ENQUEUE_RENDER_COMMAND(WeirStartTimer)([&Begin](FRHICommandListImmediate& Cmd)
            {Begin=RHICreateRenderQuery(RQT_AbsoluteTime);Cmd.EndRenderQuery(Begin);});
            bool Good=true;
            for (int F=0;F<FramesPerBlock;++F) if (!Sim->AdvanceSimulation(Frame)) {Good=false;break;}
            double Millis=0;
            ENQUEUE_RENDER_COMMAND(WeirFinishTimer)([&Begin,&Millis](FRHICommandListImmediate& Cmd)
            {
                auto End=RHICreateRenderQuery(RQT_AbsoluteTime);Cmd.EndRenderQuery(End);
                Cmd.SubmitCommandsHint();Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                uint64 B=0,E=0;
                if (RHIGetRenderQueryResult(Begin,B,true) && RHIGetRenderQueryResult(End,E,true) && E>B)
                    Millis=double(E-B)/1000.;
            });
            FlushRenderingCommands();
            if (!Good || Millis<=0) {AddError(TEXT("Solver submission or GPU timing failed: ")+Sim->LastError);return true;}
            BlockMs.Add(Millis/FramesPerBlock);
        }
        BlockMs.Sort();
        AddInfo(FString::Printf(TEXT("%s | %s | %d fixed steps/frame | median of 11 block means %.3f ms/frame (range %.3f..%.3f); 12 frames/block; drawing excluded"),
            *GRHIAdapterName,*Sim->PipelineFile,Steps,BlockMs[5],BlockMs[0],BlockMs.Last()));
        return ++Case==4;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
