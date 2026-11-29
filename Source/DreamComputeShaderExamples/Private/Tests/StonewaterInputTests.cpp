#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamWatershedGameMode.h"
#include "DreamWatershed.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "PlayInEditorDataTypes.h"
#include "Slate/SceneViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReachInput,"DreamComputeShader.Watershed.PlayerControls",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FReachInput::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    FRequestPlaySessionParams Request;Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Deadline=FPlatformTime::Seconds()+55]()
    {
        UWorld* World=GEditor->PlayWorld;
        auto* PC=World?Cast<ADreamWatershedController>(World->GetFirstPlayerController()):nullptr;
        auto* River=PC?PC->River():nullptr;
        auto* Client=World?World->GetGameViewport():nullptr;
        auto* View=Client?Client->GetGameViewport():nullptr;
        if (!River || !River->FlowWetMap || !View || !View->GetViewportWidget().IsValid() || View->GetSizeXY().GetMin()<100)
        {
            if (FPlatformTime::Seconds()<Deadline) return false;
            AddError(TEXT("Stonewater PIE world, surfaces or player viewport unavailable"));return true;
        }
        auto Tap=[PC](FKey K){
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,IE_Pressed,1));
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,IE_Released,0));
        };
        River->bRunSimulation=false;
        for (FName Param:{FName(TEXT("SourceA")),FName(TEXT("SourceB")),FName(TEXT("Drain")),FName(TEXT("Outlet")),FName(TEXT("StageEnabled"))})
            River->Parameters.Add(Param,0.);
        Tap(EKeys::R);
        if (!TestTrue(TEXT("R resets to a dry bed"),River->InspectIntegers(TEXT("TileCount"))==TArray<int32>({0}))) return true;
        Tap(EKeys::K);
        const auto Dry=River->InspectFloats(TEXT("Water"));
        const FVector2D XY(-350,-90);FVector2D Pixel;
        if (!TestTrue(TEXT("Default camera sees the creek"),PC->ProjectWorldLocationToScreen(
            River->GetActorTransform().TransformPosition(FVector(XY,River->SampleBedLocal(XY))),Pixel))) return true;
        const auto Geom=View->GetViewportWidget().Pin()->GetCachedGeometry();
        const FVector2D Absolute=Geom.LocalToAbsolute(Pixel/FVector2D(View->GetSizeXY())*Geom.GetLocalSize());
        FPointerEvent Move(FSlateApplication::CursorPointerIndex,Absolute,Absolute,TSet<FKey>(),EKeys::Invalid,0,FModifierKeysState());
        View->OnMouseMove(Geom,Move);Tap(EKeys::LeftMouseButton);
        if (!TestTrue(TEXT("Real click maps to expected relief pixel"),River->Parameters.FindRef(TEXT("TapSerial"))==1 &&
            FMath::IsNearlyEqual(River->Parameters.FindRef(TEXT("TapU")),(XY.X+1910.)/3820.,.016))) return true;
        if (!River->StepSimulation(1.f/60)) {AddError(River->LastError); return true;}
        Tap(EKeys::Tab);
        TestTrue(TEXT("Compact tile snapshot became visible for the click"),PC->bInspect && !PC->TileSample.IsEmpty() && PC->TileSample.Num()<384);
        TestTrue(TEXT("Pointer actually changed GPU water"),River->InspectFloats(TEXT("Water"))!=Dry);
        Tap(EKeys::J);
        TestTrue(TEXT("J restores original GPU field and retains pause"),River->InspectFloats(TEXT("Water"))==Dry && !River->bRunSimulation);
        const auto Captures=River->BedCaptureCount;
        Tap(EKeys::G);TestTrue(TEXT("G lifts the gate without a global recapture"),River->bGateOpen && River->BedCaptureCount==Captures);
        Tap(EKeys::G);TestFalse(TEXT("G closes gate"),River->bGateOpen);
        Tap(EKeys::T);TestEqual(TEXT("T switches headwater input"),River->Parameters.FindRef(TEXT("SourceA")),1.);
        Tap(EKeys::T);
        FActorSpawnParameters Spawn;Spawn.ObjectFlags=RF_Transient;
        auto* Source=World->SpawnActor<ADreamRiverEmitter>(ADreamRiverEmitter::StaticClass(),FVector(-700,-420,500),FRotator::ZeroRotator,Spawn);
        if (!TestNotNull(TEXT("Place another emitter actor in scene"),Source)) return true;
        Source->Reach=River;Source->RadiusCm=70;Source->RateCmPerSecond=180;
        River->UpdateInputs();River->StepSimulation(1.f/60);
        TestEqual(TEXT("Additional actor is bound"),River->Parameters.FindRef(TEXT("EmitterCount")),1.);
        auto ReadDepth=[&](int X,int Y){const auto Values=River->InspectFloats(TEXT("Water"));return Values[4*(X+192*Y)];};
        TestTrue(TEXT("Movable actor adds water at its position"),ReadDepth(60,43)>.5f);
        const float BankHeight=River->SampleBedLocal(FVector2D(990,410));
        TestTrue(TEXT("Emitter can move"),Source->SetActorLocation(FVector(990,410,BankHeight+120)));
        Source->bControlLevel=true;River->UpdateInputs();River->StepSimulation(1.f/60);
        float H=ReadDepth(145,84);
        TestTrue(TEXT("Actor height drives target stage at its new position"),H>.1f);
        Source->SetActorLocation(FVector(990,410,BankHeight-30));
        River->UpdateInputs();River->StepSimulation(1.f/60);
        auto M=River->InspectFloats(TEXT("Memory"));
        const float Removed=M[4*(145+192*84)+2];
        AddInfo(FString::Printf(TEXT("Moved height source: bed %.3f cm, local depth %.3f cm, extracted depth %.4f cm"),BankHeight,H,Removed));
        TestTrue(TEXT("Lowering the same level emitter removes water"),Removed>.0001f);
        Source->Destroy();River->UpdateInputs();
        TestEqual(TEXT("Retiring an emitter removes its shader input"),River->Parameters.FindRef(TEXT("EmitterCount")),0.);
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
