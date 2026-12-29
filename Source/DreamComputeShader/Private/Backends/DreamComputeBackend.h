#pragma once

#include "DreamPipelineLanguage.h"
#include "CompushadyTypes.h"
#include "RHIResources.h"

namespace DreamGraph
{
constexpr int MaxBindings = 32;
struct FStage
{
    FComputeShaderRHIRef Shader;
    FCompushadyResourceBindings Reflection;
    FIntVector Threads = FIntVector(1, 1, 1);
    FString CompilationSignature;
    FUniformBufferLayoutRHIRef Layout;
    uint32 ConstantBytes = 0;
    bool bUsesGPUCount = false;
    int32 WrapSlot = INDEX_NONE;
    int32 ClampSlot = INDEX_NONE;
};
// Optional direct kernel. Each z slice gets its own constants and resource
// descriptors, so the user's shader still sees each buffer starting at zero.
struct FFusedKernel
{
    struct FBinding { FName Resource; int32 Slot; bool bWrite; };
    struct FLane { TArray<FBinding, TInlineAllocator<4>> Bindings; };
    TArray<FLane> Lanes;
    FComputeShaderRHIRef Shader;
    FUniformBufferLayoutRHIRef Layout;
    uint32 Words = 0;
};

TSharedPtr<const FFusedKernel> MakeFusedKernel(const FDreamPipelinePlan& Plan, const FDreamPassDecl& Pass,
                                              const FStage& Stage);
struct FHelpers
{
    FComputeShaderRHIRef Args, Clamp;
    FUniformBufferLayoutRHIRef Layout;
};


bool IsTexture(EDreamResourceKind Kind);
bool CreateHelpers(FHelpers& Out, FString& Error);
bool MakeStage(const FDreamPipelinePlan& Plan, const FDreamKernelDecl& K, bool bIndirect, bool bGroupCount,
               const FStage* Previous, FStage& Out, FString& Error);
}
