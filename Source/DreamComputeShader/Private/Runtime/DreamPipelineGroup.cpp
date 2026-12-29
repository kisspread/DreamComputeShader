#include "Runtime/DreamPipelineGroup.h"
#include "Runtime/DreamDataPages.h"
#include "DreamPipelineLanguage.h"
#include "GlobalShader.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/DreamSubmitTrace.h"
#include "Misc/CommandLine.h"
#endif
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

namespace
{
class FDreamClampGroupCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FDreamClampGroupCS);
    SHADER_USE_PARAMETER_STRUCT(FDreamClampGroupCS, FGlobalShader);
public:
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, NumLimits)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, Limits)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Counters)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FDreamClampGroupCS, "/DreamCompute/Private/ClampGroup.usf", "Main", SF_Compute);
// Four independent vertex/index UAVs per mesh and at most one shared command
// page. Three lanes fit within the D3D12 RHI's 16-UAV limit.
BEGIN_SHADER_PARAMETER_STRUCT(FDreamMeshStreams, )
    SHADER_PARAMETER(uint32, Base)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Points)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Normals)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Indices)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Count)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, Positions)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Tangents)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float2>, UVs)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Faces)
END_SHADER_PARAMETER_STRUCT()

class FDreamPackGroupCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FDreamPackGroupCS);
    SHADER_USE_PARAMETER_STRUCT(FDreamPackGroupCS,FGlobalShader);
public:
    class FInlineArgs : SHADER_PERMUTATION_BOOL("DCS_INLINE_DRAW_ARGS");
    using FPermutationDomain = TShaderPermutationDomain<FInlineArgs>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, VertexCapacity)
        SHADER_PARAMETER(uint32, IndexCapacity)
        SHADER_PARAMETER_STRUCT(FDreamMeshStreams, A)
        SHADER_PARAMETER_STRUCT(FDreamMeshStreams, B)
        SHADER_PARAMETER_STRUCT(FDreamMeshStreams, C)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Commands)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return P.Platform == SP_PCD3D_SM6;
    }
};
IMPLEMENT_GLOBAL_SHADER(FDreamPackGroupCS, "/DreamCompute/Private/PackTriangleGroup.usf", "Main", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FDreamIndexStreams, )
    SHADER_PARAMETER(uint32, Base)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Indices)
    SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Count)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Faces)
    SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Target)
END_SHADER_PARAMETER_STRUCT()

class FDreamPackIndicesCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FDreamPackIndicesCS);
    SHADER_USE_PARAMETER_STRUCT(FDreamPackIndicesCS,FGlobalShader);
public:
    class FInlineArgs : SHADER_PERMUTATION_BOOL("DCS_INLINE_DRAW_ARGS");
    using FPermutationDomain = TShaderPermutationDomain<FInlineArgs>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, VertexCapacity)
        SHADER_PARAMETER(uint32, IndexCapacity)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, A)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, B)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, C)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, D)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, E)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, F)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, G)
        SHADER_PARAMETER_STRUCT(FDreamIndexStreams, H)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Commands)
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return P.Platform==SP_PCD3D_SM6;
    }
};
IMPLEMENT_GLOBAL_SHADER(FDreamPackIndicesCS, "/DreamCompute/Private/PackIndexGroup.usf", "Main", SF_Compute);

bool Compatible(const DreamGraph::FMeshWrite* Writes, int32 Width, bool bIndicesOnly)
{
    const auto& Head=*Writes[0].Mesh;
    for (int32 I=0;I<Width;++I)
    {
        const auto& M=*Writes[I].Mesh;
        if ((bIndicesOnly && !Writes[I].bIndicesOnly) || M.VertexCapacity!=Head.VertexCapacity ||
            M.IndexCapacity!=Head.IndexCapacity || M.Page!=Head.Page) return false;
    }
    return true;
}

bool PublishIndices(FRDGBuilder& Graph, const DreamGraph::FMeshWrite* Writes)
{
    const auto& Head=*Writes[0].Mesh;
    const int32 Items=Head.IndexCapacity/3;
    if (Items<1 || Items>65535*64 || !Compatible(Writes,8,true)) return false;
    auto* P=Graph.AllocParameters<FDreamPackIndicesCS::FParameters>();
    P->VertexCapacity=Head.VertexCapacity;
    P->IndexCapacity=Head.IndexCapacity;
    FDreamIndexStreams* Streams[]={&P->A,&P->B,&P->C,&P->D,&P->E,&P->F,&P->G,&P->H};
    auto* Args=Head.Page ? Graph.RegisterExternalBuffer(Head.Arguments) : nullptr;
    for (int32 I=0;I<8;++I)
    {
        const auto& W=Writes[I];
        auto& M=*W.Mesh;
        auto& S=*Streams[I];
        S.Base=M.ArgumentOffset/4;
        S.Indices=Graph.CreateSRV(W.Indices);
        S.Count=Graph.CreateSRV(FRDGBufferSRVDesc(W.Count,W.Offset,1));
        auto* Indices=Graph.RegisterExternalBuffer(M.Indices);
        S.Faces=Graph.CreateUAV(Indices,PF_R32_UINT);
        Graph.SetBufferAccessFinal(Indices,ERHIAccess::VertexOrIndexBuffer);
        if (Args) P->Commands=DreamPageWriter(Graph,Args,M.ArgumentOffset);
        else
        {
            auto* Target=Graph.RegisterExternalBuffer(M.Arguments);
            S.Target=Graph.CreateUAV(Target,PF_R32_UINT);
            Graph.SetBufferAccessFinal(Target,M.ArgumentAccess());
        }
    }
    if (Args) Graph.SetBufferAccessFinal(Args,Head.ArgumentAccess());
    FDreamPackIndicesCS::FPermutationDomain Variant;
    Variant.Set<FDreamPackIndicesCS::FInlineArgs>(!Args);
    TShaderMapRef<FDreamPackIndicesCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel),Variant);
    FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Dcs.PublishIndices x8"),Shader,P,
        FIntVector(FMath::DivideAndRoundUp(Items,64),1,8));
    return true;
}

bool PublishThree(FRDGBuilder& Graph, const DreamGraph::FMeshWrite* Writes)
{
    const auto& Head = *Writes[0].Mesh;
    const int32 Items = FMath::Max(Head.VertexCapacity,Head.IndexCapacity/3);
    if (Items > 65535*64 || !Compatible(Writes,3,false)) return false;
    auto* Params = Graph.AllocParameters<FDreamPackGroupCS::FParameters>();
    Params->VertexCapacity=Head.VertexCapacity;
    Params->IndexCapacity=Head.IndexCapacity;
    FDreamMeshStreams* Streams[]={&Params->A,&Params->B,&Params->C};
    auto* Args = Head.Page ? Graph.RegisterExternalBuffer(Head.Arguments) : nullptr;
    for (int32 I=0; I<3; ++I)
    {
        const auto& Write=Writes[I];
        auto& M=*Write.Mesh;
        auto& S=*Streams[I];
        S.Base=M.ArgumentOffset/4;
        S.Points=Graph.CreateSRV(Write.Positions);
        S.Normals=Graph.CreateSRV(Write.Normals);
        S.Indices=Graph.CreateSRV(Write.Indices);
        S.Count=Graph.CreateSRV(FRDGBufferSRVDesc(Write.Count,Write.Offset,1));
        auto* Positions=Graph.RegisterExternalBuffer(M.Positions);
        auto* Tangents=Graph.RegisterExternalBuffer(M.Tangents);
        auto* UVs=Graph.RegisterExternalBuffer(M.UVs);
        auto* Indices=Graph.RegisterExternalBuffer(M.Indices);
        S.Positions=Graph.CreateUAV(Positions,PF_R32_FLOAT);
        S.Tangents=Graph.CreateUAV(Tangents,PF_R32_UINT);
        S.UVs=Graph.CreateUAV(UVs,PF_G32R32F);
        S.Faces=Graph.CreateUAV(Indices,PF_R32_UINT);
        if (Args) Params->Commands=DreamPageWriter(Graph,Args,M.ArgumentOffset);
        const ERHIAccess Vertex=ERHIAccess::VertexOrIndexBuffer|ERHIAccess::SRVMask;
        Graph.SetBufferAccessFinal(Positions,Vertex);
        Graph.SetBufferAccessFinal(Tangents,Args ? Vertex : M.ArgumentAccess());
        Graph.SetBufferAccessFinal(UVs,Vertex);
        Graph.SetBufferAccessFinal(Indices,ERHIAccess::VertexOrIndexBuffer);
        M.PositionSource=Write.Output->Positions;
        M.NormalSource=Write.Output->Normals;
        M.IndexSource=Write.Output->Indices;
        M.CountSource=Write.Output->IndexCount;
        M.bPublished=true;
    }
    if (Args) Graph.SetBufferAccessFinal(Args,Head.ArgumentAccess());
    FDreamPackGroupCS::FPermutationDomain Variant;
    Variant.Set<FDreamPackGroupCS::FInlineArgs>(!Args);
    TShaderMapRef<FDreamPackGroupCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel),Variant);
    FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Dcs.PublishTriangles x3"),Shader,Params,
        FIntVector(FMath::DivideAndRoundUp(Items,64),1,3));
    return true;
}

}

namespace DreamGraph
{
FRDGBufferUAVRef FGroupOutputs::Writer(FRDGBuilder& Graph, FRDGBufferRef Buffer)
{
    auto& Page = Pages.FindOrAdd(Buffer);
    if (!Page.View)
        Page.View = Graph.CreateUAV(FRDGBufferUAVDesc(Buffer), ERDGUnorderedAccessViewFlags::SkipBarrier);
    return Page.View;
}

void FGroupOutputs::AddLimit(FRDGBufferRef Buffer, uint32 Offset, uint32 Limit)
{
    Pages.FindChecked(Buffer).Limits.Emplace(Offset / sizeof(uint32), Limit);
}

void FGroupOutputs::Publish(FRDGBuilder& Graph, bool bCombine)
{
    for (const auto& Pair : Pages)
    {
        const auto& Limits = Pair.Value.Limits;
        if (Limits.IsEmpty()) continue;
        auto* Params = Graph.AllocParameters<FDreamClampGroupCS::FParameters>();
        Params->NumLimits = Limits.Num();
        auto* Input = CreateStructuredBuffer(Graph, TEXT("Dcs.GroupLimits"), sizeof(FUintVector2),
            Limits.Num(), Limits.GetData(), Limits.Num() * sizeof(FUintVector2));
        Params->Limits = Graph.CreateSRV(Input);
        // An ordinary UAV orders the clamp after all disjoint kernel writes.
        Params->Counters = Graph.CreateUAV(Pair.Key);
        TShaderMapRef<FDreamClampGroupCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Dcs.ClampGroup"), Shader, Params,
            FIntVector(FMath::DivideAndRoundUp(Limits.Num(), 64), 1, 1));
    }
    bCombine = bCombine && GMaxRHIShaderPlatform == SP_PCD3D_SM6 && GRHIGlobals.MaxSimultaneousUAVs >= 13;
#if WITH_DEV_AUTOMATION_TESTS
    bCombine &= !FParse::Param(FCommandLine::Get(),TEXT("DcsNoMeshFusion"));
    if (DreamSubmitTrace::Queries) DreamSubmitTrace::Clamp += Pages.Num();
#endif
    for (int32 I=0;I<Meshes.Num();)
    {
        if (bCombine && GRHIGlobals.MaxSimultaneousUAVs>=16 && I+8<=Meshes.Num() &&
            PublishIndices(Graph,&Meshes[I])) I+=8;
        else if (bCombine && I+3<=Meshes.Num() && PublishThree(Graph,&Meshes[I])) I+=3;
        else Meshes[I++].Publish(Graph);
#if WITH_DEV_AUTOMATION_TESTS
        if (DreamSubmitTrace::Queries) ++DreamSubmitTrace::Pack;
#endif
    }
}
}
