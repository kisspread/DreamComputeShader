#include "DreamTriangleMeshComponent.h"
#include "DreamTriangleMeshBuffers.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "SceneView.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshBatch.h"
#include "MeshElementCollector.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "RenderUtils.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "SceneInterface.h"
#include "SceneManagement.h"

namespace
{
class FDreamTriangleMeshProxy final : public FPrimitiveSceneProxy
{
    FDreamTriangleMeshSource Source;
    UMaterialInterface* Material;
    FMaterialRelevance Relevance;
    TSharedPtr<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe> Buffers;
    FVertexBuffer Positions,Tangents,UVs;
    FIndexBuffer Indices;
    FLocalVertexFactory VF;
public:
    explicit FDreamTriangleMeshProxy(UDreamTriangleMeshComponent* Component)
        : FPrimitiveSceneProxy(Component), Source(Component->GetMeshSource()), Material(Component->GetMaterial(0)),
          VF(GetScene().GetFeatureLevel(),"DreamTriangleMesh")
    {
        if (!Material) Material=UMaterial::GetDefaultMaterial(MD_Surface);
        Relevance=Material->GetRelevance_Concurrent(GetScene().GetShaderPlatform());
    }
    virtual SIZE_T GetTypeHash() const override { static uint8 Key; return reinterpret_cast<SIZE_T>(&Key); }
    virtual uint32 GetMemoryFootprint() const override { return sizeof(*this)+GetAllocatedSize(); }
    virtual void CreateRenderThreadResources(FRHICommandListBase& Cmd) override
    {
        FPrimitiveSceneProxy::CreateRenderThreadResources(Cmd);
        Buffers=Source.State->TriangleBuffers_RenderThread(Source.Output,Source.VertexCapacity,Source.IndexCapacity);
        Positions.VertexBufferRHI=Buffers->Positions->GetRHI();
        Tangents.VertexBufferRHI=Buffers->Tangents->GetRHI();
        UVs.VertexBufferRHI=Buffers->UVs->GetRHI();
        Indices.IndexBufferRHI=Buffers->Indices->GetRHI();
        Positions.InitResource(Cmd); Tangents.InitResource(Cmd); UVs.InitResource(Cmd); Indices.InitResource(Cmd);
        auto Typed=[&Cmd](const FVertexBuffer& B,EPixelFormat Format)
        {
            return Cmd.CreateShaderResourceView(B.VertexBufferRHI,FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(Format));
        };
        FLocalVertexFactory::FDataType Data;
        Data.PositionComponent=FVertexStreamComponent(&Positions,0,12,VET_Float3);
        Data.PositionComponentSRV=Typed(Positions,PF_R32_FLOAT);
        Data.TangentBasisComponents[0]=FVertexStreamComponent(&Tangents,0,8,VET_PackedNormal,EVertexStreamUsage::ManualFetch);
        Data.TangentBasisComponents[1]=FVertexStreamComponent(&Tangents,4,8,VET_PackedNormal,EVertexStreamUsage::ManualFetch);
        Data.TangentsSRV=Typed(Tangents,PF_R8G8B8A8_SNORM);
        Data.TextureCoordinates.Add(FVertexStreamComponent(&UVs,0,8,VET_Float2,EVertexStreamUsage::ManualFetch));
        Data.TextureCoordinatesSRV=Typed(UVs,PF_G32R32F);
        Data.NumTexCoords=1;
        Data.LightMapCoordinateComponent=Data.TextureCoordinates[0];
        VF.SetData(Cmd,Data);
        VF.InitResource(Cmd);
    }
    virtual void DestroyRenderThreadResources() override
    {
        VF.ReleaseResource(); Indices.ReleaseResource(); UVs.ReleaseResource(); Tangents.ReleaseResource(); Positions.ReleaseResource();
        Buffers.Reset();
        FPrimitiveSceneProxy::DestroyRenderThreadResources();
    }
    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
    {
        FPrimitiveViewRelevance Out;
        Out.bDrawRelevance=IsShown(View);
        Out.bDynamicRelevance=true;
        Out.bRenderInMainPass=ShouldRenderInMainPass();
        Out.bRenderCustomDepth=ShouldRenderCustomDepth();
        Out.bUsesLightingChannels=GetLightingChannelMask()!=GetDefaultLightingChannelMask();
        Relevance.SetPrimitiveViewRelevance(Out);
        Out.bVelocityRelevance=(VelocityIncludeStationaryPrimitives(View->GetShaderPlatform()) || DrawsVelocity()) &&
            Out.bOpaque && Out.bRenderInMainPass;
        return Out;
    }
    virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views,const FSceneViewFamily& Family,
        uint32 VisibilityMap,FMeshElementCollector& Collector) const override
    {
        if (!Buffers || !Buffers->bPublished) return;
        for (int32 I=0;I<Views.Num();++I)
        {
            if (!(VisibilityMap & (1u<<I))) continue;
            auto& Batch=Collector.AllocateMesh();
            Batch.VertexFactory=&VF; Batch.MaterialRenderProxy=Material->GetRenderProxy();
            Batch.ReverseCulling=IsLocalToWorldDeterminantNegative();
            Batch.Type=PT_TriangleList; Batch.DepthPriorityGroup=SDPG_World;
            Batch.CastShadow=false;
            auto& Element=Batch.Elements[0];
            Element.IndexBuffer=&Indices;
            Element.IndirectArgsBuffer=Buffers->Arguments->GetRHI();
            Element.IndirectArgsOffset=Buffers->ArgumentOffset; Element.NumPrimitives=0; Element.NumInstances=1;
            Element.FirstIndex=0; Element.MinVertexIndex=0; Element.MaxVertexIndex=Source.VertexCapacity-1;
            auto& Uniform=Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
            FPrimitiveUniformShaderParametersBuilder Builder;
            BuildUniformShaderParameters(Builder);
            Uniform.Set(Collector.GetRHICommandList(),Builder);
            Element.PrimitiveUniformBufferResource=&Uniform.UniformBuffer;
            Collector.AddMesh(I,Batch);
        }
    }
};
}

UDreamTriangleMeshComponent::UDreamTriangleMeshComponent()
{
    SetMobility(EComponentMobility::Movable);
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    SetCastShadow(false); // UE's VSM instance-culling pass substitutes CPU-derived primitive counts.
    bAffectDynamicIndirectLighting=false; bAffectDistanceFieldLighting=false; bVisibleInRayTracing=false;
}
void UDreamTriangleMeshComponent::SetMeshSource(TSharedPtr<FDreamPipelineRenderState,ESPMode::ThreadSafe> State,
    const FDreamTriangleMeshOutputDecl& Output,int32 VertexCapacity,int32 IndexCapacity,const FBox& LocalBounds)
{
    const FDreamTriangleMeshSource NewSource{MoveTemp(State),Output.Name,Output.Positions,Output.Normals,Output.Indices,Output.IndexCount,
        VertexCapacity,IndexCapacity};
    if (NewSource==Source && MeshBounds==LocalBounds) return;
    Source=NewSource;MeshBounds=LocalBounds;
    UpdateBounds();MarkRenderStateDirty();
}
FBoxSphereBounds UDreamTriangleMeshComponent::CalcBounds(const FTransform& T) const
{
    return FBoxSphereBounds(MeshBounds.IsValid?MeshBounds:FBox(FVector(-1),FVector(1))).TransformBy(T);
}
FPrimitiveSceneProxy* UDreamTriangleMeshComponent::CreateSceneProxy()
{
    return Source.State && Source.VertexCapacity>0 && Source.IndexCapacity>=3 ? new FDreamTriangleMeshProxy(this) : nullptr;
}
TArray<int32> UDreamTriangleMeshComponent::InspectDrawArgs() const
{
    TArray<int32> Result;
    if (!Source.State) return Result;
    ENQUEUE_RENDER_COMMAND(DreamInspectTriangleArgs)([S=Source,&Result](FRHICommandListImmediate& Cmd)
    {
        auto Mesh=S.State->TriangleBuffers_RenderThread(S.Output,S.VertexCapacity,S.IndexCapacity);
        if (!Mesh->bPublished) return;
        FRHIGPUBufferReadback Readback(TEXT("Dream.InspectTriangleDraw"));
        FRDGBuilder Graph(Cmd);
        auto Buffer=Graph.RegisterExternalBuffer(Mesh->Arguments);
        constexpr uint32 Bytes=sizeof(FRHIDrawIndexedIndirectParameters);
        // Read back only the command, even if it lives after millions of tangents.
        if (Mesh->ArgumentOffset)
        {
            auto* Slice=Graph.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(4,5),TEXT("Dream.InspectCommand"));
            AddCopyBufferPass(Graph,Slice,0,Buffer,Mesh->ArgumentOffset,Bytes);
            AddEnqueueCopyPass(Graph,&Readback,Slice,Bytes);
        }
        else AddEnqueueCopyPass(Graph,&Readback,Buffer,Bytes);
        Graph.SetBufferAccessFinal(Buffer,Mesh->ArgumentAccess());
        Graph.Execute();Cmd.SubmitAndBlockUntilGPUIdle();
        if (const void* Raw=Readback.Lock(Bytes))
        {
            Result.Append(static_cast<const int32*>(Raw),5);
            Readback.Unlock();
        }
    });
    FlushRenderingCommands();
    return Result;
}
