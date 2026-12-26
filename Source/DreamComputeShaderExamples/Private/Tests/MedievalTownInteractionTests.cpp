#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamMedievalTown.h"
#include "DreamTownGameMode.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EdMode.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "InputKeyEventArgs.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PlayInEditorDataTypes.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"
#include "Tests/AutomationEditorCommon.h"
#include "Widgets/SViewport.h"
#if WITH_DREAM_WORKSHOP
#include "DreamWorkshopLegacyAdapter.h"
#endif

namespace
{
// Deliver a viewport-local mouse move through the same scene viewport that caches live pointer positions.
// The test never warps the Windows mouse.
void MovePointer(FSceneViewport& View, FVector2D UV)
{
    auto Widget=View.GetViewportWidget().Pin();
    const FGeometry& G=Widget->GetCachedGeometry();
    const FVector2D P=G.LocalToAbsolute(UV*G.GetLocalSize());
    const FPointerEvent Pointer(FSlateApplication::CursorPointerIndex,P,P,
        TSet<FKey>(),EKeys::Invalid,0.f,FModifierKeysState());
    View.OnMouseMove(G,Pointer);
}
ADreamMedievalTown* GetTown(UWorld* World)
{
    if (World) for (TActorIterator<ADreamMedievalTown> It(World); It; ++It) return *It;
    return nullptr;
}
}

#if WITH_DREAM_WORKSHOP
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTownWorkshopBrushFlow, "DreamWorkshop.Providers.Town",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FTownWorkshopBrushFlow::RunTest(const FString&)
{
    UWorld* World = GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("Editor world"), World)) return false;
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient | RF_Transactional;
    auto* Town = World->SpawnActor<ADreamMedievalTown>(FVector(0, 0, 130000), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Temporary town"), Town)) return false;
    ON_SCOPE_EXIT { Town->Destroy(); };
    Town->ChooseBrush(ETownBrush::Road);
    const int32 Start = Town->Strokes.Num();
    const FName Tool(TEXT("DCS.Town"));
    DreamWorkshop::FBrushTestView View;
    if (!TestTrue(TEXT("Perspective viewport"), View.AimAt(Town, Town->GroundWorld({-1400,2400}), 1850.))) return false;
    auto Session = View.Find(Tool);
    if (!TestTrue(TEXT("Town provider registered"), Session.IsValid())) return false;
    Session->Activate(Tool, *World, nullptr);
    ON_SCOPE_EXIT { Session->Deactivate(); };
    TestTrue(TEXT("Town panel exposes row settings"), View.ShowsField(Session->MakeParameters(), TEXT("NewWindows")));
    View.Move(*Session, .36);
    TestFalse(TEXT("Number keys remain available to Workshop"), View.Key(*Session, EKeys::Two));
    TestTrue(TEXT("Brush unchanged"), Town->Brush == ETownBrush::Road);
    TestTrue(TEXT("Start town stroke"), View.Key(*Session, EKeys::LeftMouseButton));
    View.Move(*Session, .65);
    TestTrue(TEXT("Editor stroke preview"), Session->HasDraft() && Town->IsDrawing());
    TestTrue(TEXT("Discard with Escape"), View.Key(*Session, EKeys::Escape));
    TestFalse(TEXT("Esc clears draft"), Town->IsDrawing() || Session->HasDraft());
    TestEqual(TEXT("Esc kept original data"), Town->Strokes.Num(), Start);
    Town->ChooseBrush(ETownBrush::Wall);
    View.Move(*Session, .36);
    View.Key(*Session, EKeys::LeftMouseButton);
    View.Move(*Session, .65);
    View.Key(*Session, EKeys::LeftMouseButton, IE_Released);
    if (!TestEqual(TEXT("Release adds exactly one stroke"), Town->Strokes.Num(), Start + 1)) return false;
    TestTrue(TEXT("Applied wall stroke"), Town->Strokes.Last().Brush == ETownBrush::Wall);
    TestTrue(TEXT("One undo"), GEditor->UndoTransaction());
    TestEqual(TEXT("Undo restores initial town"), Town->Strokes.Num(), Start);
    TestFalse(TEXT("Standalone town mode stayed inactive"), GLevelEditorModeTools().IsModeActive(TEXT("EM_DreamTown")));
    return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTownEditorBrushFlow, "DreamComputeShader.Town.ViewportBrush",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FTownEditorBrushFlow::RunTest(const FString&)
{
    auto* C=GCurrentLevelEditingViewportClient;
    if (!C && GEditor) for (auto* V:GEditor->GetLevelViewportClients()) if (V && V->IsPerspective()) {C=V;break;}
    if (!C || !C->IsPerspective() || !C->GetEditorViewportWidget()) { AddError(TEXT("Missing perspective viewport")); return false; }
    const auto V=C->GetEditorViewportWidget()->GetSceneViewport();
    auto* Town=GetTown(C->GetWorld());
    if (!TestNotNull(TEXT("Open L_MedievalTown for editor brush verification"),Town) || !V) return false;
    const auto OldLoc=C->GetViewLocation();
    const auto OldRot=C->GetViewRotation();
    const int32 Start=Town->Strokes.Num();
    auto& Modes=GLevelEditorModeTools();
    ON_SCOPE_EXIT
    {
        Modes.ActivateDefaultMode();
        if (Town->Strokes.Num()==Start+1) GEditor->UndoTransaction();
        C->SetViewLocation(OldLoc); C->SetViewRotation(OldRot); V->Invalidate();
    };
    C->SetViewLocation(Town->GroundWorld(FVector2D(-1400,2400),1850));
    C->SetViewRotation(FRotator(-90,0,0));
    Town->StartTownBrush();
    if (!TestTrue(TEXT("Town painting mode active"),Modes.IsModeActive(TEXT("EM_DreamTown")))) return false;
    MovePointer(*V,{.36,.5});
    Modes.InputKey(C,V.Get(),EKeys::Two,IE_Pressed);
    Modes.InputKey(C,V.Get(),EKeys::LeftMouseButton,IE_Pressed);
    MovePointer(*V,{.60,.50});
    Modes.CapturedMouseMove(C,V.Get(),V->GetMouseX(),V->GetMouseY());
    MovePointer(*V,{.67,.51});
    Modes.InputKey(C,V.Get(),EKeys::LeftMouseButton,IE_Released);
    if (!TestEqual(TEXT("One native drag adds one saved stroke"),Town->Strokes.Num(),Start+1)) return false;
    TestTrue(TEXT("Keyboard selected the wall brush"),Town->Strokes.Last().Brush==ETownBrush::Wall);
    TestTrue(TEXT("Ray picked distinct points on the hillside"),FVector2D::Distance(Town->Strokes.Last().Points[0],Town->Strokes.Last().Points.Last())>200);
    GEditor->UndoTransaction(); Town->UpdateInputs();
    TestEqual(TEXT("Undo restores the editor stroke array"),Town->Strokes.Num(),Start);
    GEditor->RedoTransaction(); Town->UpdateInputs();
    TestEqual(TEXT("Redo replays one stroke"),Town->Strokes.Num(),Start+1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTownPlayerBrushFlow, "DreamComputeShader.Town.PlayerBrush",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FTownPlayerBrushFlow::RunTest(const FString&)
{
    if (!GEditor || GEditor->IsPlaySessionInProgress()) return false;
    FRequestPlaySessionParams Request;
    Request.GlobalMapOverride=TEXT("/DreamComputeShader/Examples/PipelineLab/L_MedievalTown");
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Deadline=FPlatformTime::Seconds()+45]()
    {
        UWorld* W=GEditor->PlayWorld;
        auto* T=GetTown(W);
        auto* PC=W?Cast<ADreamTownController>(W->GetFirstPlayerController()):nullptr;
        auto* Client=W?W->GetGameViewport():nullptr;
        auto* V=Client?Client->GetGameViewport():nullptr;
        if (!T || !PC || !V || V->GetSizeXY().GetMin()<100 || !V->GetViewportWidget().IsValid())
        {
            if (FPlatformTime::Seconds()<Deadline) return false;
            AddError(TEXT("PIE failed to open the town controller and viewport")); return true;
        }
        int32 Start=T->Strokes.Num();
        auto Send=[&](FKey Key,EInputEvent Event){ PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key,Event,Event==IE_Released?0.f:1.f)); };
        Send(EKeys::One,IE_Pressed);
        MovePointer(*V,{.40,.52}); Send(EKeys::LeftMouseButton,IE_Pressed);
        MovePointer(*V,{.58,.54}); Send(EKeys::LeftMouseButton,IE_Released);
        TestEqual(TEXT("PIE drag adds a road from the public player entry"),T->Strokes.Num(),Start+1);
        if (T->Strokes.Num()>Start)
        {
            TestTrue(TEXT("Release selected the new road"),T->Selected() && T->Selected()->Brush==ETownBrush::Road);
            Send(EKeys::Delete,IE_Pressed);
            TestEqual(TEXT("Player delete removes the selected stroke"),T->Strokes.Num(),Start);
        }
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
