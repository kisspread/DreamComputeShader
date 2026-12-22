#if WITH_DEV_AUTOMATION_TESTS

#include "DreamPipelineActor.h"
#include "DreamPipelineLanguage.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayInEditorDataTypes.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamButtonActionTest, "DreamComputeShader.Editor.ButtonActionsPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamButtonActionTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    const FString Source = TEXT(R"DCS(pipeline InputProbe {
        action Change = pressed(C, Gamepad_FaceButton_Left);
        action Lift = released(C);
        action Boost = held(LeftShift, Gamepad_RightShoulder);
        state Results : buffer<uint>(capacity=5);
        hlslfun Sample {
            threads=(1,1,1); param P:uint; param R:uint; param H:uint; readwrite Out:buffer<uint>;
            hlsl="""Out[0]=P; Out[1]=R; Out[2]=H; Out[3]+=P; Out[4]+=H;""";
        }
        on tick { pass Poll {run=Sample; over=one; P=Change; R=Lift; H=Boost; Out=Results;} }
    })DCS");
    FString Error;
    FDreamPipelinePlan Plan;
    TestFalse(TEXT("Invalid hardware key produces a diagnostic"), DreamPipelineLanguage::CompileText(TEXT("keys.dcomp"),
        Source.Replace(TEXT("pressed(C,"), TEXT("pressed(ImaginaryKey,")), Plan, Error));
    TestTrue(TEXT("Diagnostic identifies the invalid key"), Error.Contains(TEXT("ImaginaryKey")));
    TestFalse(TEXT("Duplicate key rejected"), DreamPipelineLanguage::CompileText(TEXT("keys.dcomp"),
        Source.Replace(TEXT("pressed(C,"), TEXT("pressed(C,C,")), Plan, Error));

    const FString File = FPaths::ConvertRelativePathToFull(
        FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("ButtonProbe"), TEXT(".dcomp")));
    if (!FFileHelper::SaveStringToFile(Source, *File)) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride = TEXT("/Engine/Maps/Entry");
    GEditor->RequestPlaySession(Request);
    // Submit two taps between simulation steps, then change devices and hot-rebind a key.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(
        [this, File, Source, Deadline = FPlatformTime::Seconds() + 35, Stage = 0, NextFrame = uint64(0),
         Probe = TWeakObjectPtr<ADreamPipelineActor>()]() mutable
    {
        if (FPlatformTime::Seconds() > Deadline) { AddError(TEXT("Timed out waiting for PIE input")); return true; }
        UWorld* World = GEditor->PlayWorld;
        APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
        if (!PC || !PC->PlayerInput || GFrameCounter < NextFrame) return false;
        auto Send = [PC](FKey Key, EInputEvent Event)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Event == IE_Released ? 0.f : 1.f));
        };
        auto Tap = [&](FKey Key) { Send(Key, IE_Pressed); Send(Key, IE_Released); };
        auto Check = [&](const TCHAR* Label, int32 Press, int32 Release, int32 Hold)
        {
            if (!TestTrue(TEXT("GPU probe advanced"), Probe->StepSimulation(0.016f))) return;
            const auto Values = Probe->InspectIntegers(TEXT("Results"));
            TestTrue(Label, Values.Num()==5 && Values[0]==Press && Values[1]==Release && Values[2]==Hold);
        };
        if (Stage == 0)
        {
            Probe = World->SpawnActor<ADreamPipelineActor>();
            if (!Probe.IsValid()) { AddError(TEXT("Could not create probe")); return true; }
            Probe->PipelineFile = File;
            Probe->bRunSimulation = false;
            if (!TestTrue(TEXT("Load input probe"), Probe->ResetPipeline())) return true;
            Tap(EKeys::C); Tap(EKeys::C); Send(EKeys::LeftShift, IE_Pressed);
        }
        else if (Stage == 1)
        {
            Check(TEXT("Both short taps and the held modifier reach the GPU"), 2, 2, 1);
            Check(TEXT("Manual substep does not replay edges"), 0, 0, 1);
            Send(EKeys::LeftShift, IE_Released);
            Tap(EKeys::Gamepad_FaceButton_Left); Send(EKeys::Gamepad_RightShoulder, IE_Pressed);
        }
        else if (Stage == 2)
        {
            Check(TEXT("Gamepad buttons feed the same gameplay actions"), 1, 0, 1);
            Send(EKeys::Gamepad_RightShoulder, IE_Released);
            const FString Rebound = Source.Replace(TEXT("pressed(C,"), TEXT("pressed(E,"));
            if (!TestTrue(TEXT("Hot-rebind C to E"), FFileHelper::SaveStringToFile(Rebound, *File) && Probe->ReloadPipeline())) return true;
            Tap(EKeys::C); Tap(EKeys::E); Tap(EKeys::E);
        }
        else if (Stage==3)
        {
            Check(TEXT("New binding fires twice, old press binding is detached"), 2, 1, 0);
            Tap(EKeys::E); Tap(EKeys::E); Send(EKeys::LeftShift, IE_Pressed);
        }
        else
        {
            Probe->FixedStepHz=60;
            const auto Before=Probe->InspectIntegers(TEXT("Results"));
            if (!TestTrue(TEXT("One frame batches four fixed steps"),Probe->AdvanceSimulation(1.f/15))) return true;
            const auto After=Probe->InspectIntegers(TEXT("Results"));
            Send(EKeys::LeftShift,IE_Released);
            TestTrue(TEXT("Two edges consumed once; the held button applies on all four steps"),Before.Num()==5 && After.Num()==5 &&
                After[0]==0 && After[3]-Before[3]==2 && After[4]-Before[4]==4);
            Probe->Destroy();
            return true;
        }
        ++Stage;
        NextFrame = GFrameCounter + 3;
        return false;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([File]() { IFileManager::Get().Delete(*File); return true; }));
    return true;
}

#endif
