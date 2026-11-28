#pragma once

#include "Components/StaticMeshComponent.h"
#include "DreamInstanceComponent.generated.h"

class FDreamPipelineRenderState;
struct FDreamSceneOutputHistory;

/** Render a published DreamInstance buffer on a mesh. Positions, quaternions and scale are component-local. */
UCLASS(ClassGroup=Rendering, meta=(BlueprintSpawnableComponent), HideCategories=(Collision, Physics, Navigation))
class DREAMCOMPUTESHADER_API UDreamInstanceComponent final : public UStaticMeshComponent
{
    GENERATED_BODY()

public:
    UDreamInstanceComponent();
    void SetInstanceSource(TSharedPtr<FDreamPipelineRenderState, ESPMode::ThreadSafe> State,
        FName Instances, FName Count, int32 Capacity, const FBox& LocalBounds);
    /** Mark an element interval dirty. Count growth/shrink is handled on GPU in addition to the requested interval. */
    void RefreshInstances(int32 FirstSlot = 0, int32 NumSlots = MAX_int32);
    UFUNCTION(BlueprintPure, Category="Dream|Inspection")
    FName GetInstanceResourceName() const { return InstanceName; }
    /** Explicit GPU readback: [liveCount, dirtyBegin, dirtyEnd, visibilityBegin, visibilityEnd, publishNumber]. */
    UFUNCTION(BlueprintCallable, Category="Dream|Inspection")
    TArray<int32> InspectLastSceneWrite() const;

    virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
    virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
    virtual bool SupportsStaticLighting() const override { return false; }
    virtual bool IsNavigationRelevant() const override { return false; }
    virtual bool ShouldCreatePhysicsState() const override { return false; }
    virtual bool RequiresGameThreadEndOfFrameRecreate() const override { return true; }
    virtual bool RequiresGameThreadEndOfFrameUpdates() const override { return true; }
    virtual void OnRegister() override;
    virtual void OnUnregister() override;
    virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
    virtual void SendRenderTransform_Concurrent() override;

protected:
    virtual FPrimitiveSceneProxy* CreateStaticMeshSceneProxy(Nanite::FMaterialAudit& Materials, bool bCreateNanite) override;

private:
    void Publish(UWorld* World);

    TSharedPtr<FDreamPipelineRenderState, ESPMode::ThreadSafe> Source;
    TSharedPtr<FDreamSceneOutputHistory, ESPMode::ThreadSafe> History;
    FName InstanceName;
    FName CountName;
    int32 Slots = 0;
    int32 DirtyFirst = MAX_int32;
    int32 DirtyEnd = 0;
    TAtomic<bool> bRefreshProxy{false};
    FBox OutputBounds = FBox(ForceInit);
    FDelegateHandle PreRender;
};
