#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamArchGameMode.h"
#include "DreamPipelineActor.h"
#include "Editor.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "PlayInEditorDataTypes.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArchWorkshopInput,"DreamComputeShader.ArchWorkshop.PlayerInput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FArchWorkshopInput::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_ArchWorkshop");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Stage=0, Deadline=FPlatformTime::Seconds()+40]() mutable
    {
        if (FPlatformTime::Seconds()>Deadline) {AddError(TEXT("Timed out waiting for the arch and its geometry survey")); return true;}
        UWorld* World=GEditor->PlayWorld;
        auto* PC=World?Cast<ADreamArchController>(World->GetFirstPlayerController()):nullptr;
        auto* Wall=PC?PC->Wall():nullptr;
        if (!Wall || Wall->LastWork.IsEmpty()) return false;
        auto Tap=[PC](const FKey& Key)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1));
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0));
        };
        if (Stage==0)
        {
            if (!TestTrue(TEXT("Shipped map starts with an open GPU arch"),Wall->InspectIntegers(TEXT("IndexCount"))==TArray<int32>{684})) return true;
            Tap(EKeys::O);
            TestTrue(TEXT("O seals the wall"),Wall->InspectIntegers(TEXT("IndexCount"))==TArray<int32>{36});
            Tap(EKeys::Three); Tap(EKeys::V); ++Stage; return false;
        }
        if (!Wall->ReceivedPackets || !PC->GetViewTarget() || !PC->GetViewTarget()->ActorHasTag(TEXT("ArchBack"))) return false;
        if (!TestTrue(TEXT("V delivered the reduced measurement"),Wall->LastPacket.Bytes.Num()==16 && Wall->LastPacket.Channel==TEXT("SurveyResult"))) return true;
        FVector4f Measurement;
        FMemory::Memcpy(&Measurement,Wall->LastPacket.Bytes.GetData(),sizeof(Measurement));
        TestTrue(TEXT("Survey measured the closed indexed box in cubic metres"),FMath::IsNearlyEqual(Measurement.Y,59.892f,.01f) && Measurement.Z==12);
        Tap(EKeys::O); Tap(EKeys::Right); Tap(EKeys::Equals); Tap(EKeys::B);
        TestTrue(TEXT("Reopen, offset, widen and bend controls reach the graph"),Wall->Parameters.FindRef(TEXT("ArchCenter"))==45 &&
            Wall->Parameters.FindRef(TEXT("Radius"))==150 && Wall->Parameters.FindRef(TEXT("Bow"))==32 &&
            Wall->InspectIntegers(TEXT("IndexCount"))==TArray<int32>{684});
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
