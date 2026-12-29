#include "DreamTriangleMeshBuffers.h"
#include "DreamPipelineLanguage.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

namespace
{
class FDreamPackTrianglesCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FDreamPackTrianglesCS);
    SHADER_USE_PARAMETER_STRUCT(FDreamPackTrianglesCS,FGlobalShader);
public:
    class FInlineArgs : SHADER_PERMUTATION_BOOL("DCS_INLINE_DRAW_ARGS");
    using FPermutationDomain = TShaderPermutationDomain<FInlineArgs>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER(uint32, VertexCapacity)
        SHADER_PARAMETER(uint32, IndexCapacity)
        SHADER_PARAMETER(uint32, DrawBase)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, SourcePositions)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, SourceNormals)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SourceIndices)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SourceCount)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, DrawPositions)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, DrawTangents)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float2>, DrawUVs)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, DrawIndices)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, DrawArguments)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FDreamPackTrianglesCS,"/DreamCompute/Private/PackTriangles.usf","Main",SF_Compute);
}

void FDreamTriangleMeshBuffers::Allocate(int32 Vertices,int32 IndexSlots,
    const TSharedPtr<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe>& Owner,
    TArray<TWeakPtr<FDreamDrawPage,ESPMode::ThreadSafe>>& Pages)
{
    check(IsInRenderingThread());
    VertexCapacity=Vertices; IndexCapacity=IndexSlots;
    // Vertices/Floats and packed tangent+sign pairs follow the engine LocalVertexFactory ABI.
    Positions=AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(4,3u*Vertices),TEXT("Dream.Mesh.Position"));
    // Only use the tail when all five words fit in the existing aligned allocation.
    static_assert(sizeof(FRHIDrawIndexedIndirectParameters) == 5 * sizeof(uint32));
    const uint32 End = Align(2u * Vertices * uint32(sizeof(uint32)), 32u);
    const bool bInline = GDynamicRHI->GetInterfaceType()==ERHIInterfaceType::D3D12 &&
        uint64(End)+sizeof(FRHIDrawIndexedIndirectParameters) <= Align(uint64(Vertices)*8, uint64(65536));
    auto TangentDesc=FRDGBufferDesc::CreateBufferDesc(4,bInline ? End/4+5 : 2u*Vertices);
    if (bInline) TangentDesc.Usage |= EBufferUsageFlags::DrawIndirect;
    Tangents=AllocatePooledBuffer(TangentDesc,TEXT("Dream.Mesh.Tangents"));
    UVs=AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(8,Vertices),TEXT("Dream.Mesh.UV0"));
    auto IndicesDesc=FRDGBufferDesc::CreateBufferDesc(4,IndexSlots);
    IndicesDesc.Usage &= ~EBufferUsageFlags::VertexBuffer;
    IndicesDesc.Usage |= EBufferUsageFlags::IndexBuffer;
    Indices=AllocatePooledBuffer(IndicesDesc,TEXT("Dream.Mesh.Indices"));
    if (bInline)
    {
        Arguments=Tangents;
        ArgumentOffset=End;
        return;
    }
    Pages.RemoveAllSwap([](const auto& Weak){return !Weak.IsValid();});
    int32 Slot=0;
    for (auto& Weak:Pages)
    {
        auto Candidate=Weak.Pin();
        if (!Candidate) continue;
        Slot=Candidate->Owners.IndexOfByPredicate([](const auto& Lease){return !Lease.IsValid();});
        if (Slot==INDEX_NONE) Slot=Candidate->Owners.Num();
        if (uint32(Slot)>=FDreamDrawPage::Slots) continue;
        Page=Candidate;
        break;
    }
    if (!Page)
    {
        Page=MakeShared<FDreamDrawPage,ESPMode::ThreadSafe>();
        Page->Buffer=AllocatePooledBuffer(FRDGBufferDesc::CreateIndirectDesc(65536u/4),TEXT("Dream.Mesh.DrawIndexedArguments"));
        Pages.Add(Page);
        Slot=0;
    }
    if (Slot==Page->Owners.Num()) Page->Owners.AddDefaulted();
    Page->Owners[Slot]=Owner;
    Arguments=Page->Buffer;
    ArgumentOffset=Slot*FDreamDrawPage::Stride;
}

bool FDreamTriangleMeshBuffers::Matches(const FDreamTriangleMeshOutputDecl& O) const
{
    return bPublished && O.Positions==PositionSource && O.Normals==NormalSource && O.Indices==IndexSource && O.IndexCount==CountSource;
}

void FDreamTriangleMeshBuffers::Publish(FRDGBuilder& Graph, const FDreamTriangleMeshOutputDecl& O,
    FRDGBufferRef InPositions, FRDGBufferRef InNormals, FRDGBufferRef InIndices, FRDGBufferRef InCount, uint32 CountOffset)
{
    auto PositionsRDG=Graph.RegisterExternalBuffer(Positions);
    auto TangentsRDG=Graph.RegisterExternalBuffer(Tangents);
    auto UVsRDG=Graph.RegisterExternalBuffer(UVs);
    auto IndicesRDG=Graph.RegisterExternalBuffer(Indices);
    auto ArgsRDG=Page ? Graph.RegisterExternalBuffer(Arguments) : TangentsRDG;
    auto* P=Graph.AllocParameters<FDreamPackTrianglesCS::FParameters>();
    P->VertexCapacity=VertexCapacity; P->IndexCapacity=IndexCapacity;
    P->SourcePositions=Graph.CreateSRV(InPositions); P->SourceNormals=Graph.CreateSRV(InNormals);
    P->SourceIndices=Graph.CreateSRV(InIndices); P->SourceCount=Graph.CreateSRV(FRDGBufferSRVDesc(InCount,CountOffset,1));
    P->DrawPositions=Graph.CreateUAV(FRDGBufferUAVDesc(PositionsRDG,PF_R32_FLOAT));
    P->DrawTangents=Graph.CreateUAV(FRDGBufferUAVDesc(TangentsRDG,PF_R32_UINT));
    P->DrawUVs=Graph.CreateUAV(FRDGBufferUAVDesc(UVsRDG,PF_G32R32F));
    P->DrawIndices=Graph.CreateUAV(FRDGBufferUAVDesc(IndicesRDG,PF_R32_UINT));
    P->DrawBase=ArgumentOffset/4;
    if (Page) P->DrawArguments=Graph.CreateUAV(FRDGBufferUAVDesc(ArgsRDG,PF_R32_UINT));
    FDreamPackTrianglesCS::FPermutationDomain Variant;
    Variant.Set<FDreamPackTrianglesCS::FInlineArgs>(!Page);
    // Wrapped dispatch supports vertex arrays larger than one D3D12 x dimension.
    const int32 WorkItems=FMath::Max(VertexCapacity,IndexCapacity/3);
    FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Dcs.PublishTriangles %s",*O.Name.ToString()),
        GetGlobalShaderMap(GMaxRHIFeatureLevel)->GetShader<FDreamPackTrianglesCS>(Variant),P,
        FComputeShaderUtils::GetGroupCountWrapped(WorkItems,64));
    const ERHIAccess VertexAccess=ERHIAccess::VertexOrIndexBuffer|ERHIAccess::SRVMask;
    Graph.SetBufferAccessFinal(PositionsRDG,VertexAccess);
    if (Page) Graph.SetBufferAccessFinal(TangentsRDG,VertexAccess);
    Graph.SetBufferAccessFinal(UVsRDG,VertexAccess);
    Graph.SetBufferAccessFinal(IndicesRDG,ERHIAccess::VertexOrIndexBuffer);
    Graph.SetBufferAccessFinal(ArgsRDG,ArgumentAccess());
    PositionSource=O.Positions; NormalSource=O.Normals; IndexSource=O.Indices; CountSource=O.IndexCount;
    bPublished=true;
}
