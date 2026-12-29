#include "DreamPipelineGPU.h"
#include "DreamComputeCache.h"
#include "Runtime/DreamDataPages.h"
#include "Runtime/DreamPipelineGroup.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/DreamSubmitTrace.h"
#endif
#include "Misc/CommandLine.h"
#include "Scene/DreamTriangleMeshBuffers.h"

#include "Backends/DreamComputeBackend.h"
#include "Containers/Ticker.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Engine/VolumeTexture.h"
#include "Misc/Paths.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RHIStaticStates.h"
#include "RHIUniformBufferLayoutInitializer.h"
#include "TextureResource.h"

DEFINE_LOG_CATEGORY_STATIC(LogDreamPipelineGPU, Log, All);

namespace DreamGraph
{

BEGIN_SHADER_PARAMETER_STRUCT(FPassResources, )
SHADER_PARAMETER_RDG_BUFFER_SRV_ARRAY(StructuredBuffer<uint>, BufIn, [32])
SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, BufOut, [32])
SHADER_PARAMETER_RDG_TEXTURE_SRV_ARRAY(Texture2D<float4>, TexIn, [32])
SHADER_PARAMETER_RDG_TEXTURE_UAV_ARRAY(RWTexture2D<float4>, TexOut, [32])
RDG_BUFFER_ACCESS(Args, ERHIAccess::IndirectArgs)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FMakeArgsResources, )
SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Source)
SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, Args)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FClampResources, )
SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, Count)
END_SHADER_PARAMETER_STRUCT()

struct FWork
{
    int32 PassIndex = 0;
    FIntVector Origin = FIntVector::ZeroValue;
    FIntVector Extent = FIntVector(1, 1, 1);
    int32 RowPitch = 0;
    FName Counter;
    int32 Limit = 1;
    bool bResolveAssetExtent = false;
    FIntRect RequestedRect = FIntRect(0, 0, 0, 0);
    FIntPoint StaticRectBounds = FIntPoint::ZeroValue;
};

struct FAssetTexture
{
    FTextureResource* Resource;
    FTextureRHIRef Texture;
};
using FAssetTextures = TMap<FName, FAssetTexture>;

FString StageKey(FName Name, bool bIndirect, EDreamDomainKind Domain)
{
    return Name.ToString() + (Domain == EDreamDomainKind::Groups ? TEXT("/groups") : bIndirect ? TEXT("/count") : TEXT("/direct"));
}

EPixelFormat TextureFormat(const FString& Type)
{
    if (Type == TEXT("half")) return PF_R16F;
    if (Type == TEXT("half2")) return PF_G16R16F;
    if (Type == TEXT("half4")) return PF_FloatRGBA;
    if (Type == TEXT("float"))
        return PF_R32_FLOAT;
    if (Type == TEXT("float2"))
        return PF_G32R32F;
    if (Type == TEXT("float4"))
        return PF_A32B32G32R32F;
    if (Type == TEXT("uint"))
        return PF_R32_UINT;
    if (Type == TEXT("int"))
        return PF_R32_SINT;
    if (Type == TEXT("uint2"))
        return PF_R32G32_UINT;
    if (Type == TEXT("uint4"))
        return PF_R32G32B32A32_UINT;
    return PF_Unknown;
}

bool IsTexture(EDreamResourceKind Kind)
{
    return Kind == EDreamResourceKind::Texture2D || Kind == EDreamResourceKind::Texture3D ||
           Kind == EDreamResourceKind::Texture2DArray;
}

bool AssetTextureFormatMatches(EPixelFormat Format, const FString& ElementType)
{
    if (Format == PF_Unknown || Format >= PF_MAX || !GPixelFormats[Format].Supported ||
        !EnumHasAnyFlags(GPixelFormats[Format].Capabilities, EPixelFormatCapabilities::TextureLoad | EPixelFormatCapabilities::TextureSample))
        return false;
    if (ElementType.StartsWith(TEXT("float")))
        return !IsInteger(Format);
    return Format == TextureFormat(ElementType);
}

template <typename TTexture>
bool CaptureAssetTextures(const FDreamPipelinePlan& Plan, const TMap<FName, TTexture*>& Textures,
                          EDreamResourceKind Kind, FAssetTextures& Out, FString& Error)
{
    for (const auto& Pair : Textures)
    {
        const auto* R = Plan.FindResource(Pair.Key);
        auto* T = Pair.Value;
        if (!R || R->Kind != Kind || R->Life != EDreamResourceLife::Input || R->Size != FIntPoint::ZeroValue || !IsValid(T))
        {
            Error = TEXT("External asset texture requires a matching read-only input with size=external: ") + Pair.Key.ToString();
            return false;
        }
#if WITH_EDITOR
        if (T->IsCompiling())
        {
            Error = TEXT("External asset texture is still compiling: ") + Pair.Key.ToString();
            return false;
        }
#endif
        FTextureResource* Resource = T->GetResource();
        if (!Resource || T->IsCurrentlyVirtualTextured() || T->GetSizeX() <= 0 || T->GetSizeY() <= 0 ||
            !AssetTextureFormatMatches(T->GetPixelFormat(), R->ElementType))
        {
            Error = TEXT("External asset texture is missing a compatible shader resource: ") + Pair.Key.ToString();
            return false;
        }
        // Texture resource init/release commands are ordered with this submission on the render thread.
        Out.Add(Pair.Key, FAssetTexture{Resource, {}});
    }
    return true;
}

FUniformBufferRHIRef HelperCB(const FHelpers& Helpers, uint32 Limit, uint32 Threads, uint32 Base = 0)
{
    alignas(16) const uint32 Data[4] = {Limit, Threads, Base, 0};
    return RHICreateUniformBuffer(Data, Helpers.Layout, UniformBuffer_SingleFrame);
}

void MakeIndirectArgs(FRDGBuilder& Graph, FRDGBufferSRVRef Count, int32 Limit, int32 Threads, const FHelpers& Helpers,
                      FRDGBufferRef Args, uint32 Offset)
{
    auto* P = Graph.AllocParameters<FMakeArgsResources>();
    P->Source = Count;
    P->Args = Graph.CreateUAV(FRDGBufferUAVDesc(Args, PF_R32_UINT));
    auto CB = HelperCB(Helpers, Limit, Threads, Offset / sizeof(uint32));
    Graph.AddPass(RDG_EVENT_NAME("Dcs.BuildDispatchArgs"), P, ERDGPassFlags::Compute,
                  [P, CB, Shader = Helpers.Args](FRHIComputeCommandList& Cmd)
                  {
                      SetComputePipelineState(Cmd, Shader);
                      auto& B = Cmd.GetScratchShaderParameters();
                      B.SetShaderUniformBuffer(0, CB);
                      B.SetShaderResourceViewParameter(0, P->Source->GetRHI());
                      B.SetUAVParameter(0, P->Args->GetRHI());
                      Cmd.SetBatchedShaderParameters(Shader, B);
                      Cmd.DispatchComputeShader(1, 1, 1);
                  });
}

void ClampCount(FRDGBuilder& Graph, FRDGBufferRef Count, int32 Limit, const FHelpers& Helpers, FUnorderedAccessViewRHIRef View)
{
    auto* P = Graph.AllocParameters<FClampResources>();
    P->Count = Graph.CreateUAV(Count);
    auto CB = HelperCB(Helpers, Limit, 1);
    Graph.AddPass(RDG_EVENT_NAME("Dcs.ClampCount"), P, ERDGPassFlags::Compute,
                  [P, CB, View, Shader = Helpers.Clamp](FRHIComputeCommandList& Cmd)
                  {
                      SetComputePipelineState(Cmd, Shader);
                      auto& B = Cmd.GetScratchShaderParameters();
                      B.SetShaderUniformBuffer(0, CB);
                      auto* Whole = P->Count->GetRHI();
                      B.SetUAVParameter(0, View ? View.GetReference() : Whole);
                      Cmd.SetBatchedShaderParameters(Shader, B);
                      Cmd.DispatchComputeShader(1, 1, 1);
                  });
}
} // namespace DreamGraph

struct FDreamCompiledGraph
{
    FDreamPipelinePlan Plan;
    TMap<FString, DreamGraph::FStage> Stages;
    DreamGraph::FHelpers Helpers;
    int32 PersistentCounterCount = 0;
    // Game-thread cache. Prepared commands retain the immutable shader by value.
    mutable TMap<int32,TSharedPtr<const DreamGraph::FFusedKernel>> Variants;
};

struct FDreamCounterPage : FDreamDataPage {};

struct FDreamGraphStorage
{
    // Keep names stable through compatible reloads (declaration order is not part of LayoutHash).
    TDreamPageLease<FDreamCounterPage> Counters;
    uint32 CounterBase = 0;
    TMap<FName, uint32> CounterOffsets;
    TMap<FName, FUnorderedAccessViewRHIRef> CounterViews;
    TMap<FName, TRefCountPtr<FRDGPooledBuffer>> Buffers;
    TMap<FName, TRefCountPtr<IPooledRenderTarget>> Textures;
    TMap<FName, TSharedPtr<FDreamTriangleMeshBuffers, ESPMode::ThreadSafe>> Meshes;

    FRDGBufferRef RegisterCounters(FRHICommandListImmediate& Cmd, FRDGBuilder& Graph, const FDreamCompiledGraph& Program)
    {
        if (Counters.Page) return Graph.RegisterExternalBuffer(Counters.Page->Buffer);

        // Size classes keep every instance contiguous, including the singleton case.
        // Oversized instances have their own allocation. Temp counters stay invocation-local.
        const uint32 Bytes = Program.PersistentCounterCount * sizeof(uint32);
        const uint32 Stride = Bytes > FDreamDataPage::Bytes ? Bytes : FMath::RoundUpToPowerOfTwo(Bytes);
        CounterBase = Counters.Acquire(Stride) * Stride;
        auto& Page = Counters.Page->Buffer;
        const bool bNew = !Page;
        if (bNew)
            Page = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(4, FMath::Max(FDreamDataPage::Bytes, Stride) / 4),
                TEXT("Dcs.Counters"), ERDGPooledBufferAlignment::None);

        for (const auto& R : Program.Plan.Resources)
        {
            if (R.Kind != EDreamResourceKind::Counter || R.Life == EDreamResourceLife::Temp) continue;
            const uint32 Offset = CounterBase + CounterOffsets.Num() * sizeof(uint32);
            CounterOffsets.Add(R.Name, Offset);
            Buffers.Add(R.Name, Page);
            CounterViews.Add(R.Name, Cmd.CreateUnorderedAccessView(Page->GetRHI(),
                FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Structured)
                    .SetOffsetInBytes(Offset).SetNumElements(1)));
        }
        auto* Buffer = Graph.RegisterExternalBuffer(Page);
        if (bNew)
            AddClearUAVPass(Graph, Graph.CreateUAV(Buffer), 0u);
        else if (Counters.bReused)
        {
            // A full-page clear here would erase unrelated pipelines.
            TArray<uint32,TInlineAllocator<8>> Zeros;
            Zeros.SetNumZeroed(Program.PersistentCounterCount);
            auto* Src = CreateStructuredBuffer(Graph, TEXT("Dcs.ResetCounters"), 4, Zeros.Num(), Zeros.GetData(), Bytes);
            AddCopyBufferPass(Graph, Buffer, CounterBase, Src, 0, Bytes);
        }
        return Buffer;
    }
};

FDreamPipelineRenderState::FDreamPipelineRenderState() : Storage(MakeUnique<FDreamGraphStorage>())
{
}
FDreamPipelineRenderState::~FDreamPipelineRenderState() = default;
TSharedPtr<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe> FDreamPipelineRenderState::TriangleBuffers_RenderThread(
    FName Output,int32 VertexCapacity,int32 IndexCapacity)
{
    check(IsInRenderingThread());
    auto& Mesh=Storage->Meshes.FindOrAdd(Output);
    if (!Mesh || Mesh->VertexCapacity!=VertexCapacity || Mesh->IndexCapacity!=IndexCapacity)
    {
        Mesh=MakeShared<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe>();
        Mesh->Allocate(VertexCapacity,IndexCapacity);
    }
    return Mesh;
}
TRefCountPtr<FRDGPooledBuffer> FDreamPipelineRenderState::FindPooled_RenderThread(FName Name) const
{
    return Storage->Buffers.FindRef(Name);
}
uint32 FDreamPipelineRenderState::GetBufferOffset_RenderThread(FName Name) const
{
    return Storage->CounterOffsets.FindRef(Name);
}
FBufferRHIRef FDreamPipelineRenderState::FindBuffer_RenderThread(FName Name) const
{
    auto P = FindPooled_RenderThread(Name);
    return P ? P->GetRHI() : nullptr;
}
FShaderResourceViewRHIRef FDreamPipelineRenderState::FindSRV_RenderThread(FName Name) const
{
    auto P = FindPooled_RenderThread(Name);
    if (P)
        if (const uint32* Offset = Storage->CounterOffsets.Find(Name))
            return P->GetSRV(FRHICommandListExecutor::GetImmediateCommandList(), FRHIBufferSRVCreateInfo(*Offset, 1));
    return P ? P->GetSRV() : nullptr;
}
uint32 FDreamPipelineRenderState::GetCapacity_RenderThread(FName Name) const
{
    auto P = FindPooled_RenderThread(Name);
    if (Storage->CounterOffsets.Contains(Name)) return 1;
    return P ? P->Desc.NumElements : 0;
}
FDreamPipelineGPU::FDreamPipelineGPU() : State(MakeShared<FDreamPipelineRenderState, ESPMode::ThreadSafe>())
{
}
FDreamPipelineGPU FDreamPipelineGPU::CreateInstance() const
{
    check(IsInGameThread());
    FDreamPipelineGPU Instance;
    Instance.Program = Program;
    Instance.SharedSource = SharedSource;
    return Instance;
}
const FDreamPipelinePlan* FDreamPipelineGPU::GetPlan() const
{
    return Program ? &Program->Plan : nullptr;
}
bool FDreamPipelineGPU::AdoptProgram(const FDreamPipelineGPU& Other, FString& Error)
{
    check(IsInGameThread());
    Error.Reset();
    if (!Other.Program)
    {
        Error = TEXT("DCS6003: No program to adopt.");
        return false;
    }
    if (Program && Program->Plan.LayoutHash != Other.Program->Plan.LayoutHash)
    {
        Error = TEXT("DCS6001: Persistent state layout changed. Explicitly reset this graph instance to accept the new layout.");
        return false;
    }
    Program = Other.Program;
    SharedSource = Other.SharedSource;
    return true;
}

bool FDreamPipelineGPU::LoadSharedFile(const FString& File, FString& Error, int32 BatchSize, bool bReset)
{
    check(IsInGameThread());
    if (BatchSize < 1 || BatchSize > 2048)
    {
        Error = TEXT("DCS2002: batch must be in [1,2048]");
        return false;
    }
    auto Source = DreamCompute::FSourceProgram::Acquire(File,BatchSize);
    uint64 Revision = 0;
    const auto* Compiled = Source->Refresh(Revision,Error);
    if (!Compiled) return false;
    if (bReset) *this = Compiled->CreateInstance();
    else if (!AdoptProgram(*Compiled,Error)) return false;
    SharedSource = Source;
    return true;
}

bool FDreamPipelineGPU::LoadFile(const FString& File, FString& Error, bool bReset)
{
    check(IsInGameThread());
    FDreamPipelinePlan P;
    return DreamPipelineLanguage::CompileFile(File, P, Error) && LoadPlan(P, Error, bReset);
}
bool FDreamPipelineGPU::LoadPlan(const FDreamPipelinePlan& Plan, FString& Error, bool bReset)
{
    check(IsInGameThread());
    Error.Reset();
    if (Program && Program->Plan.ProgramHash == Plan.ProgramHash && !bReset)
        return true;
    const bool Incompatible = Program && Program->Plan.LayoutHash != Plan.LayoutHash;
    if (Incompatible && !bReset)
    {
        Error = TEXT("Persistent state layout changed. Explicitly reset this graph instance to accept the new layout.");
        return false;
    }
    auto New = MakeShared<FDreamCompiledGraph, ESPMode::ThreadSafe>();
    New->Plan = Plan;
    for (const auto& R : Plan.Resources)
    {
        if (R.Kind == EDreamResourceKind::Counter && R.Life != EDreamResourceLife::Temp)
            ++New->PersistentCounterCount;
        if (!DreamGraph::IsTexture(R.Kind)) continue;
        if (R.Kind == EDreamResourceKind::Texture2DArray &&
            (R.Layers < 1 || uint32(R.Layers) > GetMaxTextureArrayLayers() || R.Size.GetMin() < 1 ||
             uint32(R.Size.GetMax()) > GetMax2DTextureDimension()))
        {
            Error = TEXT("Texture array dimensions exceed the RHI limits: ") + R.Name.ToString();
            return false;
        }
        if (DreamGraph::TextureFormat(R.ElementType) == PF_Unknown)
        {
            Error = TEXT("Unsupported storage texture element type: ") + R.ElementType;
            return false;
        }
    }
    for (const auto& P : Plan.Passes)
    {
        const auto* R = Plan.FindResource(P.Domain.Source);
        const bool ByGroup = P.Domain.Kind == EDreamDomainKind::Groups;
        const bool Indirect = ByGroup || (P.Domain.Kind == EDreamDomainKind::Elements && R && R->Kind == EDreamResourceKind::Counter);
        const auto* K = Plan.FindKernel(P.Kernel);
        if (!K)
        {
            Error = TEXT("Missing kernel ") + P.Kernel.ToString();
            return false;
        }
        FString Key = DreamGraph::StageKey(P.Kernel, Indirect, P.Domain.Kind);
        if (!New->Stages.Contains(Key) &&
            !DreamGraph::MakeStage(Plan, *K, Indirect, ByGroup, Program ? Program->Stages.Find(Key) : nullptr, New->Stages.Add(Key),
                                   Error))
            return false;
    }
    if (Plan.Resources.ContainsByPredicate([](const auto& R) { return R.Kind == EDreamResourceKind::Counter; }))
    {
        if (Program && Program->Helpers.Args)
            New->Helpers = Program->Helpers;
        else if (!DreamGraph::CreateHelpers(New->Helpers, Error))
            return false;
    }
    if (Incompatible || bReset)
        State = MakeShared<FDreamPipelineRenderState, ESPMode::ThreadSafe>();
    Program = New;
    SharedSource.Reset();
    return true;
}
namespace DreamGraph
{
FIntPoint StaticTextureSize(const FDreamResourceDecl& R, const FDreamPipelineInvocation& In)
{
    if (auto* const* RT = In.ExternalTextures.Find(R.Name); RT && *RT)
        return FIntPoint((*RT)->SizeX, (*RT)->SizeY);
    return R.Size;
}

bool ClipWorkRect(FWork& W, const FIntRect& Rect, FIntPoint Bounds, const FDreamPassDomain& Domain, FString& Error)
{
    if (Bounds.X <= 0 || Bounds.Y <= 0 || int64(Bounds.X) * Bounds.Y > MAX_int32)
    {
        Error = TEXT("Rect requires a finite backing grid. Bind a texture or set RectGridSizes for ") + Domain.Source.ToString();
        return false;
    }
    W.RowPitch = Bounds.X;
    W.Origin.X = FMath::Clamp<int64>(int64(Rect.Min.X) - Domain.Expand, 0, Bounds.X);
    W.Origin.Y = FMath::Clamp<int64>(int64(Rect.Min.Y) - Domain.Expand, 0, Bounds.Y);
    W.Extent.X = FMath::Clamp<int64>(int64(Rect.Max.X) + Domain.Expand, 0, Bounds.X) - W.Origin.X;
    W.Extent.Y = FMath::Clamp<int64>(int64(Rect.Max.Y) + Domain.Expand, 0, Bounds.Y) - W.Origin.Y;
    return true;
}

bool HasWork(const FWork& W)
{
    return W.Extent.X > 0 && W.Extent.Y > 0 && W.Extent.Z > 0;
}

bool ValidateDispatch(const FDreamCompiledGraph& Graph, const FDreamPassDecl& Pass, FWork& W, FString& Error)
{
    const int64 Plane = int64(W.Extent.X) * W.Extent.Y;
    if (Plane > MAX_int32 || Plane * W.Extent.Z > MAX_int32)
    {
        Error = TEXT("Work domain too large: ") + Pass.Name.ToString();
        return false;
    }
    W.Limit = int32(Plane * W.Extent.Z);
    const auto& Stage = Graph.Stages.FindChecked(StageKey(Pass.Kernel, !W.Counter.IsNone(), Pass.Domain.Kind));
    const FIntVector Groups = Pass.Domain.Kind == EDreamDomainKind::Groups ? W.Extent : FComputeShaderUtils::GetGroupCount(W.Extent, Stage.Threads);
    if (Groups.X > GRHIMaxDispatchThreadGroupsPerDimension.X || Groups.Y > GRHIMaxDispatchThreadGroupsPerDimension.Y ||
        Groups.Z > GRHIMaxDispatchThreadGroupsPerDimension.Z)
    {
        Error = TEXT("Group count exceeds the RHI limit: ") + Pass.Name.ToString();
        return false;
    }
    return true;
}

bool ResolveAssetExtent(const FDreamCompiledGraph& Graph, const FAssetTextures& Assets, FWork& W, FString& Error)
{
    const auto& Pass = Graph.Plan.Passes[W.PassIndex];
    if (Pass.Domain.Kind == EDreamDomainKind::Elements)
    {
        const FIntPoint Size = Assets.FindChecked(Pass.Domain.Source).Texture->GetDesc().Extent;
        W.Extent = FIntVector(Size.X, Size.Y, 1);
    }
    else
    {
        FIntPoint Bounds = W.StaticRectBounds;
        for (const auto& Port : Graph.Plan.FindKernel(Pass.Kernel)->Ports)
        {
            if (Port.Kind != EDreamResourceKind::Texture2D)
                continue;
            if (const FAssetTexture* Asset = Assets.Find(Pass.Bindings.FindChecked(Port.Name)))
                Bounds = Bounds.ComponentMin(Asset->Texture->GetDesc().Extent);
        }
        if (!ClipWorkRect(W, W.RequestedRect, Bounds, Pass.Domain, Error))
            return false;
    }
    return !HasWork(W) || ValidateDispatch(Graph, Pass, W, Error);
}

bool SelectWork(const FDreamCompiledGraph& Graph, const FDreamPipelineInvocation& In, TArray<FWork>& Work, FString& Error)
{
    const auto& Plan = Graph.Plan;
    for (int32 I = 0; I < Plan.Passes.Num(); ++I)
    {
        const auto& P = Plan.Passes[I];
        if (P.Trigger != In.Trigger)
            continue;
        if (P.Watch.Num() && In.Changed.Num() &&
            !P.Watch.ContainsByPredicate([&](FName N) { return In.Changed.Contains(N); }))
            continue;
        FWork W;
        W.PassIndex = I;
        const auto& D = P.Domain;
        const auto* DomainResource = Plan.FindResource(D.Source);
        if (D.Kind == EDreamDomainKind::Fixed)
            W.Extent = D.Fixed;
        else if (D.Kind == EDreamDomainKind::Elements || D.Kind == EDreamDomainKind::Groups)
        {
            if (!DomainResource)
            {
                Error = TEXT("Unresolved elements resource: ") + D.Source.ToString();
                return false;
            }
            if (DomainResource->Kind == EDreamResourceKind::Counter)
            {
                const auto* Target = Plan.FindResource(DomainResource->CounterFor);
                if (!Target)
                {
                    Error = TEXT("Counter has no target capacity: ") + D.Source.ToString();
                    return false;
                }
                W.Counter = D.Source;
                W.Extent.X = Target->Capacity;
            }
            else if (DomainResource->Kind == EDreamResourceKind::Texture2DArray)
                W.Extent = FIntVector(DomainResource->Size.X, DomainResource->Size.Y, DomainResource->Layers);
            else if (DomainResource->Kind == EDreamResourceKind::Texture2D)
            {
                if (In.ExternalInputTextures.Contains(D.Source))
                    W.bResolveAssetExtent = true;
                else
                {
                    const auto Size = StaticTextureSize(*DomainResource, In);
                    W.Extent = FIntVector(Size.X, Size.Y, 1);
                }
            }
            else
                W.Extent.X = DomainResource->Capacity;
        }
        else if (D.Kind == EDreamDomainKind::Range)
        {
            const auto* Range = In.Spans.Find(D.Source);
            if (!Range)
            {
                Error = TEXT("Missing host range: ") + D.Source.ToString();
                return false;
            }
            if (Range->X < 0 || Range->Y < 0 || int64(Range->X) + Range->Y > MAX_int32)
            {
                Error = TEXT("Range bounds overflow: ") + D.Source.ToString();
                return false;
            }
            if (Range->Y == 0)
                continue;
            int64 Bound = MAX_int32;
            const auto* K = Plan.FindKernel(P.Kernel);
            for (const auto& Port : K->Ports)
            {
                if (Port.Kind != EDreamResourceKind::Buffer || Port.Access == EDreamPortAccess::Read ||
                    Port.Access == EDreamPortAccess::Param)
                    continue;
                const auto* Output = Plan.FindResource(P.Bindings.FindChecked(Port.Name));
                Bound = FMath::Min<int64>(Bound, Output->Capacity);
            }
            W.Origin.X = FMath::Max(0, Range->X - D.Expand);
            const int64 End = FMath::Min<int64>(Bound, int64(Range->X) + Range->Y + D.Expand);
            W.Extent.X = FMath::Max<int64>(0, End - W.Origin.X);
        }
        else if (D.Kind == EDreamDomainKind::Rect)
        {
            const auto* Rect = In.Rects.Find(D.Source);
            if (!Rect)
            {
                Error = TEXT("Missing host rectangle: ") + D.Source.ToString();
                return false;
            }
            if (Rect->Min.X >= Rect->Max.X || Rect->Min.Y >= Rect->Max.Y)
                continue;
            const auto* GridSize = In.RectGridSizes.Find(D.Source);
            FIntPoint Bound = GridSize ? *GridSize : FIntPoint(MAX_int32, MAX_int32);
            const auto* K = Plan.FindKernel(P.Kernel);
            for (const auto& Port : K->Ports)
            {
                if ((Port.Kind != EDreamResourceKind::Texture2D && Port.Kind != EDreamResourceKind::Texture2DArray) ||
                    Port.Access == EDreamPortAccess::Param)
                    continue;
                const auto* R = Plan.FindResource(P.Bindings.FindChecked(Port.Name));
                if (In.ExternalInputTextures.Contains(R->Name))
                    W.bResolveAssetExtent = true;
                else
                    Bound = Bound.ComponentMin(StaticTextureSize(*R, In));
            }
            if (W.bResolveAssetExtent)
            {
                W.RequestedRect = *Rect;
                W.StaticRectBounds = Bound;
            }
            else if (!ClipWorkRect(W, *Rect, Bound, D, Error))
                return false;
        }
        if (!W.bResolveAssetExtent && !HasWork(W))
            continue;
        if (!W.bResolveAssetExtent && !ValidateDispatch(Graph, P, W, Error))
            return false;
        Work.Add(W);
    }
    return true;
}

uint32 ScalarBits(const FString& Type, double Value)
{
    if (Type == TEXT("int"))
        return static_cast<uint32>(static_cast<int32>(Value));
    if (Type == TEXT("uint"))
        return static_cast<uint32>(Value);
    const float F = static_cast<float>(Value);
    uint32 Bits;
    FMemory::Memcpy(&Bits, &F, sizeof(Bits));
    return Bits;
}

// One scratch buffer per RDG batch. Each distinct geometry has its own command.
// A counter write only invalidates the commands derived from that counter.
struct FDispatchTable
{
    struct FEntry
    {
        FName Counter;
        int32 Width, Limit;
        bool bReady;
    };
    TArray<FEntry, TInlineAllocator<4>> Entries;
    FRDGBufferRef Buffer = nullptr;

    void Invalidate(FName Name)
    {
        for (auto& Entry : Entries)
            if (Entry.Counter == Name) Entry.bReady = false;
    }
};

struct FResources
{
    explicit FResources(const FDreamGraphStorage& InStorage) : Storage(InStorage) {}
    const FDreamGraphStorage& Storage;
    TMap<FName, FRDGBufferRef,TInlineSetAllocator<8>> Buf;
    FRDGBufferRef Counters = nullptr;
    FRDGBufferSRVRef Read(FRDGBuilder& Graph, FName Name, FRDGBufferRef Snapshot = nullptr) const
    {
        if (const auto* Offset = Storage.CounterOffsets.Find(Name))
            return Graph.CreateSRV(FRDGBufferSRVDesc(Snapshot ? Snapshot : Counters,
                Snapshot ? *Offset - Storage.CounterBase : *Offset, 1));
        return Graph.CreateSRV(Buf.FindChecked(Name));
    }
    TMap<FName, FRDGTextureRef> Tex;
};

void FillConstants(uint32* Data, const FDreamPipelinePlan& Plan, const FDreamPassDecl& Pass,
                   const FWork& Work, const TMap<FName, double>& Scalars)
{
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        Data[Axis] = Work.Origin[Axis];
        Data[4 + Axis] = Work.Extent[Axis];
    }
    Data[3] = Work.RowPitch ? Work.RowPitch : Work.Extent.X;
    Data[7] = Work.Limit;
    int32 Slot = 8;
    for (const auto& Port : Plan.FindKernel(Pass.Kernel)->Ports)
    {
        if (Port.Access != EDreamPortAccess::Param)
            continue;
        FName Param = Pass.Bindings.FindChecked(Port.Name);
        const double* Override = Scalars.Find(Param);
        Data[Slot] = ScalarBits(Port.ElementType, Override ? *Override : Plan.FindParam(Param)->DefaultValue);
        Slot += 4;
    }
}

FUniformBufferRHIRef BindConstants(const FDreamPipelinePlan& Plan, const FDreamPassDecl& Pass, const FWork& Work,
                                   const FStage& Stage, const TMap<FName, double>& Scalars)
{
    if (!Stage.Layout.IsValid())
        return {};
    TArray<uint32, TAlignedHeapAllocator<16>> Data;
    Data.SetNumZeroed(Stage.ConstantBytes / sizeof(uint32));
    FillConstants(Data.GetData(), Plan, Pass, Work, Scalars);
    return RHICreateUniformBuffer(Data.GetData(), Stage.Layout, UniformBuffer_SingleFrame);
}

BEGIN_SHADER_PARAMETER_STRUCT(FFusedParameters, )
SHADER_PARAMETER_RDG_BUFFER_SRV_ARRAY(StructuredBuffer<uint>, Inputs, [32])
SHADER_PARAMETER_RDG_BUFFER_UAV_ARRAY(RWStructuredBuffer<uint>, Outputs, [16])
END_SHADER_PARAMETER_STRUCT()

// All lanes in this dispatch run the same terminal pass. Hold ordinary RDG
// dependencies for each resource, even for counters whose RHI views are sliced.
struct FFusedDispatch
{
    const FFusedKernel* Kernel = nullptr;
    FFusedParameters* Params = nullptr;
    TArray<uint32,TAlignedHeapAllocator<16>> Constants;
    TStaticArray<FUnorderedAccessViewRHIRef,16> Views;
    FIntVector Groups = FIntVector::ZeroValue;
    int32 Lane = 0;

    void Add(FRDGBuilder& Graph, FResources& Resources, const FDreamCompiledGraph& Program,
             const FWork& W, const TMap<FName,double>& Scalars, FGroupOutputs& Group)
    {
        const auto& Pass = Program.Plan.Passes[W.PassIndex];
        if (!Lane)
        {
            Params = Graph.AllocParameters<FFusedParameters>();
            for (int32 I=0;I<32;++I) Params->Inputs[I]=nullptr;
            for (int32 I=0;I<16;++I) Params->Outputs[I]=nullptr;
            Constants.SetNumZeroed(Kernel->Words * Kernel->Lanes.Num());
            const auto& K = *Program.Plan.FindKernel(Pass.Kernel);
            Groups = FComputeShaderUtils::GetGroupCount(W.Extent, K.Threads);
            Groups.Z = Kernel->Lanes.Num();
        }
        FillConstants(Constants.GetData()+Lane*Kernel->Words,Program.Plan,Pass,W,Scalars);
        for (const auto& Port : Kernel->Lanes[Lane].Bindings)
        {
            if (!Port.bWrite)
            {
                Params->Inputs[Port.Slot] = Resources.Read(Graph, Port.Resource);
                continue;
            }
            if (const auto* View = Resources.Storage.CounterViews.Find(Port.Resource))
            {
                Views[Port.Slot] = *View;
                Params->Outputs[Port.Slot] = Group.Writer(Graph, Resources.Counters);
                const auto* R = Program.Plan.FindResource(Port.Resource);
                Group.AddLimit(Resources.Counters, Resources.Storage.CounterOffsets.FindChecked(Port.Resource),
                    Program.Plan.FindResource(R->CounterFor)->Capacity);
            }
            else Params->Outputs[Port.Slot] = Graph.CreateUAV(Resources.Buf.FindChecked(Port.Resource));
        }
        if (++Lane < Kernel->Lanes.Num()) return;
#if WITH_DEV_AUTOMATION_TESTS
        if (DreamSubmitTrace::Queries) ++DreamSubmitTrace::Fused;
#endif
        auto CB = RHICreateUniformBuffer(Constants.GetData(),Kernel->Layout,UniformBuffer_SingleFrame);
        Graph.AddPass(RDG_EVENT_NAME("Dcs.Fused.%s x%d", *Pass.Name.ToString(), Lane),Params,ERDGPassFlags::Compute,
            [P=Params, CB, Shader=Kernel->Shader, CounterViews=MoveTemp(Views), Size=Groups](FRHIComputeCommandList& Cmd)
            {
                SetComputePipelineState(Cmd,Shader);
                auto& B=Cmd.GetScratchShaderParameters();
                B.SetShaderUniformBuffer(0,CB);
                for (int32 I=0;I<32;++I)
                    if (auto* V=P->Inputs[I]) B.SetShaderResourceViewParameter(I,V->GetRHI());
                for (int32 I=0;I<16;++I)
                    if (auto* V=P->Outputs[I])
                    {
                        auto* Whole=V->GetRHI();
                        B.SetUAVParameter(I,CounterViews[I] ? CounterViews[I].GetReference() : Whole);
                    }
                Cmd.SetBatchedShaderParameters(Shader,B);
                Cmd.DispatchComputeShader(Size.X,Size.Y,Size.Z);
            });
    }
};

void RunStage(FRDGBuilder& Graph, FResources& Resources, FDispatchTable& Dispatch, const FDreamCompiledGraph& Program, const FWork& W,
              const TMap<FName, double>& Scalars, FGroupOutputs* Final)
{
    const auto& Pass = Program.Plan.Passes[W.PassIndex];
    const auto& Stage = Program.Stages.FindChecked(StageKey(Pass.Kernel, !W.Counter.IsNone(), Pass.Domain.Kind));
#if WITH_DEV_AUTOMATION_TESTS
    if (DreamSubmitTrace::Queries) ++DreamSubmitTrace::Single;
#endif
    auto* Params = Graph.AllocParameters<FPassResources>();
    for (int32 S = 0; S < MaxBindings; ++S)
    {
        Params->BufIn[S] = nullptr;
        Params->TexIn[S] = nullptr;
        Params->BufOut[S] = nullptr;
        Params->TexOut[S] = nullptr;
    }
    auto ReadName = [&](const auto& S)
    {
        return S.Name == TEXT("DcsActiveCounter") ? W.Counter : Pass.Bindings.FindChecked(FName(S.Name));
    };
    // SRV and UAV states are exclusive for the entire resource. Snapshot only for a stage
    // that reads one packed counter while writing another, before any writes in that stage.
    FRDGBufferRef Snapshot = nullptr;
    if (Resources.Counters && Stage.Reflection.UAVs.ContainsByPredicate([&](const auto& S)
        { return Resources.Storage.CounterOffsets.Contains(Pass.Bindings.FindChecked(FName(S.Name))); }) &&
        Stage.Reflection.SRVs.ContainsByPredicate([&](const auto& S)
        { return Resources.Storage.CounterOffsets.Contains(ReadName(S)); }))
    {
        Snapshot = Graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, Program.PersistentCounterCount),
            TEXT("Dcs.CounterSnapshot"));
        AddCopyBufferPass(Graph, Snapshot, 0, Resources.Counters, Resources.Storage.CounterBase, Snapshot->Desc.GetSize());
    }
    for (const auto& S : Stage.Reflection.SRVs)
    {
        const FName Resource = ReadName(S);
        if (auto* Tex = Resources.Tex.Find(Resource))
            Params->TexIn[S.SlotIndex] = Graph.CreateSRV(FRDGTextureSRVDesc::Create(*Tex));
        else
            Params->BufIn[S.SlotIndex] = Resources.Read(Graph, Resource, Snapshot);
    }
    // RDG tracks the full UAV. Bind a one-element RHI view so [0], atomics and
    // GetDimensions retain the same ABI for both external and inline kernels.
    TArray<TPair<int32, FUnorderedAccessViewRHIRef>, TInlineAllocator<2>> CounterViews;
    TArray<const FDreamResourceDecl*> ClampAfter;
    for (const auto& S : Stage.Reflection.UAVs)
    {
        const FName Resource = Pass.Bindings.FindChecked(FName(S.Name));
        if (auto* Tex = Resources.Tex.Find(Resource))
            Params->TexOut[S.SlotIndex] = Graph.CreateUAV(*Tex);
        else
        {
            const auto* View = Resources.Storage.CounterViews.Find(Resource);
            Params->BufOut[S.SlotIndex] = (Final && View) ? Final->Writer(Graph, Resources.Counters)
                : Graph.CreateUAV(Resources.Buf.FindChecked(Resource));
            if (View) CounterViews.Emplace(S.SlotIndex, *View);
            const auto* R = Program.Plan.FindResource(Resource);
            if (R->Kind == EDreamResourceKind::Counter && !R->CounterFor.IsNone())
                ClampAfter.AddUnique(R);
        }
    }
    FRDGBufferRef Args = nullptr;
    uint32 DispatchOffset = 0;
    if (!W.Counter.IsNone())
    {
        const int32 Width = Pass.Domain.Kind == EDreamDomainKind::Groups ? 1 : Stage.Threads.X;
        if (!Dispatch.Buffer)
        {
            // Each pass names one counter and fixes its width and capacity at compile time.
            Dispatch.Buffer = Graph.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(
                Program.Plan.Passes.Num()), TEXT("Dcs.DispatchArgs"));
        }
        int32 Slot = Dispatch.Entries.IndexOfByPredicate([&](const auto& E)
        {
            return E.Counter == W.Counter && E.Width == Width && E.Limit == W.Limit;
        });
        if (Slot == INDEX_NONE)
            Slot = Dispatch.Entries.Add({W.Counter, Width, W.Limit, false});
        Args = Dispatch.Buffer;
        DispatchOffset = Slot * sizeof(FRHIDispatchIndirectParameters);
        if (!Dispatch.Entries[Slot].bReady)
        {
            MakeIndirectArgs(Graph, Resources.Read(Graph, W.Counter), W.Limit, Width, Program.Helpers, Args, DispatchOffset);
            Dispatch.Entries[Slot].bReady = true;
        }
    }
    Params->Args = Args;
    auto CB = BindConstants(Program.Plan, Pass, W, Stage, Scalars);
    const FIntVector Groups = FComputeShaderUtils::GetGroupCount(W.Extent, Stage.Threads);
    Graph.AddPass(
        RDG_EVENT_NAME("Dcs.%s", *Pass.Name.ToString()), Params, ERDGPassFlags::Compute,
        [Params, CB, Shader = Stage.Shader, Groups, Args, DispatchOffset, CounterViews = MoveTemp(CounterViews),
         CBSlot = Stage.Reflection.CBVs.Num() ? Stage.Reflection.CBVs[0].SlotIndex : INDEX_NONE,
         WrapSlot = Stage.WrapSlot, ClampSlot = Stage.ClampSlot](FRHIComputeCommandList& Cmd)
        {
            SetComputePipelineState(Cmd, Shader);
            auto& B = Cmd.GetScratchShaderParameters();
            if (CBSlot != INDEX_NONE)
                B.SetShaderUniformBuffer(CBSlot, CB);
            if (WrapSlot != INDEX_NONE)
                B.SetShaderSampler(WrapSlot, TStaticSamplerState<SF_Trilinear, AM_Wrap, AM_Wrap, AM_Wrap>::GetRHI());
            if (ClampSlot != INDEX_NONE)
                B.SetShaderSampler(ClampSlot, TStaticSamplerState<SF_Trilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI());
            for (int32 S = 0; S < MaxBindings; ++S)
            {
                if (auto* V = Params->BufIn[S])
                    B.SetShaderResourceViewParameter(S, V->GetRHI());
                if (auto* V = Params->TexIn[S])
                    B.SetShaderResourceViewParameter(S, V->GetRHI());
                if (auto* V = Params->BufOut[S])
                {
                    auto* Whole = V->GetRHI();
                    const auto* View = CounterViews.FindByPredicate([S](const auto& Item) { return Item.Key == S; });
                    B.SetUAVParameter(S, View ? View->Value.GetReference() : Whole);
                }
                if (auto* V = Params->TexOut[S])
                    B.SetUAVParameter(S, V->GetRHI());
            }
            Cmd.SetBatchedShaderParameters(Shader, B);
            if (Args)
                Cmd.DispatchIndirectComputeShader(Args->GetIndirectRHICallBuffer(), DispatchOffset);
            else
                Cmd.DispatchComputeShader(Groups.X, Groups.Y, Groups.Z);
        });
    for (const auto* R : ClampAfter)
    {
        Dispatch.Invalidate(R->Name);
        const int32 Limit = Program.Plan.FindResource(R->CounterFor)->Capacity;
        const uint32* Offset = Resources.Storage.CounterOffsets.Find(R->Name);
        if (Final && Offset)
            Final->AddLimit(Resources.Counters, *Offset, Limit);
        else
            ClampCount(Graph, Resources.Buf.FindChecked(R->Name), Limit, Program.Helpers,
                       Resources.Storage.CounterViews.FindRef(R->Name));
    }
}
} // namespace DreamGraph

// The game thread owns Pending and callback dispatch. The render thread owns the staging buffers.
struct FDreamGraphEventRequest
{
    FDreamPipelineEvents Result;
    FDreamPipelineEventCallback OnReady;
    FName Buffer, Counter;
    int32 Limit = 0;
    uint32 TransferBytes = 0;
    TUniquePtr<FRHIGPUBufferReadback> CountStaging, RecordsStaging;
    TAtomic<bool> bReady{false};

    void Enqueue(FRDGBuilder& Graph, DreamGraph::FResources& Resources)
    {
        CountStaging = MakeUnique<FRHIGPUBufferReadback>(TEXT("Dcs.EventCount"));
        RecordsStaging = MakeUnique<FRHIGPUBufferReadback>(TEXT("Dcs.EventRecords"));
        DreamGraph::ReadSlice(Graph, *CountStaging, Resources.Buf.FindChecked(Counter),
                              Resources.Storage.CounterOffsets.FindRef(Counter), sizeof(uint32));
        AddEnqueueCopyPass(Graph, RecordsStaging.Get(), Resources.Buf.FindChecked(Buffer), TransferBytes);
    }

    void Poll_RenderThread()
    {
        if (bReady.Load())
            return;
        if (!CountStaging || !RecordsStaging)
        {
            Result.Error = TEXT("GPU event copy could not be submitted");
            bReady.Store(true);
            return;
        }
        if (!CountStaging->IsReady() || !RecordsStaging->IsReady())
            return;
        if (const void* CountData = CountStaging->Lock(sizeof(uint32)))
        {
            FMemory::Memcpy(&Result.AvailableCount, CountData, sizeof(uint32));
            CountStaging->Unlock();
            Result.Count = int32(FMath::Min(Result.AvailableCount, uint32(Limit)));
            if (Result.Count > 0)
            {
                const int32 NumBytes = Result.Count * Result.Stride;
                if (const void* Source = RecordsStaging->Lock(NumBytes))
                {
                    Result.Bytes.Append(static_cast<const uint8*>(Source), NumBytes);
                    RecordsStaging->Unlock();
                }
                else
                {
                    Result.Count = 0;
                    Result.Error = TEXT("Could not map the event records");
                }
            }
        }
        else
            Result.Error = TEXT("Could not map the event count");
        CountStaging.Reset();
        RecordsStaging.Reset();
        bReady.Store(true);
    }
};
using FDreamGraphEventRef = TSharedPtr<FDreamGraphEventRequest, ESPMode::ThreadSafe>;

struct FDreamGraphEventQueue : TSharedFromThis<FDreamGraphEventQueue, ESPMode::ThreadSafe>
{
    static constexpr int32 MaxPending = 128;
    static constexpr uint64 MaxPendingBytes = 64ull * 1024 * 1024;
    TArray<FDreamGraphEventRef> Pending;
    uint64 PendingBytes = 0;
    bool bTickerActive = false;
    TAtomic<bool> bPollQueued{false};

    void Add_GameThread(TArray<FDreamGraphEventRef>&& Requests)
    {
        for (const auto& R : Requests)
            PendingBytes += R->TransferBytes + sizeof(uint32);
        Pending.Append(MoveTemp(Requests));
        if (bTickerActive || Pending.IsEmpty())
            return;
        bTickerActive = true;
        FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
            [Self = AsShared()](float)
            {
                // Remove from the queue before calling user code; a callback may submit again or release its owner.
                while (!Self->Pending.IsEmpty() && Self->Pending[0]->bReady.Load())
                {
                    auto Head = Self->Pending[0];
                    Self->Pending.RemoveAt(0, 1, EAllowShrinking::No);
                    Self->PendingBytes -= Head->TransferBytes + sizeof(uint32);
                    Head->OnReady(MoveTemp(Head->Result));
                }
                if (Self->Pending.IsEmpty())
                {
                    Self->bTickerActive = false;
                    return false;
                }
                if (!Self->bPollQueued.Exchange(true))
                {
                    ENQUEUE_RENDER_COMMAND(DcsPollEvents)(
                        [Self, Work = Self->Pending](FRHICommandListImmediate&)
                        {
                            for (const auto& Request : Work)
                                Request->Poll_RenderThread();
                            Self->bPollQueued.Store(false);
                        });
                }
                return true;
            }));
    }
};

// The render command owns all inputs. No pipeline object or game-thread
// container needs to survive submission, and each job has its own dispatch cache.
struct FDreamPipelineGPU::FPrepared
{
    TSharedPtr<const FDreamCompiledGraph, ESPMode::ThreadSafe> P;
    TSharedPtr<FDreamPipelineRenderState, ESPMode::ThreadSafe> StateRef;
    struct FSubmission
    {
        TMap<FName, FTextureRenderTargetResource*> External;
        DreamGraph::FAssetTextures AssetTextures;
        TMap<FName, double> Scalars;
        TArray<FDreamPipelineUpload> Uploads;
        TArray<DreamGraph::FWork> Work;
        TArray<FDreamGraphEventRef> Events;
    };
    TArray<FSubmission> Batch;
    TArray<FDreamGraphEventRef> Requests;

    TSharedPtr<const DreamGraph::FFusedKernel> Fusion;
    void Append(FRHICommandListImmediate& Cmd, FRDGBuilder& Graph, DreamGraph::FGroupOutputs* Group = nullptr,
                DreamGraph::FFusedDispatch* Combined = nullptr);

    int32 Candidate() const
    {
        const auto& Item=Batch[0];
        if (Item.Work.IsEmpty() || !Item.External.IsEmpty() || !Item.AssetTextures.IsEmpty() || !Item.Events.IsEmpty())
            return INDEX_NONE;
        const auto& W=Item.Work.Last();
        if (!W.Counter.IsNone() || W.Extent.Z!=1) return INDEX_NONE;
        return W.PassIndex;
    }

    static void FindRuns(TArray<FPrepared>& Jobs)
    {
        if (GDynamicRHI->GetInterfaceType()!=ERHIInterfaceType::D3D12) return;
        for (int32 Begin=0;Begin<Jobs.Num();)
        {
            auto& Job=Jobs[Begin];
            const int32 Index=Job.Candidate();
            if (Index==INDEX_NONE) {++Begin;continue;}
            int32 End=Begin+1;
            while (End<Jobs.Num() && Jobs[End].P==Job.P && Jobs[End].Candidate()==Index &&
                   Jobs[End].Batch[0].Work.Last().Extent==Job.Batch[0].Work.Last().Extent) ++End;
            if (End-Begin>=2)
            {
                auto& Cache=Job.P->Variants;
                if (!Cache.Contains(Index))
                {
                    const auto& Pass=Job.P->Plan.Passes[Index];
                    const auto& Stage=Job.P->Stages.FindChecked(DreamGraph::StageKey(Pass.Kernel,false,Pass.Domain.Kind));
                    Cache.Add(Index,DreamGraph::MakeFusedKernel(Job.P->Plan,Pass,Stage));
                }
                const auto& Variant=Cache.FindChecked(Index);
                if (Variant && End-Begin>=Variant->Lanes.Num())
                    for (int32 I=Begin;I<End;++I) Jobs[I].Fusion=Variant;
            }
            Begin=End;
        }
    }
};

bool FDreamPipelineGPU::Execute(const FDreamPipelineInvocation& In, FString& Error)
{
    TArray<FDreamPipelineInvocation> Batch;
    Batch.Add(In);
    return ExecuteBatch(MoveTemp(Batch), Error);
}

bool FDreamPipelineGPU::ExecuteBatch(TArray<FDreamPipelineInvocation> Invocations, FString& Error)
{
    check(IsInGameThread());
    Error.Reset();
    FPrepared Job;
    if (!Prepare(Invocations, Job, Error)) return false;
    if (Job.Batch.IsEmpty()) return true;
    Accept(Job);
    ENQUEUE_RENDER_COMMAND(DcsExecute)([Job = MoveTemp(Job)](FRHICommandListImmediate& Cmd) mutable
    {
        FRDGBuilder Graph(Cmd);
#if WITH_DEV_AUTOMATION_TESTS
        DreamSubmitTrace::Stamp(Graph);
#endif
        Job.Append(Cmd, Graph);
#if WITH_DEV_AUTOMATION_TESTS
        DreamSubmitTrace::Stamp(Graph);
#endif
        Graph.Execute();
    });
    return true;
}

bool FDreamPipelineGPU::ExecuteTogether(TArray<FDreamPipelineCall> Calls, FString& Error)
{
    check(IsInGameThread());
    Error.Reset();
    if (Calls.IsEmpty()) return true;
    TSet<const FDreamPipelineRenderState*> Seen;
    Seen.Reserve(Calls.Num());
    TArray<FPrepared> Jobs;
    Jobs.Reserve(Calls.Num());
    for (int32 I = 0; I < Calls.Num(); ++I)
    {
        auto& Call = Calls[I];
        auto* Owner = Call.Pipeline;
        bool bDuplicate = false;
        if (Owner && Owner->State) Seen.Add(Owner->State.Get(), &bDuplicate);
        if (!Owner || !Owner->State || bDuplicate)
        {
            Error = FString::Printf(TEXT("ExecuteTogether[%d] requires a distinct, valid pipeline instance"), I);
            return false;
        }
        if (!Owner->Prepare(MakeArrayView(&Call.Invocation, 1), Jobs.AddDefaulted_GetRef(), Error))
        {
            Error = FString::Printf(TEXT("ExecuteTogether[%d]: %s"), I, *Error);
            return false;
        }
    }
    // A rejected call must not consume event capacity, publish a partial mesh,
    // or replace any participant's last successful submission.
    bool bCombine=true;
#if WITH_DEV_AUTOMATION_TESTS
    bCombine=!DreamSubmitTrace::bControl && !FParse::Param(FCommandLine::Get(),TEXT("DcsNoFusion"));
#endif
    if (bCombine) FPrepared::FindRuns(Jobs);
    for (int32 I = 0; I < Calls.Num(); ++I) Calls[I].Pipeline->Accept(Jobs[I]);

    ENQUEUE_RENDER_COMMAND(DcsExecuteTogether)([Jobs = MoveTemp(Jobs), bCombine](FRHICommandListImmediate& Cmd) mutable
    {
        // Bound graph handles and concurrent scratch allocations. A large job
        // runs alone. The next graph starts only after the previous one is submitted.
        int32 MaxJobs = 256;
#if WITH_DEV_AUTOMATION_TESTS
        FParse::Value(FCommandLine::Get(), TEXT("DcsJobsPerGraph="), MaxJobs);
        MaxJobs = FMath::Clamp(MaxJobs, 1, 256);
#endif
        constexpr int64 ScratchBudget = 64LL * 1024 * 1024;
        constexpr int64 GraphBudget = 8192;
        int32 First = 0;
        while (First < Jobs.Num())
        {
            int32 End = First;
            int64 Scratch = 0, Weight = 0;
            do
            {
                const auto& Job = Jobs[End];
                const auto& Item = Job.Batch[0];
                const auto& Plan = Job.P->Plan;
                int64 Bytes = 0;
                for (const auto& R : Plan.Resources)
                    if (R.Life == EDreamResourceLife::Temp)
                        Bytes += DreamGraph::IsTexture(R.Kind)
                            ? int64(R.Size.X) * R.Size.Y * FMath::Max(1,R.Layers) * 16
                            : Align(int64(R.Stride) * R.Capacity, int64(65536));
                for (const auto& Upload : Item.Uploads) Bytes += Upload.Bytes.Num();
                const int64 Units = Plan.Resources.Num() + Item.Work.Num() * 8LL +
                    Item.Uploads.Num() + Plan.TriangleMeshOutputs.Num() * 8LL;
                if (End > First && (Scratch + Bytes > ScratchBudget || Weight + Units > GraphBudget)) break;
                Scratch += Bytes;
                Weight += Units;
                ++End;
            } while (End < Jobs.Num() && End - First < MaxJobs);

            FRDGBuilder Graph(Cmd);
#if WITH_DEV_AUTOMATION_TESTS
            DreamSubmitTrace::Stamp(Graph);
#endif
            DreamGraph::FGroupOutputs Outputs;
            auto* Group = End - First > 1 ? &Outputs : nullptr;
            while (First < End)
            {
                const auto* Kernel=Jobs[First].Fusion.Get();
                const int32 Width=Kernel ? Kernel->Lanes.Num() : 0;
                // A cap or scratch budget may split a game-thread run. Never
                // dispatch a partial slice or pad it with another owner's UAV.
                if (Width && First+Width<=End &&
                    !MakeArrayView(Jobs).Slice(First,Width).ContainsByPredicate([&](const FPrepared& Item)
                    {
                        return Item.Fusion.Get()!=Kernel ||
                            Item.Batch[0].Work.Last().Extent!=Jobs[First].Batch[0].Work.Last().Extent;
                    }))
                {
                    DreamGraph::FFusedDispatch Combined;
                    Combined.Kernel=Kernel;
                    for (int32 I=0;I<Width;++I) Jobs[First++].Append(Cmd, Graph, Group, &Combined);
                }
                else Jobs[First++].Append(Cmd, Graph, Group);
            }
            Outputs.Publish(Graph,bCombine);
#if WITH_DEV_AUTOMATION_TESTS
            DreamSubmitTrace::Stamp(Graph);
#endif
            Graph.Execute();
        }
    });
    return true;
}

bool FDreamPipelineGPU::Prepare(TArrayView<FDreamPipelineInvocation> Invocations, FPrepared& Output, FString& Error) const
{
    if (!Program)
    {
        Error = TEXT("No compiled graph");
        return false;
    }
    Output.P = Program;
    Output.StateRef = State;
    const auto& Plan = Program->Plan;
    auto& Batch = Output.Batch;
    auto& Requests = Output.Requests;
    uint64 BacklogBytes = EventQueue ? EventQueue->PendingBytes : 0;
    const int32 BacklogCount = EventQueue ? EventQueue->Pending.Num() : 0;
    Batch.Reserve(Invocations.Num());
    for (FDreamPipelineInvocation& In : Invocations)
    {
        for (const auto& Scalar : In.Scalars)
        {
            const auto* P = Plan.FindParam(Scalar.Key);
            if (!P || !FMath::IsFinite(Scalar.Value) ||
                (P->Type != TEXT("float") && Scalar.Value != FMath::FloorToDouble(Scalar.Value)) ||
                (P->Type == TEXT("uint") && (Scalar.Value < 0 || Scalar.Value > MAX_uint32)) ||
                (P->Type == TEXT("int") && (Scalar.Value < MIN_int32 || Scalar.Value > MAX_int32)) ||
                (P->Type == TEXT("float") && FMath::Abs(Scalar.Value) > MAX_flt))
            {
                Error = TEXT("Invalid parameter ") + Scalar.Key.ToString();
                return false;
            }
        }
        TMap<FName, FTextureRenderTargetResource*> External;
        for (auto& Pair : In.ExternalTextures)
        {
            const auto* R = Plan.FindResource(Pair.Key);
            auto* T = Pair.Value;
            if (!R || R->Kind != EDreamResourceKind::Texture2D || !IsValid(T) || T->SizeX <= 0 || T->SizeY <= 0 ||
                !T->GameThread_GetRenderTargetResource() || T->GetFormat() != DreamGraph::TextureFormat(R->ElementType) ||
                (!T->bCanCreateUAV && R->Life != EDreamResourceLife::Input) ||
                (R->Size.X > 0 && R->Size != FIntPoint(T->SizeX, T->SizeY)))
            {
                Error = TEXT("External texture format, size or access mismatch: ") + Pair.Key.ToString();
                return false;
            }
            External.Add(Pair.Key, T->GameThread_GetRenderTargetResource());
        }
        for (const auto& Pair : In.ExternalTextureArrays)
        {
            const auto* R = Plan.FindResource(Pair.Key);
            auto* T = Pair.Value;
            if (!R || R->Kind != EDreamResourceKind::Texture2DArray || !IsValid(T) ||
                !T->GameThread_GetRenderTargetResource() ||
                static_cast<UTextureRenderTarget*>(T)->GetFormat() != DreamGraph::TextureFormat(R->ElementType) ||
                (!T->bCanCreateUAV && R->Life != EDreamResourceLife::Input) ||
                R->Size != FIntPoint(T->SizeX, T->SizeY) || R->Layers != T->Slices)
            {
                Error = TEXT("External texture array format, size, slice count or access mismatch: ") + Pair.Key.ToString();
                return false;
            }
            External.Add(Pair.Key, T->GameThread_GetRenderTargetResource());
        }
        DreamGraph::FAssetTextures AssetTextures;
        if (!DreamGraph::CaptureAssetTextures(Plan, In.ExternalInputTextures, EDreamResourceKind::Texture2D, AssetTextures, Error) ||
            !DreamGraph::CaptureAssetTextures(Plan, In.ExternalVolumeTextures, EDreamResourceKind::Texture3D, AssetTextures, Error))
            return false;
        for (const auto& Pair : AssetTextures)
            if (External.Contains(Pair.Key))
            {
                Error = TEXT("External texture has both asset and render target bindings: ") + Pair.Key.ToString();
                return false;
            }
        for (const auto& R : Plan.Resources)
            if (DreamGraph::IsTexture(R.Kind) && R.Size.X == 0 && !External.Contains(R.Name) && !AssetTextures.Contains(R.Name))
            {
                Error = TEXT("Missing external texture: ") + R.Name.ToString();
                return false;
            }
        for (auto& U : In.Uploads)
        {
            const auto* R = Plan.FindResource(U.Name);
            if (!R || DreamGraph::IsTexture(R->Kind) || U.FirstElement < 0 || R->Stride <= 0 ||
                U.Bytes.Num() % R->Stride != 0 || int64(U.FirstElement) + U.Bytes.Num() / R->Stride > R->Capacity)
            {
                Error = TEXT("Invalid buffer upload: ") + U.Name.ToString();
                return false;
            }
            if (U.Bytes.Num() && R->Kind == EDreamResourceKind::Counter && !R->CounterFor.IsNone())
            {
                uint32 Count;
                FMemory::Memcpy(&Count, U.Bytes.GetData(), sizeof(Count));
                Count = FMath::Min(Count, uint32(Plan.FindResource(R->CounterFor)->Capacity));
                FMemory::Memcpy(U.Bytes.GetData(), &Count, sizeof(Count));
            }
        }
        TArray<DreamGraph::FWork> Work;
        if (!DreamGraph::SelectWork(*Program, In, Work, Error))
            return false;

        TArray<FDreamGraphEventRef> Events;
        if (!In.Events.IsEmpty())
        {
            for (const auto& Decl : Plan.EventOutputs)
            {
                FDreamPipelineEventCallback* Callback = In.Events.Find(Decl.Name);
                if (!Callback)
                    continue;
                if (!*Callback)
                {
                    Error = TEXT("Empty CPU event callback: ") + Decl.Name.ToString();
                    return false;
                }
                const auto* Buffer = Plan.FindResource(Decl.Buffer);
                const uint64 Bytes = uint64(Decl.Limit) * Buffer->Stride;
                BacklogBytes += Bytes + sizeof(uint32);
                if (BacklogCount + Requests.Num() >= FDreamGraphEventQueue::MaxPending ||
                    BacklogBytes > FDreamGraphEventQueue::MaxPendingBytes)
                {
                    Error = TEXT("CPU event readback queue is full (128 requests / 64 MiB); retry after delivery");
                    return false;
                }
                auto Request = MakeShared<FDreamGraphEventRequest, ESPMode::ThreadSafe>();
                Request->Result.Name = Decl.Name;
                Request->Result.Stride = Buffer->Stride;
                Request->Buffer = Decl.Buffer;
                Request->Counter = Decl.Count;
                Request->Limit = Decl.Limit;
                Request->TransferBytes = uint32(Bytes);
                Request->OnReady = MoveTemp(*Callback);
                Events.Add(Request);
                Requests.Add(Request);
            }
            if (Events.Num() != In.Events.Num())
            {
                Error = TEXT("Invocation requested an undeclared event output");
                return false;
            }
        }
        Batch.Add({MoveTemp(External), MoveTemp(AssetTextures), MoveTemp(In.Scalars), MoveTemp(In.Uploads), MoveTemp(Work), MoveTemp(Events)});
    }
    return true;
}

void FDreamPipelineGPU::Accept(FPrepared& Job)
{
    const auto& Plan = Program->Plan;
    auto& Requests = Job.Requests;
    LastSubmitted.Reset();
    for (const auto& Item : Job.Batch)
    {
        for (const DreamGraph::FWork& W : Item.Work)
        {
            const auto& Pass = Plan.Passes[W.PassIndex];
            const auto& Shader = Program->Stages.FindChecked(DreamGraph::StageKey(Pass.Kernel, !W.Counter.IsNone(), Pass.Domain.Kind));
            const bool ByGroup = Pass.Domain.Kind == EDreamDomainKind::Groups;
            const FIntVector Groups = ByGroup ? W.Extent : FComputeShaderUtils::GetGroupCount(W.Extent, Shader.Threads);
            LastSubmitted.Add({Pass.Name, Pass.Trigger, W.Counter, W.Origin, W.Extent, Groups, ByGroup, W.bResolveAssetExtent});
        }
    }
    if (!Requests.IsEmpty())
    {
        if (!EventQueue)
            EventQueue = MakeShared<FDreamGraphEventQueue, ESPMode::ThreadSafe>();
        EventQueue->Add_GameThread(MoveTemp(Requests));
    }
}

void FDreamPipelineGPU::FPrepared::Append(FRHICommandListImmediate& Cmd, FRDGBuilder& Graph,
    DreamGraph::FGroupOutputs* Group, DreamGraph::FFusedDispatch* Combined)
{
    for (FSubmission& Item : Batch)
    {
        if (Item.AssetTextures.IsEmpty())
            continue;
        for (auto& Pair : Item.AssetTextures)
        {
            // Streaming can replace TextureRHI. Use this handle for both dispatch sizing and SRV creation.
            Pair.Value.Texture = Pair.Value.Resource->TextureRHI;
            if (!Pair.Value.Texture.IsValid())
            {
                UE_LOG(LogDreamPipelineGPU, Error, TEXT("External asset texture has no RHI resource: %s"), *Pair.Key.ToString());
                return;
            }
        }
        FString ExtentError;
        for (auto& W : Item.Work)
            if (W.bResolveAssetExtent && !DreamGraph::ResolveAssetExtent(*P, Item.AssetTextures, W, ExtentError))
            {
                UE_LOG(LogDreamPipelineGPU, Error, TEXT("%s"), *ExtentError);
                return;
            }
        Item.Work.RemoveAll([](const DreamGraph::FWork& W) { return !DreamGraph::HasWork(W); });
    }
    auto& Storage = *StateRef->Storage;
    for (auto It=Storage.Meshes.CreateIterator();It;++It)
        if (!P->Plan.TriangleMeshOutputs.ContainsByPredicate([&](const auto& O){return O.Name==It.Key();}))
            It.RemoveCurrent();
    TSet<FName,DefaultKeyFuncs<FName>,TInlineSetAllocator<4>> MeshWrites;
    DreamGraph::FDispatchTable Dispatch;
    for (const FSubmission& Item : Batch)
    {
        RDG_EVENT_SCOPE(Graph, "Dcs.Pipeline.%s.%s", *P->Plan.Name.ToString(),
            Item.Work.IsEmpty() ? TEXT("Upload") : *P->Plan.Passes[Item.Work[0].PassIndex].Trigger.ToString());
        const auto& External = Item.External;
        DreamGraph::FResources Resources(Storage);
        if (P->PersistentCounterCount && GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::D3D12)
            Resources.Counters = Storage.RegisterCounters(Cmd, Graph, *P);
        for (const auto& R : P->Plan.Resources)
        {
            const bool Persist = R.Life != EDreamResourceLife::Temp;
            if (!Persist && R.Kind == EDreamResourceKind::Counter) Dispatch.Invalidate(R.Name);
            if (DreamGraph::IsTexture(R.Kind))
            {
                FRDGTextureRef Texture;
                if (const DreamGraph::FAssetTexture* Asset = Item.AssetTextures.Find(R.Name))
                    Texture = RegisterExternalTexture(Graph, Asset->Texture, TEXT("Dcs.ExternalAssetTexture"));
                else if (auto* const* Supplied = External.Find(R.Name))
                {
                    FTextureRHIRef Ref = (*Supplied)->GetRenderTargetTexture();
                    if (!Ref)
                    {
                        return;
                    }
                    Texture = RegisterExternalTexture(Graph, Ref, TEXT("Dcs.ExternalSurface"));
                }
                else if (const auto* Cached = Storage.Textures.Find(R.Name))
                    Texture = Graph.RegisterExternalTexture(*Cached);
                else
                {
                    const EPixelFormat Format = DreamGraph::TextureFormat(R.ElementType);
                    const auto Flags = TexCreate_ShaderResource | TexCreate_UAV;
                    const auto Desc = R.Kind == EDreamResourceKind::Texture2DArray
                        ? FRDGTextureDesc::Create2DArray(R.Size, Format, FClearValueBinding::Black, Flags, uint16(R.Layers))
                        : FRDGTextureDesc::Create2D(R.Size, Format, FClearValueBinding::Black, Flags);
                    Texture = Graph.CreateTexture(Desc, TEXT("Dcs.Texture"));
                    if (Persist)
                        Storage.Textures.Add(R.Name, Graph.ConvertToExternalTexture(Texture));
                    const bool bFloat = !IsInteger(Format);
                    if (bFloat)
                        AddClearUAVPass(Graph, Graph.CreateUAV(Texture), FVector4(0));
                    else
                        AddClearUAVPass(Graph, Graph.CreateUAV(Texture), FUintVector4(0, 0, 0, 0));
                }
                Resources.Tex.Add(R.Name, Texture);
            }
            else
            {
                FRDGBufferRef Buf;
                if (const auto* Cached = Storage.Buffers.Find(R.Name))
                    Buf = Graph.RegisterExternalBuffer(*Cached);
                else
                {
                    const auto Desc = FRDGBufferDesc::CreateStructuredDesc(R.Stride, R.Capacity);
                    // UE 5.7's structured UAV covers the full pooled buffer. Use an exact
                    // element count so HLSL GetDimensions agrees with the declared capacity.
                    auto Exact = AllocatePooledBuffer(Desc, TEXT("Dcs.Buffer"), ERDGPooledBufferAlignment::None);
                    Buf = Graph.RegisterExternalBuffer(Exact);
                    if (Persist) Storage.Buffers.Add(R.Name, MoveTemp(Exact));
                    AddClearUAVPass(Graph, Graph.CreateUAV(Buf), 0u);
                }
                Resources.Buf.Add(R.Name, Buf);
            }
        }
        for (const auto& U : Item.Uploads)
        {
            if (U.Bytes.IsEmpty())
                continue;
            Dispatch.Invalidate(U.Name);
            const int32 Stride = P->Plan.FindResource(U.Name)->Stride;
            auto* Src = CreateStructuredBuffer(Graph, TEXT("Dcs.Upload"), Stride, U.Bytes.Num() / Stride,
                                               U.Bytes.GetData(), U.Bytes.Num());
            AddCopyBufferPass(Graph, Resources.Buf.FindChecked(U.Name), uint64(U.FirstElement) * Stride + Storage.CounterOffsets.FindRef(U.Name), Src, 0,
                              U.Bytes.Num());
        }
        // Only terminal writes to private ranges can move past the next job.
        // Event readback and external texture users retain the original order.
        auto* Final = Group && Resources.Counters && Item.Events.IsEmpty() && Item.External.IsEmpty() &&
            Item.AssetTextures.IsEmpty() && &Item == &Batch.Last() ? Group : nullptr;
        for (const auto& W : Item.Work)
        {
            if (Combined && &W == &Item.Work.Last())
                Combined->Add(Graph, Resources, *P, W, Item.Scalars, *Group);
            else
                DreamGraph::RunStage(Graph, Resources, Dispatch, *P, W, Item.Scalars,
                                     &W == &Item.Work.Last() ? Final : nullptr);
        }
        if (!P->Plan.TriangleMeshOutputs.IsEmpty())
        {
            for (const auto& Upload:Item.Uploads) MeshWrites.Add(Upload.Name);
            for (const auto& Work:Item.Work)
            {
                const auto& Pass=P->Plan.Passes[Work.PassIndex];
                for (const auto& Port:P->Plan.FindKernel(Pass.Kernel)->Ports)
                    if (Port.Access==EDreamPortAccess::Write || Port.Access==EDreamPortAccess::ReadWrite)
                        MeshWrites.Add(Pass.Bindings.FindChecked(Port.Name));
            }
            if (&Item==&Batch.Last()) for (const auto& Out:P->Plan.TriangleMeshOutputs)
            {
                auto Mesh=StateRef->TriangleBuffers_RenderThread(Out.Name,P->Plan.FindResource(Out.Positions)->Capacity,
                    P->Plan.FindResource(Out.Indices)->Capacity);
                if (!Mesh->Matches(Out) || MeshWrites.Contains(Out.Positions) || MeshWrites.Contains(Out.Normals) ||
                    MeshWrites.Contains(Out.Indices) || MeshWrites.Contains(Out.IndexCount))
                {
                    DreamGraph::FMeshWrite Write{Mesh, &Out, Resources.Buf.FindChecked(Out.Positions),
                        Resources.Buf.FindChecked(Out.Normals), Resources.Buf.FindChecked(Out.Indices),
                        Resources.Buf.FindChecked(Out.IndexCount), Storage.CounterOffsets.FindRef(Out.IndexCount)};
                    // Vertices and tangents are independent of index count. An
                    // increased count still needs the newly visible indices.
                    Write.bIndicesOnly = Mesh->Matches(Out) && !MeshWrites.Contains(Out.Positions)
                        && !MeshWrites.Contains(Out.Normals);
                    if (Final) Final->Meshes.Add(MoveTemp(Write));
                    else Write.Publish(Graph);
                }
            }
        }
        // Snapshot this invocation before later ordered work can overwrite either stream.
        for (const auto& Event : Item.Events)
            Event->Enqueue(Graph, Resources);
        for (const auto& R : P->Plan.Resources)
        {
            if (R.Life == EDreamResourceLife::Temp)
                continue;
            if (auto** Tex = Resources.Tex.Find(R.Name))
                Graph.SetTextureAccessFinal(*Tex, ERHIAccess::SRVMask);
            else if (!Storage.CounterOffsets.Contains(R.Name) ||
                     Storage.CounterOffsets.FindRef(R.Name) == Storage.CounterBase)
                Graph.SetBufferAccessFinal(Resources.Buf.FindChecked(R.Name), ERHIAccess::SRVMask);
        }
    }
}

FString FDreamPipelineGPU::DumpLastSubmission() const
{
    FString Dump = TEXT("Last submitted work (logical extents, not GPU timings)\n");
    for (const FSubmittedPass& P : LastSubmitted)
    {
        if (P.bResolveAssetExtent)
        {
            Dump += FString::Printf(TEXT("  %s/%s extent=asset SRV (resolved on render thread)\n"),
                *P.Trigger.ToString(), *P.Pass.ToString());
            continue;
        }
        Dump += FString::Printf(TEXT("  %s/%s origin=(%d,%d,%d) extent=(%d,%d,%d) "), *P.Trigger.ToString(),
                                *P.Pass.ToString(), P.Origin.X, P.Origin.Y, P.Origin.Z, P.Extent.X, P.Extent.Y, P.Extent.Z);
        Dump += P.Counter.IsNone() ? FString::Printf(TEXT("groups=(%d,%d,%d)\n"), P.Groups.X, P.Groups.Y, P.Groups.Z)
                                   : FString::Printf(TEXT("indirect=%s (%s)\n"), *P.Counter.ToString(),
                                       P.bGroupCount ? TEXT("workgroup count, extent is capacity") : TEXT("extent is capacity"));
    }
    return Dump;
}

bool FDreamPipelineGPU::SnapshotSync(FName Name, TArray<uint8>& OutBytes, FString& Error) const
{
    check(IsInGameThread());
    OutBytes.Reset();
    Error.Reset();
    const auto* R = Program ? Program->Plan.FindResource(Name) : nullptr;
    if (!R || DreamGraph::IsTexture(R->Kind) || R->Life == EDreamResourceLife::Temp)
    {
        Error = TEXT("Inspection requires a persistent buffer: ") + Name.ToString();
        return false;
    }
    const int32 Size = R->Capacity * R->Stride;
    ENQUEUE_RENDER_COMMAND(DcsReadback)(
        [StateRef = State, Name, Size, &OutBytes](FRHICommandListImmediate& Cmd)
        {
            auto Pooled = StateRef->FindPooled_RenderThread(Name);
            if (!Pooled)
                return;
            FRHIGPUBufferReadback Download(TEXT("Dcs.Inspect"));
            FRDGBuilder Graph(Cmd);
            FRDGBufferRef Source = Graph.RegisterExternalBuffer(Pooled);
            const uint32 Offset = StateRef->GetBufferOffset_RenderThread(Name);
            DreamGraph::ReadSlice(Graph, Download, Source, Offset, Size);
            Graph.SetBufferAccessFinal(Source, ERHIAccess::SRVMask);
            Graph.Execute();
            Cmd.SubmitAndBlockUntilGPUIdle();
            if (const void* Data = Download.Lock(Size))
            {
                OutBytes.SetNumUninitialized(Size);
                FMemory::Memcpy(OutBytes.GetData(), Data, Size);
                Download.Unlock();
            }
        });
    FlushRenderingCommands();
    if (OutBytes.Num() != Size)
    {
        Error = TEXT("GPU buffer is not initialized: ") + Name.ToString();
        return false;
    }
    return true;
}

bool FDreamPipelineGPU::SnapshotTextureSync(FName Name, int32 Slice, TArray<uint8>& OutBytes, FString& Error) const
{
    check(IsInGameThread());
    OutBytes.Reset();
    Error.Reset();
    const auto* R = Program ? Program->Plan.FindResource(Name) : nullptr;
    if (!R || (R->Kind != EDreamResourceKind::Texture2D && R->Kind != EDreamResourceKind::Texture2DArray) ||
        R->Life != EDreamResourceLife::State || R->Size.GetMin() < 1 || Slice < 0 || Slice >= R->Layers)
    {
        Error = TEXT("Inspection requires a valid layer of persistent internal texture storage: ") + Name.ToString();
        return false;
    }
    const FIntPoint Size = R->Size;
    const int32 Stride = R->Stride;
    ENQUEUE_RENDER_COMMAND(DcsReadTexture)(
        [StateRef = State, Name, Slice, Size, Stride, &OutBytes](FRHICommandListImmediate& Cmd)
        {
            const auto* Pooled = StateRef->Storage->Textures.Find(Name);
            if (!Pooled) return;
            FRHIGPUTextureReadback Download(TEXT("Dcs.InspectTexture"));
            FRDGBuilder Graph(Cmd);
            FRDGTextureRef Texture = Graph.RegisterExternalTexture(*Pooled);
            if (Texture->Desc.Extent != Size || GPixelFormats[Texture->Desc.Format].BlockBytes != Stride)
            {
                Graph.Execute();
                return;
            }
            AddEnqueueCopyPass(Graph, &Download, Texture, FResolveRect(0, 0, Size.X, Size.Y), Slice);
            Graph.SetTextureAccessFinal(Texture, ERHIAccess::SRVMask);
            Graph.Execute();
            Cmd.SubmitAndBlockUntilGPUIdle();
            int32 Pitch = 0, Height = 0;
            if (const uint8* Data = static_cast<const uint8*>(Download.Lock(Pitch, &Height)))
            {
                if (Pitch >= Size.X && Height >= Size.Y)
                {
                    OutBytes.SetNumUninitialized(Size.X * Size.Y * Stride);
                    for (int32 Y = 0; Y < Size.Y; ++Y)
                        FMemory::Memcpy(OutBytes.GetData() + int64(Y) * Size.X * Stride,
                            Data + int64(Y) * Pitch * Stride, Size.X * Stride);
                }
                Download.Unlock();
            }
        });
    FlushRenderingCommands();
    if (!OutBytes.IsEmpty()) return true;
    Error = TEXT("Texture has no initialized internal storage: ") + Name.ToString();
    return false;
}
