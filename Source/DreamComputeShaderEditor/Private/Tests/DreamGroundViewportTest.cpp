#if WITH_DEV_AUTOMATION_TESTS

#include "DreamCursorGameMode.h"
#include "DreamGround.h"
#include "DreamPipelineActor.h"
#include "DreamGroundEdMode.h"
#include "Editor.h"
#include "Editor/Transactor.h"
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
#if WITH_DREAM_WORKSHOP
#include "DreamWorkshopLegacyAdapter.h"
#include "Widgets/Input/SSearchBox.h"
#endif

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamGroundRollbackTest, "DreamWorkshop.Providers.GroundRollback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamGroundRollbackTest::RunTest(const FString&)
{
    UWorld* World = GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("Editor world"), World)) return false;
    const FTransform Transform(FVector(0, 0, 500000));
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient | RF_Transactional;
    Spawn.bDeferConstruction = true;
    auto* Ground = World->SpawnActor<ADreamGround>(ADreamGround::StaticClass(), Transform, Spawn);
    if (!TestNotNull(TEXT("Temporary ground"), Ground)) return false;
    ON_SCOPE_EXIT { Ground->CancelStroke(); Ground->Destroy(); };
    Ground->GridSize = 33;
    Ground->CellSize = 25.f;
    Ground->BrushRadius = 50.f;
    Ground->BrushMode = EDreamBrushMode::Raise;
    Ground->BrushStrength = 11.f;
    Ground->FinishSpawning(Transform);
    const FVector Center = Ground->GetActorLocation();
    if (!TestNotNull(TEXT("Editor undo buffer"), GEditor->Trans.Get())) return false;
    const auto NumApplied = [] { return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount(); };
    const int32 Before = NumApplied();

    if (!TestTrue(TEXT("Begin first stroke"), Ground->BeginPreviewStroke())) return false;
    Ground->ApplyDab(Center);
    Ground->EndStroke();
    TestTrue(TEXT("First stroke queued for readback"), Ground->IsBusy());
    Ground->BrushStrength = 23.f;
    if (!TestTrue(TEXT("Begin next stroke immediately"), Ground->BeginPreviewStroke())) return false;
    Ground->ApplyDab(Center);
    Ground->Tick(0.f); // Dispatch one dab, then leave another one queued on the CPU.
    Ground->ApplyDab(Center);
    Ground->CancelStroke();
    TestFalse(TEXT("Previous readback completed and open stroke discarded"), Ground->IsBusy());
    if (!TestEqual(TEXT("Only released stroke entered the transaction buffer"), NumApplied(), Before + 1)) return false;
    TestEqual(TEXT("Cancel preserved first stroke"), Ground->GetHeightAt(16, 16), 11.f);

    // A fresh, overlapping readback verifies GPU contents as well as the CPU array.
    Ground->BrushMode = EDreamBrushMode::PaintRoad;
    Ground->BrushStrength = 1.f;
    if (!TestTrue(TEXT("Begin verification stroke"), Ground->BeginPreviewStroke())) return false;
    Ground->ApplyDab(Center);
    Ground->EndStroke();
    Ground->BrushMode = EDreamBrushMode::Flatten; // Begin waits for all earlier readbacks.
    if (!TestTrue(TEXT("Fence readback"), Ground->BeginPreviewStroke())) return false;
    Ground->CancelStroke();
    TestEqual(TEXT("GPU contains no cancelled height changes"), Ground->GetHeightAt(16, 16), 11.f);
    TestEqual(TEXT("New stroke successfully committed"), Ground->GetRoadAt(16, 16), 1.f);
    if (!TestEqual(TEXT("Only two released strokes are undoable"), NumApplied(), Before + 2)) return false;
    if (!TestTrue(TEXT("Undo new stroke"), GEditor->UndoTransaction())) return false;
    TestEqual(TEXT("Undo restores previous road mask"), Ground->GetRoadAt(16, 16), 0.f);
    TestEqual(TEXT("Undo keeps first stroke"), Ground->GetHeightAt(16, 16), 11.f);
    if (!TestTrue(TEXT("Undo reaches first stroke without a phantom entry for Esc"), GEditor->UndoTransaction())) return false;
    TestEqual(TEXT("Original height restored"), Ground->GetHeightAt(16, 16), 0.f);
    TestTrue(TEXT("Redo first stroke"), GEditor->RedoTransaction());
    TestEqual(TEXT("Redo preserved first stroke"), Ground->GetHeightAt(16, 16), 11.f);
#if WITH_DREAM_WORKSHOP
    const FName Tool(TEXT("DCS.Ground"));
    DreamWorkshop::FBrushTestView View;
    if (!TestTrue(TEXT("Perspective viewport"), View.AimAt(Ground, Center, 800.))) return false;
    auto Session = View.Find(Tool);
    if (!TestTrue(TEXT("Ground provider registered"), Session.IsValid())) return false;
    Session->Activate(Tool, *World, nullptr);
    ON_SCOPE_EXIT { Session->Deactivate(); };
    TestTrue(TEXT("Ground panel exposes brush radius"), View.ShowsField(Session->MakeParameters(), TEXT("BrushRadius")));
    View.Move(*Session, .48);
    TestTrue(TEXT("Begin radius adjustment"), Session->BeginTransform(EKeys::S));
    TestTrue(TEXT("Set brush scale"), Session->UpdateTransform(EKeys::Invalid, 1.5));
    TestEqual(TEXT("Preview leaves original radius"), Ground->BrushRadius, 50.f);
    Session->EndTransform(false);
    TestEqual(TEXT("Esc kept original radius"), Ground->BrushRadius, 50.f);
    TestTrue(TEXT("Begin radius adjustment again"), Session->BeginTransform(EKeys::S));
    Session->UpdateTransform(EKeys::Invalid, 1.5);
    Session->EndTransform(true);
    if (!TestEqual(TEXT("Confirm sets radius"), Ground->BrushRadius, 75.f)) return false;
    TestTrue(TEXT("Undo radius adjustment"), GEditor->UndoTransaction());
    Session->PostUndo();
    TestEqual(TEXT("Undo returns to original radius"), Ground->BrushRadius, 50.f);
    TestTrue(TEXT("Brush handles press"), View.Key(*Session, EKeys::LeftMouseButton));
    TestTrue(TEXT("Draft opened"), Session->HasDraft());
    View.Move(*Session, .55);
    TestTrue(TEXT("Esc consumed"), View.Key(*Session, EKeys::Escape));
    TestFalse(TEXT("Capture released"), Session->HasDraft());
    TestFalse(TEXT("Cancelled stroke does not wait for readback"), Ground->IsBusy());
    TestEqual(TEXT("Esc keeps active tool"), Session->CurrentId(), Tool);
    TestFalse(TEXT("Standalone ground mode was not activated"), GLevelEditorModeTools().IsModeActive(FDreamGroundEdMode::ModeId));
#endif
    return true;
}

#if WITH_DREAM_WORKSHOP
namespace DreamGroundWorkshopTest
{
const FName ModeId(TEXT("EM_DreamWorkshop"));

TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag)
{
    if (!Root->GetVisibility().IsVisible()) return nullptr;
    if (Root->GetTag() == Tag) return Root;
    if (auto* Children = Root->GetChildren())
        for (int32 I = 0; I < Children->Num(); ++I)
            if (auto Child = Find(Children->GetChildAt(I), Tag)) return Child;
    return nullptr;
}

void SendKey(FKey Key)
{
    const FKeyEvent Input(Key, FModifierKeysState(), 0u, false, 0, 0);
    FSlateApplication::Get().ProcessKeyDownEvent(Input);
    FSlateApplication::Get().ProcessKeyUpEvent(Input);
}

class FExercise final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    const double Deadline = FPlatformTime::Seconds() + 40.;
    TWeakObjectPtr<ADreamGround> Temporary;
    TUniquePtr<DreamWorkshop::FBrushTestView> Camera;
    bool bPicked = false;

    void Pick()
    {
        const FTransform Transform(FVector(25000., 0., 470000.));
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transient | RF_Transactional;
        Spawn.bDeferConstruction = true;
        auto* Ground = GEditor->GetEditorWorldContext().World()->SpawnActor<ADreamGround>(
            ADreamGround::StaticClass(), Transform, Spawn);
        if (!Test.TestNotNull(TEXT("Temporary ground for mode routing"), Ground)) return;
        Temporary = Ground;
        Ground->GridSize = 33;
        Ground->BrushRadius = 70.f;
        Ground->CellSize = 25.f;
        Ground->BrushMode = EDreamBrushMode::PaintRoad;
        Ground->FinishSpawning(Transform);
        Camera = MakeUnique<DreamWorkshop::FBrushTestView>();
        auto& View = *Camera;
        if (!Test.TestTrue(TEXT("Perspective viewport"), View.AimAt(Ground, Ground->GetActorLocation(), 800.))) return;
        const auto Screen = View.Client->GetEditorViewportWidget().ToSharedRef();
        const auto Widget = View.View->GetViewportWidget().Pin();
        FSlateApplication::Get().SetKeyboardFocus(Widget);
        SendKey(EKeys::F3);
        auto Search = Find(Screen, TEXT("DreamWorkshop.Search"));
        if (!Test.TestTrue(TEXT("F3 opens Workshop search"), Search && Search->GetType() == TEXT("SSearchBox"))) return;
        StaticCastSharedPtr<SSearchBox>(Search)->SetText(FText::FromString(TEXT("DCS.Ground")));
        auto Tool = Find(Screen, TEXT("DreamWorkshop.Tool.DCS.Ground"));
        if (!Test.TestTrue(TEXT("Ground card"), Tool && Tool->GetType() == TEXT("SButton"))) return;
        StaticCastSharedPtr<SButton>(Tool)->SimulateClick();
        bPicked = true;
    }
    void Paint()
    {
        auto& Modes = GLevelEditorModeTools();
        auto* Ground = Temporary.Get();
        if (!Test.TestNotNull(TEXT("Temporary terrain preserved"), Ground)) return;
        auto& View = *Camera;
        const auto Screen = View.Client->GetEditorViewportWidget().ToSharedRef();
        Test.TestTrue(TEXT("Workshop inspector is open"), Find(Screen, TEXT("DreamWorkshop.Inspector")).IsValid());
        Test.TestTrue(TEXT("Chosen tool exposes target selector"), Find(Screen, TEXT("DreamWorkshop.CreateTarget")).IsValid());
        Test.TestTrue(TEXT("Target panel exposed from Workshop"), View.ShowsField(Screen, TEXT("BrushRadius")));
        FSlateApplication::Get().SetKeyboardFocus(View.View->GetViewportWidget().Pin());
        const auto Applied = [] { return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount(); };
        const int32 Before = Applied();
        const auto Drag = [&] {
            View.MovePointer(.42);
            Modes.MouseMove(View.Client, View.View.Get(), View.View->GetMouseX(), View.View->GetMouseY());
            Test.TestTrue(TEXT("Mode handles left press"),
                Modes.InputKey(View.Client, View.View.Get(), EKeys::LeftMouseButton, IE_Pressed));
            View.MovePointer(.58);
            Modes.CapturedMouseMove(View.Client, View.View.Get(), View.View->GetMouseX(), View.View->GetMouseY());
            return Test.TestTrue(TEXT("Active through editor mode manager"), Ground->IsBusy() &&
                Modes.IsModeActive(ModeId) && !Modes.IsModeActive(FDreamGroundEdMode::ModeId));
        };
        if (!Drag()) return;
        SendKey(EKeys::Escape);
        if (!Test.TestTrue(TEXT("Esc cancels live draft without exiting Workshop"),
            !Ground->IsBusy() && Modes.IsModeActive(ModeId) && Before == Applied())) return;
        Modes.InputKey(View.Client, View.View.Get(), EKeys::LeftMouseButton, IE_Released);
        if (!Drag()) return;
        Modes.InputKey(View.Client, View.View.Get(), EKeys::LeftMouseButton, IE_Released);
        if (!Test.TestEqual(TEXT("One release, one transaction"), Applied(), Before + 1)) return;
        Test.TestTrue(TEXT("Instant undo fences pending GPU work"), GEditor->UndoTransaction());
        Test.TestTrue(TEXT("Undo recovered unpainted center"), !Ground->IsBusy() && Ground->GetRoadAt(16, 16) == 0.f);
        Test.TestTrue(TEXT("Redo restores interpolated road"), GEditor->RedoTransaction() && Ground->GetRoadAt(16, 16) > .1f);
        Test.TestTrue(TEXT("Undo and redo keep Workshop active"), Modes.IsModeActive(ModeId));
    }

public:
    explicit FExercise(FAutomationTestBase& InTest) : Test(InTest) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds() < Deadline)
        {
            bool bReady = false;
            for (auto* C : GEditor->GetLevelViewportClients())
                if (C && C->Viewport == GEditor->GetActiveViewport() && C->GetEditorViewportWidget())
                    bReady = Find(C->GetEditorViewportWidget().ToSharedRef(), TEXT("DreamWorkshop.Slot.1")).IsValid();
            if (!bReady) return false;
            if (!bPicked)
            {
                Pick();
                // Menu close and inspector visibility are reconciled by the subsequent Slate layout pass.
                if (bPicked) return false;
            }
            else Paint();
        }
        else Test.AddError(TEXT("Timed out waiting for Dream Workshop viewport."));
        GLevelEditorModeTools().ActivateDefaultMode();
        Camera.Reset();
        if (Temporary.IsValid()) { Temporary->CancelStroke(); Temporary->Destroy(); }
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamWorkshopModeRoutingTest, "DreamWorkshop.Providers.ModeRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamWorkshopModeRoutingTest::RunTest(const FString&)
{
    if (!FModuleManager::Get().IsModuleLoaded(TEXT("DreamWorkshopEditor")))
    {
        AddInfo(TEXT("Enable DreamWorkshop to test cross-plugin input routing."));
        return true;
    }
    if (!GEditor || !GEditor->GetActiveViewport() || GEditor->PlayWorld || !GLevelEditorModeTools().IsDefaultModeActive())
    {
        AddError(TEXT("Use a level editor viewport in Selection mode outside PIE."));
        return false;
    }
    GLevelEditorModeTools().ActivateMode(DreamGroundWorkshopTest::ModeId);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<DreamGroundWorkshopTest::FExercise>(*this));
    return true;
}
#endif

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
