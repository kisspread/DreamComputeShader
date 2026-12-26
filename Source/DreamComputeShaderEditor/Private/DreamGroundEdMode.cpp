#include "DreamGroundEdMode.h"

#include "DreamGround.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Engine/Selection.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "LevelUtils.h"
#include "PrimitiveDrawingUtils.h"
#include "UnrealClient.h"

const FEditorModeID FDreamGroundEdMode::ModeId(TEXT("EM_DreamGroundBrush"));

namespace
{
    bool Navigating(FViewport* Viewport)
    {
        return Viewport->KeyState(EKeys::LeftAlt) || Viewport->KeyState(EKeys::RightAlt) ||
            Viewport->KeyState(EKeys::RightMouseButton) || Viewport->KeyState(EKeys::MiddleMouseButton);
    }
}

bool FDreamGroundEdMode::UpdateHit(FEditorViewportClient* Client, FViewport* Viewport)
{
    HoverViewport = Viewport;
    HoverGround.Reset();
    if (!Client || !Viewport || !Client->IsLevelEditorClient() || Navigating(Viewport)) return false;
    const FViewportCursorLocation Cursor = Client->GetCursorWorldLocationFromMousePos();
    const FVector Origin = Cursor.GetOrigin();
    const FVector Direction = Cursor.GetDirection();
    ADreamGround* Preferred = StrokeGround.Get();
    if (bWorkshop)
    {
        Preferred = WorkshopTarget.Get();
        if (!Preferred || Preferred->GetWorld() != Client->GetWorld()) return false;
    }
    else if (!Preferred)
    {
        USelection* Selection = GetModeManager()->GetSelectedActors();
        if (Selection && Selection->Num() == 1) Preferred = Cast<ADreamGround>(Selection->GetSelectedObject(0));
    }
    if (Preferred)
    {
        if (Preferred->IsHiddenEd() || FLevelUtils::IsLevelLocked(Preferred->GetLevel()) ||
            !Preferred->RaycastGround(Origin, Direction, HoverPoint)) return false;
        HoverGround = Preferred;
        return true;
    }

    double Closest = TNumericLimits<double>::Max();
    for (TActorIterator<ADreamGround> It(GetWorld()); It; ++It)
    {
        FVector Hit;
        if (It->IsHiddenEd() || FLevelUtils::IsLevelLocked(It->GetLevel()) || !It->RaycastGround(Origin, Direction, Hit)) continue;
        const double Distance = FVector::DistSquared(Origin, Hit);
        if (Distance < Closest)
        {
            Closest = Distance;
            HoverGround = *It;
            HoverPoint = Hit;
        }
    }
    return HoverGround.IsValid();
}

void FDreamGroundEdMode::ApplyInterpolated()
{
    ADreamGround* Ground = StrokeGround.Get();
    if (!Ground || HoverGround.Get() != Ground)
    {
        bContinueSegment = false;
        return;
    }
    if (!bContinueSegment)
    {
        Ground->ApplyDab(HoverPoint);
        LastStrokePoint = HoverPoint;
        bContinueSegment = true;
        return;
    }
    const FTransform& Transform = Ground->GetActorTransform();
    const FVector Delta = HoverPoint - LastStrokePoint;
    const double LocalDistance = Transform.InverseTransformVector(Delta).Size2D();
    const double Spacing = FMath::Max(0.25 * Ground->CellSize, 0.2 * Ground->BrushRadius);
    if (Spacing <= 0 || LocalDistance < Spacing) return;
    const int32 Count = FMath::FloorToInt(LocalDistance / Spacing);
    const FVector Step = Delta * (Spacing / LocalDistance);
    for (int32 Dab = 0; Dab < Count; ++Dab)
    {
        LastStrokePoint += Step;
        Ground->ApplyDab(LastStrokePoint);
    }
}

void FDreamGroundEdMode::FinishStroke()
{
    if (ADreamGround* Ground = StrokeGround.Get())
    {
        if (Ground->IsHiddenEd() || FLevelUtils::IsLevelLocked(Ground->GetLevel())) Ground->CancelStroke();
        else Ground->EndStroke();
    }
    StrokeGround.Reset();
    bContinueSegment = false;
    FViewport* Released = StrokeViewport;
    StrokeViewport = nullptr;
    if (Released && Released->HasMouseCapture()) Released->CaptureMouse(false);
}

void FDreamGroundEdMode::SetWorkshopTarget(ADreamGround* Ground)
{
    bWorkshop = true;
    WorkshopTarget = Ground;
}

void FDreamGroundEdMode::CancelDraft()
{
    PreviewRadius = 0.f;
    if (ADreamGround* Ground = StrokeGround.Get()) Ground->CancelStroke();
    StrokeGround.Reset();
    HoverGround.Reset();
    HoverViewport = nullptr;
    FinishStroke();
}

bool FDreamGroundEdMode::InputKey(FEditorViewportClient* Client, FViewport* Viewport, FKey Key, EInputEvent Event)
{
    if (Key == EKeys::Escape && Event == IE_Pressed)
    {
        if (HasDraft()) CancelDraft();
        else if (!bWorkshop) GetModeManager()->ActivateDefaultMode();
        return true;
    }
    if (Key == EKeys::LeftMouseButton && Event == IE_Released && StrokeViewport == Viewport)
    {
        if (UpdateHit(Client, Viewport)) ApplyInterpolated();
        FinishStroke();
        Viewport->Invalidate();
        return true;
    }
    if (Key == EKeys::LeftMouseButton && Event == IE_Pressed && UpdateHit(Client, Viewport))
    {
        if (HasDraft() || !HoverGround->BeginPreviewStroke()) return true;
        StrokeGround = HoverGround;
        StrokeViewport = Viewport;
        bContinueSegment = false;
        Viewport->CaptureMouse(true);
        ApplyInterpolated();
        Viewport->Invalidate();
        return true;
    }
    return FEdMode::InputKey(Client, Viewport, Key, Event);
}

bool FDreamGroundEdMode::MouseMove(FEditorViewportClient* Client, FViewport* Viewport, int32 X, int32 Y)
{
    const bool bHit = UpdateHit(Client, Viewport);
    if (StrokeViewport == Viewport)
    {
        if (Navigating(Viewport)) CancelDraft();
        else ApplyInterpolated();
    }
    Viewport->Invalidate();
    return bHit && StrokeGround.IsValid();
}

bool FDreamGroundEdMode::CapturedMouseMove(FEditorViewportClient* Client, FViewport* Viewport, int32 X, int32 Y)
{
    return MouseMove(Client, Viewport, X, Y);
}

bool FDreamGroundEdMode::MouseLeave(FEditorViewportClient* Client, FViewport* Viewport)
{
    HoverGround.Reset();
    HoverViewport = nullptr;
    bContinueSegment = false;
    return FEdMode::MouseLeave(Client, Viewport);
}

bool FDreamGroundEdMode::LostFocus(FEditorViewportClient* Client, FViewport* Viewport)
{
    if (StrokeViewport == Viewport) CancelDraft();
    return FEdMode::LostFocus(Client, Viewport);
}

void FDreamGroundEdMode::Exit()
{
    CancelDraft();
    FEdMode::Exit();
}

void FDreamGroundEdMode::Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI)
{
    FEdMode::Render(View, Viewport, PDI);
    const ADreamGround* Ground = HoverGround.Get();
    if (Ground && HoverViewport == Viewport)
    {
        const FTransform& Transform = Ground->GetActorTransform();
        DrawCircle(PDI, HoverPoint, Transform.TransformVector(FVector::ForwardVector),
            Transform.TransformVector(FVector::RightVector), FLinearColor::Yellow,
            PreviewRadius > 0.f ? PreviewRadius : Ground->BrushRadius, 64, SDPG_Foreground, 1.5f, 0.f, true);
    }
}
