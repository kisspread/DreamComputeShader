#pragma once

#include "EdMode.h"

class ADreamGround;

class FDreamGroundEdMode final : public FEdMode
{
public:
    static const FEditorModeID ModeId;
    virtual void Exit() override;
    virtual bool MouseMove(FEditorViewportClient* Client, FViewport* Viewport, int32 X, int32 Y) override;
    virtual bool CapturedMouseMove(FEditorViewportClient* Client, FViewport* Viewport, int32 X, int32 Y) override;
    virtual bool MouseLeave(FEditorViewportClient* Client, FViewport* Viewport) override;
    virtual bool LostFocus(FEditorViewportClient* Client, FViewport* Viewport) override;
    virtual bool InputKey(FEditorViewportClient* Client, FViewport* Viewport, FKey Key, EInputEvent Event) override;
    virtual void Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI) override;
    virtual bool UsesTransformWidget() const override { return false; }
    void SetWorkshopTarget(ADreamGround* Ground);
    void SetPreviewRadius(float Radius) { PreviewRadius = Radius; }
    bool HasDraft() const { return StrokeViewport != nullptr; }
    void CancelDraft();

private:
    bool UpdateHit(FEditorViewportClient* Client, FViewport* Viewport);
    void ApplyInterpolated();
    void FinishStroke();

    TWeakObjectPtr<ADreamGround> HoverGround;
    TWeakObjectPtr<ADreamGround> StrokeGround;
    TWeakObjectPtr<ADreamGround> WorkshopTarget;
    bool bWorkshop = false;
    float PreviewRadius = 0.f;
    FVector HoverPoint = FVector::ZeroVector;
    FVector LastStrokePoint = FVector::ZeroVector;
    FViewport* HoverViewport = nullptr;
    FViewport* StrokeViewport = nullptr;
    bool bContinueSegment = false;
};
