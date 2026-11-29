#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamTownTraffic.h"
#include "DreamMarketGameMode.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "PlayInEditorDataTypes.h"
#include "Slate/SceneViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRiverMarketPlayerInput,"DreamComputeShader.RiverMarket.PlayerInput",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)

bool FRiverMarketPlayerInput::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_RiverMarket");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this,Stage=0,Target=int64(0),Builds=0,OriginalLength=0.,
        Deadline=FPlatformTime::Seconds()+45]() mutable
    {
        if (FPlatformTime::Seconds()>Deadline)
        {AddError(FString::Printf(TEXT("Timed out at market input stage %d"),Stage)); return true;}
        UWorld* World=GEditor->PlayWorld;
        auto* PC=World?Cast<ADreamMarketController>(World->GetFirstPlayerController()):nullptr;
        auto* Sim=PC?PC->Traffic():nullptr;
        auto* Client=World?World->GetGameViewport():nullptr;
        auto* View=Client?Client->GetGameViewport():nullptr;
        if (!Sim || !View || View->GetSizeXY().GetMin()<100 || !View->GetViewportWidget().IsValid()) return false;
        auto Tap=[&](FKey Key)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1));
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Released,0));
        };
        if (Stage==0)
        {
            if (Sim->MarketDistanceCm<=0) return false;
            Sim->Parameters.Add(TEXT("Speed"),0);
            if (!TestTrue(TEXT("Spawn controlled population"),Sim->RestartTraffic(40))) return true;
            ++Stage;
        }
        else if (Stage==1)
        {
            if (Sim->PopulationCount!=40) return false;
            OriginalLength=Sim->MarketDistanceCm; Builds=Sim->RouteBuilds;
            // Pick an isolated, visible torso. Route viewport mouse movement without moving the user's desktop pointer.
            const auto People=Sim->InspectFloats(TEXT("People"));
            const FIntPoint Size=View->GetSizeXY();
            TArray<FVector2D> Pixels; TArray<uint32> Ids;
            for (int I=0;I+15<People.Num();I+=16)
            {
                uint32 Id; FMemory::Memcpy(&Id,&People[I+8],4);
                if (!Id) continue;
                FVector2D Screen;
                const FVector Pos=Sim->GetActorTransform().TransformPosition(FVector(People[I],People[I+1],People[I+2]+78));
                if (PC->ProjectWorldLocationToScreen(Pos,Screen) && Screen.X>25 && Screen.Y>110 && Screen.X<Size.X-25 && Screen.Y<Size.Y-25)
                {Pixels.Add(Screen); Ids.Add(Id);}
            }
            if (!TestTrue(TEXT("At least one resident is visible in the shipped camera"),!Pixels.IsEmpty())) return true;
            double Farthest=-1; int Hit=0;
            for (int I=0;I<Pixels.Num();++I)
            {
                double Nearest=1.e15;
                for (int J=0;J<Pixels.Num();++J) if (I!=J) Nearest=FMath::Min(Nearest,FVector2D::DistSquared(Pixels[I],Pixels[J]));
                if (Nearest>Farthest) {Farthest=Nearest;Hit=I;}
            }
            Target=Ids[Hit];
            const auto G=View->GetViewportWidget().Pin()->GetCachedGeometry();
            const FVector2D WindowPos=G.LocalToAbsolute((Pixels[Hit]/FVector2D(Size))*G.GetLocalSize());
            FPointerEvent Move(FSlateApplication::CursorPointerIndex,WindowPos,WindowPos,TSet<FKey>(),EKeys::Invalid,0,FModifierKeysState());
            View->OnMouseMove(G,Move);
            Tap(EKeys::LeftMouseButton); ++Stage;
        }
        else if (Stage==2)
        {
            if (Sim->PickPending()) return false;
            if (!TestEqual(TEXT("Click ray selects the projected resident's stable identity"),Sim->TrackedId,Target)) return true;
            Tap(EKeys::B);
            TestTrue(TEXT("B removes the main bridge and routes to the longer crossing"),!Sim->CrossingOpen(10) && Sim->MarketDistanceCm>OriginalLength+1000);
            Tap(EKeys::N); ++Stage;
        }
        else if (Stage==3)
        {
            if (Sim->PopulationCount!=41) return false;
            TestEqual(TEXT("Selection survives recruitment and bridge work"),Sim->TrackedId,Target);
            TestEqual(TEXT("Steady ticks and population changes do not rebuild routing"),Sim->RouteBuilds,Builds+1);
            Tap(EKeys::X); ++Stage;
        }
        else if (Stage==4)
        {
            if (Sim->PopulationCount!=40) return false;
            TestEqual(TEXT("Retirement invalidates selected handle"),Sim->TrackedId,int64(0));
            Tap(EKeys::B);
            TestTrue(TEXT("Repair restores short crossing"),FMath::IsNearlyEqual(OriginalLength,Sim->MarketDistanceCm,.1));
            Tap(EKeys::F); ++Stage;
        }
        else
        {
            if (Sim->PickPending() || !Sim->TrackedId) return false;
            TestNotEqual(TEXT("Cycle selects a live person"),Sim->TrackedId,Target);
            return true;
        }
        return false;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
