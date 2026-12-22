#if WITH_DEV_AUTOMATION_TESTS

#include "DreamCursorGameMode.h"
#include "DreamGround.h"
#include "DreamPipelineActor.h"
#include "DreamGroundEdMode.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/PackageName.h"
#include "PlayInEditorDataTypes.h"
#include "Tests/AutomationEditorCommon.h"
#include "Framework/Application/SlateApplication.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"
#include "UnrealClient.h"

namespace
{
    /** Poll the live editor after normal mouse input. The renderer and readback ticker keep running. */
    class FVerifyDreamViewportStroke final : public IAutomationLatentCommand
    {
    public:
        FVerifyDreamViewportStroke(FAutomationTestBase* InTest, ADreamGround* InGround,
            TArray<TWeakObjectPtr<AActor>> InSelection)
            : Test(InTest), Ground(InGround), PreviousSelection(MoveTemp(InSelection)), Started(FPlatformTime::Seconds()) {}

        virtual bool Update() override
        {
            ADreamGround* Actor = Ground.Get();
            if (!Actor)
            {
                Test->AddError(TEXT("Temporary ground was removed before the viewport stroke finished."));
                return true;
            }
            if (Actor->IsBusy() && FPlatformTime::Seconds() - Started < 30.0) return false;
            Test->TestFalse(TEXT("Viewport release committed the stroke"), Actor->IsBusy());
            Test->TestTrue(TEXT("Interpolated drag crossed ground center"), Actor->GetRoadAt(16, 16) > 0.1f);
            Test->TestTrue(TEXT("The write stayed local to the stroke"), Actor->GetRoadAt(0, 0) < 0.001f);
            int32 MinY = 33, MaxY = -1;
            for (int32 Y = 0; Y < 33; ++Y)
            {
                if (Actor->GetRoadAt(16, Y) > 0.1f)
                {
                    MinY = FMath::Min(MinY, Y);
                    MaxY = FMath::Max(MaxY, Y);
                }
            }
            Test->TestTrue(TEXT("The rendered viewport drag painted both ends"), MinY < 14 && MaxY > 18);
            GEditor->SelectActor(Actor, false, false);
            Actor->Destroy();
            for (const TWeakObjectPtr<AActor>& PreviouslySelected : PreviousSelection)
            {
                if (PreviouslySelected.IsValid()) GEditor->SelectActor(PreviouslySelected.Get(), true, false);
            }
            GEditor->NoteSelectionChange();
            return true;
        }

    private:
        FAutomationTestBase* Test;
        TWeakObjectPtr<ADreamGround> Ground;
        TArray<TWeakObjectPtr<AActor>> PreviousSelection;
        double Started;
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamViewportStrokeTest, "DreamComputeShader.Editor.ViewportStroke",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamViewportStrokeTest::RunTest(const FString& Parameters)
{
    FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
    if (!Client && GEditor)
    {
        for (FLevelEditorViewportClient* Candidate : GEditor->GetLevelViewportClients())
        {
            if (Candidate && Candidate->IsPerspective() && Candidate->Viewport)
            {
                Client = Candidate;
                break;
            }
        }
    }
    if (!Client || !Client->Viewport || !Client->IsPerspective() || !Client->GetWorld() || GEditor->PlayWorld)
    {
        AddError(TEXT("Run ViewportStroke in an initialized editor with a perspective Level Editor viewport, outside PIE."));
        return false;
    }
    FViewport* Viewport = Client->Viewport;
    const FIntPoint Size = Viewport->GetSizeXY();
    if (Size.X < 100 || Size.Y < 100)
    {
        AddError(TEXT("Level viewport has not been allocated."));
        return false;
    }

    auto& Modes = GLevelEditorModeTools();
    if (!Modes.IsDefaultModeActive())
    {
        AddError(TEXT("Use Selection mode before running the viewport test."));
        return false;
    }
    const FTransform Transform(FVector(0, 0, 500000));
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    Spawn.bDeferConstruction = true;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ADreamGround* Ground = Client->GetWorld()->SpawnActor<ADreamGround>(ADreamGround::StaticClass(), Transform, Spawn);
    if (!TestNotNull(TEXT("Viewport test ground"), Ground)) return false;
    Ground->GridSize = 33;
    Ground->CellSize = 25.f;
    Ground->BrushRadius = 50.f;
    Ground->BrushStrength = 1.f;
    Ground->BrushMode = EDreamBrushMode::PaintRoad;
    Ground->FinishSpawning(Transform);

    TArray<TWeakObjectPtr<AActor>> PreviousSelection;
    for (FSelectionIterator It(*GEditor->GetSelectedActors()); It; ++It)
    {
        if (AActor* Actor = Cast<AActor>(*It)) PreviousSelection.Add(Actor);
    }
    GEditor->SelectNone(false, true, false);
    GEditor->SelectActor(Ground, true, true);
    const FVector OldLocation = Client->GetViewLocation();
    const FRotator OldRotation = Client->GetViewRotation();
    const FIntPoint OldMouse(Viewport->GetMouseX(), Viewport->GetMouseY());
    Client->SetViewLocation(Transform.GetLocation() + FVector(0, 0, 800));
    Client->SetViewRotation(FRotator(-90, 0, 0));
    Modes.ActivateMode(FDreamGroundEdMode::ModeId);
    TestTrue(TEXT("Brush mode registered and activated"), Modes.IsModeActive(FDreamGroundEdMode::ModeId));

    const FIntPoint Start(Size.X / 2 - Size.X / 12, Size.Y / 2);
    const FIntPoint End(Size.X / 2 + Size.X / 12, Size.Y / 2);
    Viewport->SetMouse(Start.X, Start.Y);
    Modes.MouseMove(Client, Viewport, Start.X, Start.Y);
    TestTrue(TEXT("Brush mode handled press"), Modes.InputKey(Client, Viewport, EKeys::LeftMouseButton, IE_Pressed));
    Viewport->SetMouse(End.X, End.Y);
    Modes.CapturedMouseMove(Client, Viewport, End.X, End.Y);
    TestTrue(TEXT("Brush mode handled release"), Modes.InputKey(Client, Viewport, EKeys::LeftMouseButton, IE_Released));
    Modes.ActivateDefaultMode();
    Client->SetViewLocation(OldLocation);
    Client->SetViewRotation(OldRotation);
    Viewport->SetMouse(OldMouse.X, OldMouse.Y);
    Viewport->Invalidate();
    FAutomationTestFramework::Get().EnqueueLatentCommand(
        MakeShared<FVerifyDreamViewportStroke>(this, Ground, MoveTemp(PreviousSelection)));
    return true;
}

namespace
{
bool CheckFishCursor(FAutomationTestBase& Test, UWorld* World, FViewport& Viewport, const TSharedPtr<SViewport>& Widget,
    TFunctionRef<void(ADreamPipelineActor&, FVector)> AimNearFish)
{
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    const FVector Origin(0, 0, 50000);
    ADreamPipelineActor* Fish = World->SpawnActor<ADreamPipelineActor>(
        ADreamPipelineActor::StaticClass(), Origin, FRotator::ZeroRotator, Spawn);
    if (!Test.TestNotNull(TEXT("Fish pipeline actor"), Fish)) return false;
    auto& Slate = FSlateApplication::Get();
    const FVector2D OldCursor = Slate.GetCursorPos();
    const auto OldFocus = Slate.GetUserFocusedWidget(0);
    const bool bWasActive = Slate.IsActive();
    FVector2D LastPosition = OldCursor;
    auto RouteCursor = [&](FVector2D Position)
    {
        FPointerEvent Move(FSlateApplication::CursorPointerIndex, Position, LastPosition, Slate.GetPressedMouseButtons(),
            EKeys::Invalid, 0.f, Slate.GetModifierKeys());
        Slate.ProcessMouseMoveEvent(Move, true);
        LastPosition = Position;
    };
    ON_SCOPE_EXIT
    {
        Fish->Destroy();
        RouteCursor(OldCursor);
        if (OldFocus.IsValid())
        {
            Slate.SetUserFocus(0, OldFocus);
        }
        else
        {
            Slate.ClearUserFocus(0);
        }
        if (!bWasActive) Slate.ProcessApplicationActivationEvent(false);
    };

    Fish->PipelineFile = TEXT("plugin:FishSchool.dcomp");
    Fish->bRunSimulation = false;
    Fish->Parameters.Add(TEXT("Count"), 3);
    Fish->Parameters.Add(TEXT("CursorRadius"), 220);
    Fish->Parameters.Add(TEXT("MaxAcceleration"), 2000);
    Fish->Parameters.Add(TEXT("MaxSpeed"), 700);
    if (!Test.TestTrue(TEXT("Compile the shipped fish school"), Fish->ResetPipeline())) return false;
    const TArray<float> Seed = Fish->InspectFloats(TEXT("Fish"));
    if (!Test.TestTrue(TEXT("FishState position and velocity available"), Seed.Num() >= 24)) return false;
    const FVector Target(Seed[0], Seed[1], Seed[2]);
    AimNearFish(*Fish, Target);
    if (!bWasActive) Slate.ProcessApplicationActivationEvent(true);
    Slate.SetUserFocus(0, Widget);
    const FIntPoint Size = Viewport.GetSizeXY();
    auto MoveCursor = [&](FIntPoint Pixel)
    {
        const FGeometry& G = Widget->GetCachedGeometry();
        const FVector2D Fraction(double(Pixel.X) / Size.X, double(Pixel.Y) / Size.Y);
        RouteCursor(G.LocalToAbsolute(Fraction * G.GetLocalSize()));
    };
    auto Sample = [&](FIntPoint Pixel, double Strength)
    {
        Fish->Parameters.Add(TEXT("CursorStrength"), Strength);
        if (!Fish->ResetPipeline()) return TArray<float>();
        MoveCursor(Pixel);
        if (!Fish->StepSimulation(0.05f)) return TArray<float>();
        return Fish->InspectFloats(TEXT("Fish"));
    };
    const FIntPoint Center = Size / 2;
    const TArray<float> Baseline = Sample(Center, 0);
    const TArray<float> Near = Sample(Center, 540);
    const TArray<float> Outside = Sample(FIntPoint(-10, Center.Y), 540);
    const TArray<float> Far = Sample(FIntPoint(Size.X - 10, Center.Y), 540);
    if (!Test.TestTrue(TEXT("All simulations returned live GPU fish records"),
        Baseline.Num() >= 24 && Near.Num() >= 24 && Far.Num() >= 24 && Outside.Num() >= 24)) return false;
    auto Velocity = [](const TArray<float>& Values, int32 Agent)
    {
        const int32 I = Agent * 8 + 4;
        return FVector(Values[I], Values[I + 1], Values[I + 2]);
    };
    const FVector Initial = Velocity(Baseline, 0);
    const FVector Push = Velocity(Near, 0) - Initial;
    Test.AddInfo(FString::Printf(TEXT("One-step cursor velocity change in cm/s: %s"), *Push.ToString()));
    Test.TestTrue(TEXT("The nearby fish moves away from the cursor ray"), Push.Y < -5.0);
    Test.TestTrue(TEXT("Second shoal stays on its ordinary trajectory"),
        Velocity(Near, 1).Equals(Velocity(Baseline, 1), 0.002));
    Test.TestTrue(TEXT("Third shoal stays on its ordinary trajectory"),
        Velocity(Near, 2).Equals(Velocity(Baseline, 2), 0.002));
    Test.TestTrue(TEXT("Distant pointer leaves the target fish alone"), Velocity(Far, 0).Equals(Initial, 0.002));
    Test.TestTrue(TEXT("Leaving the viewport restores the baseline steering"), Velocity(Outside, 0).Equals(Initial, 0.002));
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamFishCursorTest, "DreamComputeShader.Editor.FishCursor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamFishCursorTest::RunTest(const FString& Parameters)
{
    FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
    if (!Client && GEditor)
    {
        for (FLevelEditorViewportClient* Candidate : GEditor->GetLevelViewportClients())
        {
            if (Candidate && Candidate->IsPerspective() && Candidate->Viewport) { Client = Candidate; break; }
        }
    }
    if (!Client || !Client->IsPerspective() || !Client->GetEditorViewportWidget() || GEditor->PlayWorld)
    {
        AddError(TEXT("FishCursor requires an active perspective level editor viewport outside PIE."));
        return false;
    }
    const auto Viewport = Client->GetEditorViewportWidget()->GetSceneViewport();
    const auto Widget = Viewport ? Viewport->GetViewportWidget().Pin() : nullptr;
    if (!Widget || Viewport.Get() != Client->Viewport || Viewport->GetSizeXY().GetMin() < 100)
    {
        AddError(TEXT("Expected a live scene viewport with drawable pixels."));
        return false;
    }
    const FVector OldEye = Client->GetViewLocation();
    const FRotator OldRotation = Client->GetViewRotation();
    ON_SCOPE_EXIT
    {
        Client->SetViewLocation(OldEye);
        Client->SetViewRotation(OldRotation);
        Viewport->Invalidate();
    };
    return CheckFishCursor(*this, Client->GetWorld(), *Viewport, Widget, [&](ADreamPipelineActor& Fish, FVector Target)
    {
        Client->SetViewLocation(Fish.GetActorLocation() + Target + FVector(0, 50, 1500));
        Client->SetViewRotation(FRotator(-90, 0, 0));
    });
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamFishPlayCursorTest, "DreamComputeShader.Editor.FishCursorPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamFishPlayCursorTest::RunTest(const FString& Parameters)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress())
    {
        AddError(TEXT("Run FishCursorPIE outside an existing play session."));
        return false;
    }
    const TCHAR* FishMap = TEXT("/DreamComputeShader/Examples/PipelineLab/L_FishSchool");
    FRequestPlaySessionParams Request;
    if (FPackageName::DoesPackageExist(FishMap)) Request.GlobalMapOverride = FishMap;
    else Request.GameModeOverride = ADreamCursorGameMode::StaticClass();
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Start = FPlatformTime::Seconds()]()
    {
        UWorld* World = GEditor->PlayWorld;
        UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr;
        APlayerController* Player = World ? World->GetFirstPlayerController() : nullptr;
        const TSharedPtr<SViewport> Widget = Client ? Client->GetGameViewportWidget() : nullptr;
        if (!Player || !Widget || !Client->Viewport || Client->Viewport->GetSizeXY().GetMin() < 100)
        {
            if (FPlatformTime::Seconds() - Start < 30) return false;
            AddError(TEXT("PIE did not create a player and drawable game viewport."));
            return true;
        }
        TestTrue(TEXT("Fish game mode selected its cursor controller"), Player->IsA<ADreamCursorPlayerController>());
        TestTrue(TEXT("Local player cursor is visible by default"), Player->ShouldShowMouseCursor());
        TestEqual(TEXT("Cursor stays free between clicks"), Client->GetMouseCaptureMode(), EMouseCaptureMode::CaptureDuringMouseDown);
        CheckFishCursor(*this, World, *Client->Viewport, Widget, [Player](ADreamPipelineActor& Fish, FVector Target)
        {
            FVector Eye;
            FRotator View;
            Player->GetPlayerViewPoint(Eye, View);
            // Face the school from above, with the center ray passing 50 cm to the right of fish zero.
            const FQuat FishRotation = View.Quaternion() * FRotator(90, 0, 0).Quaternion();
            Fish.SetActorLocationAndRotation(Eye + View.RotateVector(FVector(1500, -50, 0)) -
                FishRotation.RotateVector(Target), FishRotation);
        });
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
