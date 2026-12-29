#include "Runtime/DreamPipelineGroup.h"
#include "GlobalShader.h"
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

void FGroupOutputs::Publish(FRDGBuilder& Graph)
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
    for (const auto& Write : Meshes) Write.Publish(Graph);
}
}
