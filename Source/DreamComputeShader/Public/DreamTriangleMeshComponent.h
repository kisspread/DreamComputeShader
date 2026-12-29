#pragma once

#include "Components/MeshComponent.h"
#include "DreamPipelineGPU.h"
#include "DreamTriangleMeshComponent.generated.h"

/** Copy on the game thread and capture by value for render commands. The state keeps source allocations alive.
 * On the render thread register State->FindPooled_RenderThread(Positions/Normals/Indices/IndexCount)
 * with an RDG graph to read the unconverted compute data. For IndexCount use a one-element
 * FRDGBufferSRVDesc with State->GetBufferOffset_RenderThread(IndexCount) as its byte offset. */
struct DREAMCOMPUTESHADER_API FDreamTriangleMeshSource
{
    TSharedPtr<FDreamPipelineRenderState,ESPMode::ThreadSafe> State;
    FName Output, Positions, Normals, Indices, IndexCount;
    int32 VertexCapacity=0, IndexCapacity=0;
    bool operator==(const FDreamTriangleMeshSource&) const = default;
};

UCLASS(ClassGroup=(Rendering), meta=(BlueprintSpawnableComponent))
class DREAMCOMPUTESHADER_API UDreamTriangleMeshComponent : public UMeshComponent
{
    GENERATED_BODY()
public:
    UDreamTriangleMeshComponent();
    void SetMeshSource(TSharedPtr<FDreamPipelineRenderState,ESPMode::ThreadSafe> State,
        const FDreamTriangleMeshOutputDecl& Output,int32 VertexCapacity,int32 IndexCapacity,const FBox& LocalBounds);
    FDreamTriangleMeshSource GetMeshSource() const { return Source; }
    UFUNCTION(BlueprintPure,Category="Pipeline|Inspection") FName GetMeshOutputName() const { return Source.Output; }
    /** Explicit debugging fence. Returns the five words submitted to DrawIndexedIndirect. */
    UFUNCTION(BlueprintCallable,Category="Pipeline|Inspection") TArray<int32> InspectDrawArgs() const;
    virtual int32 GetNumMaterials() const override { return 1; }
    virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
    virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
private:
    FDreamTriangleMeshSource Source;
    FBox MeshBounds=FBox(ForceInit);
};
