#if WITH_DEV_AUTOMATION_TESTS

#include "DreamGround.h"
#include "DreamGroundEdMode.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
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

#endif
