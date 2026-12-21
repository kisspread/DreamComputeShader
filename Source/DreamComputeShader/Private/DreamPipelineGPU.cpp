#include "DreamPipelineGPU.h"
#include "DreamTriangleMeshBuffers.h"

#include "CompushadyTypes.h"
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

FString HlslType(const FString& Type)
{
    return Type == TEXT("Instance") ? TEXT("DreamInstance") : Type;
}

// Half is a storage contract. DXIL sees float lanes and the typed view performs
// conversion on load/store, independent of native 16-bit arithmetic support.
FString TextureValueType(const FString& Type)
{
    if (Type == TEXT("half")) return TEXT("float");
    if (Type == TEXT("half2")) return TEXT("float2");
    if (Type == TEXT("half4")) return TEXT("float4");
    return Type;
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

FString EscapedFilename(FString Path)
{
    Path.ReplaceInline(TEXT("\\"), TEXT("/"));
    Path.ReplaceInline(TEXT("\""), TEXT("_"));
    return Path;
}

FString InlineSource(const FDreamPipelinePlan& Plan, const FDreamKernelDecl& Kernel, bool bIndirect, bool bGroupCount)
{
    FString Text = TEXT("struct DreamInstance { float4 Position; float4 Rotation; float4 Scale; };\n");
    for (const auto& Record : Plan.Records)
    {
        Text += TEXT("struct ") + Record.Name.ToString() + TEXT(" {\n");
        for (const auto& Field : Record.Fields)
            Text += HlslType(Field.Type) + TEXT(" ") + Field.Name.ToString() + TEXT(";\n");
        Text += TEXT("};\n");
    }
    Text += TEXT("cbuffer DreamGlobals { uint4 DcsOrigin : packoffset(c0); uint4 DcsExtent : packoffset(c1);\n");
    int32 Param = 2;
    for (const FDreamKernelPort& Port : Kernel.Ports)
        if (Port.Access == EDreamPortAccess::Param)
            Text += FString::Printf(TEXT("%s %s : packoffset(c%d.x);\n"), *Port.ElementType, *Port.Name.ToString(), Param++);
    Text += TEXT("};\n");
    // DXC strips unused samplers and numbers the remaining declarations densely.
    Text += TEXT("SamplerState DcsLinearWrap;\nSamplerState DcsLinearClamp;\n");
    for (const FDreamKernelPort& Port : Kernel.Ports)
    {
        if (Port.Access == EDreamPortAccess::Param)
            continue;
        const FString Prefix = Port.Access == EDreamPortAccess::Read ? TEXT("") : TEXT("RW");
        const TCHAR* Type = Port.Kind == EDreamResourceKind::Texture3D ? TEXT("Texture3D")
                          : Port.Kind == EDreamResourceKind::Texture2DArray ? TEXT("Texture2DArray")
                          : Port.Kind == EDreamResourceKind::Texture2D ? TEXT("Texture2D")
                                                                     : TEXT("StructuredBuffer");
        Text += FString::Printf(TEXT("%s%s<%s> %s;\n"), *Prefix, Type, *(IsTexture(Port.Kind) ? TextureValueType(Port.ElementType) : HlslType(Port.ElementType)), *Port.Name.ToString());
    }
    if (bIndirect)
        Text += TEXT("StructuredBuffer<uint> DcsActiveCounter;\n");
    const TCHAR* Extra = bGroupCount ? TEXT(", uint3 GroupId:SV_GroupID, uint3 GroupThreadId:SV_GroupThreadID, uint GroupLane:SV_GroupIndex") : TEXT("");
    Text += FString::Printf(TEXT("[numthreads(%d,%d,%d)]\nvoid DreamKernelMain(uint3 DcsTid : SV_DispatchThreadID%s) {\n"),
                            Kernel.Threads.X, Kernel.Threads.Y, Kernel.Threads.Z, Extra);
    Text += bIndirect ? TEXT("uint ActiveCount = min(DcsActiveCounter[0], DcsExtent.w);\n")
                      : TEXT("uint ActiveCount = DcsExtent.w;\n");
    if (bGroupCount)
        Text += FString::Printf(TEXT("uint3 Id=DcsTid; uint2 Cell=Id.xy; uint Index=GroupId.x*%du+GroupLane;\n"),
            Kernel.Threads.X * Kernel.Threads.Y * Kernel.Threads.Z);
    else Text += TEXT("if (any(DcsTid >= DcsExtent.xyz)) return;\n")
        TEXT("uint DcsLinear = DcsTid.x + DcsExtent.x * (DcsTid.y + DcsExtent.y * DcsTid.z);\n")
            TEXT("if (DcsLinear >= ActiveCount) return;\n")
                TEXT("uint3 Id = DcsTid + DcsOrigin.xyz; uint2 Cell = Id.xy; uint Index = Id.x + DcsOrigin.w * (Id.y + "
                     "DcsExtent.y * Id.z);\n");
    Text += FString::Printf(TEXT("#line %d \"%s\"\n"), Kernel.SourceLine, *EscapedFilename(Kernel.SourceFile));
    Text += Kernel.Source + TEXT("\n}\n");
    return Text;
}

bool MakeStage(const FDreamPipelinePlan& Plan, const FDreamKernelDecl& K, bool bIndirect, bool bGroupCount, const FStage* Previous,
               FStage& Out, FString& Error)
{
    FString Text = K.bExternal ? K.Source : InlineSource(Plan, K, bIndirect, bGroupCount);
    if (K.bExternal)
    {
        Text = FString::Printf(TEXT("#line 1 \"%s\"\n"), *EscapedFilename(K.SourceFile)) + Text;
        if (K.Ports.ContainsByPredicate([](const auto& Port) { return Port.Kind == EDreamResourceKind::Texture3D; }))
        {
            // Compushady exposes binding names and slots. Let HLSL check volume resource types as well.
            Text += TEXT("\nvoid DcsCheckVolumePortTypes()\n{\n");
            for (const auto& Port : K.Ports)
                if (Port.Kind == EDreamResourceKind::Texture3D)
                    Text += FString::Printf(TEXT("#line %d \"%s\"\n{ Texture3D<%s> DcsExpectedVolume = %s; }\n"),
                                            Port.Span.Line, *EscapedFilename(Port.Span.File), *Port.ElementType,
                                            *Port.Name.ToString());
            Text += TEXT("}\n");
        }
    }
    // Validate typed views in external kernels even when reflection only gives
    // us the SRV/UAV name. In particular a 2D UAV cannot consume an array.
    if (K.bExternal)
    {
        for (const auto& Port : K.Ports)
        {
            const bool bArray = Port.Kind == EDreamResourceKind::Texture2DArray;
            if (!bArray && !(Port.Kind == EDreamResourceKind::Texture2D && Port.ElementType.StartsWith(TEXT("half"))))
                continue;
            Text += FString::Printf(TEXT("\n#line %d \"%s\"\nvoid DcsCheckView_%s() { %s%s<%s> Expected = %s; }\n"),
                Port.Span.Line, *EscapedFilename(Port.Span.File), *Port.Name.ToString(),
                Port.Access == EDreamPortAccess::Read ? TEXT("") : TEXT("RW"),
                bArray ? TEXT("Texture2DArray") : TEXT("Texture2D"), *TextureValueType(Port.ElementType), *Port.Name.ToString());
        }
    }
    // Graph edits that only reconnect resources / change domains do not recompile DXIL.
    FString Signature = Text + TEXT("\n") + K.Entry + K.Threads.ToString() + LexToString(K.bThreadsSpecified);
    for (const auto& Port : K.Ports)
        Signature += FString::Printf(TEXT("|%s:%s:%d:%d"), *Port.Name.ToString(), *Port.ElementType,
                                     static_cast<int32>(Port.Kind), static_cast<int32>(Port.Access));
    if (Previous && Previous->CompilationSignature == Signature)
    {
        Out = *Previous;
        return true;
    }
    Out.CompilationSignature = MoveTemp(Signature);
    const FString Entry = K.bExternal ? K.Entry : TEXT("DreamKernelMain");
    auto Compile = [&]()
    {
        Out.Reflection = {};
        Out.Shader = Compushady::Utils::CreateComputeShaderFromHLSL(Text, Entry, Out.Reflection, Out.Threads, Error);
        if (Out.Shader)
            return true;
        Error = FString::Printf(TEXT("%s:%d:%d: kernel %s compilation failed\n%s"), *K.Span.File, K.Span.Line, K.Span.Column,
                                *K.Name.ToString(), *Error);
        return false;
    };
    if (!Compile())
        return false;
    if ((!K.bExternal || K.bThreadsSpecified) && Out.Threads != K.Threads)
    {
        Error = FString::Printf(TEXT("%s:%d: kernel %s declares %s but bytecode uses %s"), *K.Span.File, K.Span.Line,
                                *K.Name.ToString(), *K.Threads.ToString(), *Out.Threads.ToString());
        return false;
    }
    if (bIndirect && !bGroupCount && (Out.Threads.Y != 1 || Out.Threads.Z != 1))
    {
        Error = TEXT("GPU element-count dispatch requires a one-dimensional thread group: ") + K.Name.ToString();
        return false;
    }
    for (const auto& CB : Out.Reflection.CBVs)
        if (CB.Name != TEXT("DreamGlobals"))
        {
            Error = TEXT("Unknown constant buffer: ") + CB.Name;
            return false;
        }
    // Compushady passes the number of active samplers to the RHI. A lone s1
    // would leave a hole in that table, so clamp alone must use s0 as well.
    const int32 NumSamplers = Out.Reflection.Samplers.Num();
    for (const auto& Binding : Out.Reflection.Samplers)
    {
        if (Binding.Name.Equals(TEXT("DcsLinearWrap"), ESearchCase::CaseSensitive) && Binding.SlotIndex == 0 &&
            Out.WrapSlot == INDEX_NONE)
            Out.WrapSlot = Binding.SlotIndex;
        else if (Binding.Name.Equals(TEXT("DcsLinearClamp"), ESearchCase::CaseSensitive) &&
                 Binding.SlotIndex == NumSamplers - 1 && NumSamplers <= 2 && Out.ClampSlot == INDEX_NONE)
            Out.ClampSlot = Binding.SlotIndex;
        else
        {
            Error = K.Name.ToString() + TEXT(": use DcsLinearWrap or DcsLinearClamp at register(s0) alone, ")
                TEXT("or DcsLinearWrap at register(s0) and DcsLinearClamp at register(s1) together");
            return false;
        }
    }
    if (K.bExternal && NumSamplers)
    {
        // Reflection lacks the distinction between SamplerState and SamplerComparisonState.
        for (const auto& Binding : Out.Reflection.Samplers)
            Text += FString::Printf(TEXT("\n#undef %s\nvoid DcsCheck_%s() { SamplerState Expected = %s; }\n"),
                *Binding.Name, *Binding.Name, *Binding.Name);
        if (!Compile())
            return false;
    }
    int32 Params = 0;
    for (const FDreamKernelPort& Port : K.Ports)
        if (Port.Access == EDreamPortAccess::Param)
            ++Params;
    Out.ConstantBytes = (2 + Params) * 16;
    if (Out.ConstantBytes > 65536)
    {
        Error = TEXT("Constant buffer exceeds 64 KiB");
        return false;
    }
    if (Out.Reflection.CBVs.Num())
    {
        FRHIUniformBufferLayoutInitializer Layout(TEXT("DcsGlobals"), Out.ConstantBytes);
        Out.Layout = RHICreateUniformBufferLayout(Layout);
    }
    for (int32 Mode = 0; Mode < 2; ++Mode)
    {
        const auto& Ref = Mode == 0 ? Out.Reflection.SRVs : Out.Reflection.UAVs;
        for (const auto& Binding : Ref)
        {
            if (bIndirect && Mode == 0 && Binding.Name == TEXT("DcsActiveCounter"))
                continue;
            const FDreamKernelPort* Port = K.Ports.FindByPredicate(
                [&](const auto& P) { return P.Name.ToString().Equals(Binding.Name, ESearchCase::CaseSensitive); });
            if (!Port || Port->Access == EDreamPortAccess::Param || (Port->Access == EDreamPortAccess::Read) != (Mode == 0))
            {
                Error = K.Name.ToString() + TEXT(": undeclared or mismatched HLSL binding ") + Binding.Name;
                return false;
            }
        }
        if (Ref.Num() > MaxBindings ||
            Ref.ContainsByPredicate([](const auto& B) { return B.SlotIndex < 0 || B.SlotIndex >= MaxBindings; }))
        {
            Error = TEXT("A kernel exceeds the 32 SRV/UAV slot limit");
            return false;
        }
    }
    Out.bUsesGPUCount = bIndirect;
    return true;
}

struct FHelpers
{
    FComputeShaderRHIRef Args, Clamp;
    FUniformBufferLayoutRHIRef Layout;
};

bool CreateHelpers(FHelpers& Out, FString& Error)
{
    const FString Args = TEXT("cbuffer Config : register(b0) {uint Capacity;uint GroupWidth;uint2 Pad;};\n")
        TEXT("StructuredBuffer<uint> Source : register(t0); RWBuffer<uint> Args : register(u0);\n")
            TEXT("[numthreads(1,1,1)] void Main(uint3 Id:SV_DispatchThreadID) {uint n=min(Source[0],Capacity);Args[0]=n / "
                 "GroupWidth + (n % GroupWidth != 0);Args[1]=1;Args[2]=1;}");
    const FString Clamp =
        TEXT("cbuffer Config : register(b0) {uint Capacity;uint3 Pad;}; RWStructuredBuffer<uint> Count : register(u0);\n")
            TEXT("[numthreads(1,1,1)] void Main(uint3 Id:SV_DispatchThreadID) {Count[0]=min(Count[0],Capacity);}");
    FIntVector Size;
    FCompushadyResourceBindings Ref;
    Out.Args = Compushady::Utils::CreateComputeShaderFromHLSL(Args, TEXT("Main"), Ref, Size, Error);
    if (!Out.Args)
        return false;
    Ref = {};
    Out.Clamp = Compushady::Utils::CreateComputeShaderFromHLSL(Clamp, TEXT("Main"), Ref, Size, Error);
    if (!Out.Clamp)
        return false;
    Out.Layout = RHICreateUniformBufferLayout(FRHIUniformBufferLayoutInitializer(TEXT("DcsCountConfig"), 16));
    return true;
}

FUniformBufferRHIRef HelperCB(const FHelpers& Helpers, uint32 Limit, uint32 Threads)
{
    alignas(16) const uint32 Data[4] = {Limit, Threads, 0, 0};
    return RHICreateUniformBuffer(Data, Helpers.Layout, UniformBuffer_SingleFrame);
}

FRDGBufferRef MakeIndirectArgs(FRDGBuilder& Graph, FRDGBufferRef Count, int32 Limit, int32 Threads, const FHelpers& Helpers)
{
    auto* Args =
        Graph.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("Dcs.DispatchArgs"));
    auto* P = Graph.AllocParameters<FMakeArgsResources>();
    P->Source = Graph.CreateSRV(Count);
    P->Args = Graph.CreateUAV(FRDGBufferUAVDesc(Args, PF_R32_UINT));
    auto CB = HelperCB(Helpers, Limit, Threads);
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
    return Args;
}

void ClampCount(FRDGBuilder& Graph, FRDGBufferRef Count, int32 Limit, const FHelpers& Helpers)
{
    auto* P = Graph.AllocParameters<FClampResources>();
    P->Count = Graph.CreateUAV(Count);
    auto CB = HelperCB(Helpers, Limit, 1);
    Graph.AddPass(RDG_EVENT_NAME("Dcs.ClampCount"), P, ERDGPassFlags::Compute,
                  [P, CB, Shader = Helpers.Clamp](FRHIComputeCommandList& Cmd)
                  {
                      SetComputePipelineState(Cmd, Shader);
                      auto& B = Cmd.GetScratchShaderParameters();
                      B.SetShaderUniformBuffer(0, CB);
                      B.SetUAVParameter(0, P->Count->GetRHI());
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
};

struct FDreamGraphStorage
{
    TMap<FName, TRefCountPtr<FRDGPooledBuffer>> Buffers;
    TMap<FName, TRefCountPtr<IPooledRenderTarget>> Textures;
    TMap<FName, TSharedPtr<FDreamTriangleMeshBuffers, ESPMode::ThreadSafe>> Meshes;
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
FBufferRHIRef FDreamPipelineRenderState::FindBuffer_RenderThread(FName Name) const
{
    auto P = FindPooled_RenderThread(Name);
    return P ? P->GetRHI() : nullptr;
}
FShaderResourceViewRHIRef FDreamPipelineRenderState::FindSRV_RenderThread(FName Name) const
{
    auto P = FindPooled_RenderThread(Name);
    return P ? P->GetSRV() : nullptr;
}
uint32 FDreamPipelineRenderState::GetCapacity_RenderThread(FName Name) const
{
    auto P = FindPooled_RenderThread(Name);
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
    return Instance;
}
const FDreamPipelinePlan* FDreamPipelineGPU::GetPlan() const
{
    return Program ? &Program->Plan : nullptr;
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

struct FResources
{
    TMap<FName, FRDGBufferRef> Buf;
    TMap<FName, FRDGTextureRef> Tex;
    FName ArgsCounter;
    int32 ArgsWidth=0, ArgsLimit=0;
    FRDGBufferRef CachedArgs=nullptr;
};

FUniformBufferRHIRef BindConstants(const FDreamPipelinePlan& Plan, const FDreamPassDecl& Pass, const FWork& Work,
                                   const FStage& Stage, const TMap<FName, double>& Scalars)
{
    if (!Stage.Layout.IsValid())
        return {};
    TArray<uint32, TAlignedHeapAllocator<16>> Data;
    Data.SetNumZeroed(Stage.ConstantBytes / sizeof(uint32));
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
    return RHICreateUniformBuffer(Data.GetData(), Stage.Layout, UniformBuffer_SingleFrame);
}

void RunStage(FRDGBuilder& Graph, FResources& Resources, const FDreamCompiledGraph& Program, const FWork& W,
              const TMap<FName, double>& Scalars)
{
    const auto& Pass = Program.Plan.Passes[W.PassIndex];
    const auto& Stage = Program.Stages.FindChecked(StageKey(Pass.Kernel, !W.Counter.IsNone(), Pass.Domain.Kind));
    auto* Params = Graph.AllocParameters<FPassResources>();
    for (int32 S = 0; S < MaxBindings; ++S)
    {
        Params->BufIn[S] = nullptr;
        Params->TexIn[S] = nullptr;
        Params->BufOut[S] = nullptr;
        Params->TexOut[S] = nullptr;
    }
    for (const auto& S : Stage.Reflection.SRVs)
    {
        const FName Resource = S.Name == TEXT("DcsActiveCounter") ? W.Counter : Pass.Bindings.FindChecked(FName(S.Name));
        if (auto* Tex = Resources.Tex.Find(Resource))
            Params->TexIn[S.SlotIndex] = Graph.CreateSRV(FRDGTextureSRVDesc::Create(*Tex));
        else
            Params->BufIn[S.SlotIndex] = Graph.CreateSRV(Resources.Buf.FindChecked(Resource));
    }
    TArray<const FDreamResourceDecl*> ClampAfter;
    for (const auto& S : Stage.Reflection.UAVs)
    {
        const FName Resource = Pass.Bindings.FindChecked(FName(S.Name));
        if (auto* Tex = Resources.Tex.Find(Resource))
            Params->TexOut[S.SlotIndex] = Graph.CreateUAV(*Tex);
        else
        {
            Params->BufOut[S.SlotIndex] = Graph.CreateUAV(Resources.Buf.FindChecked(Resource));
            const auto* R = Program.Plan.FindResource(Resource);
            if (R->Kind == EDreamResourceKind::Counter && !R->CounterFor.IsNone())
                ClampAfter.AddUnique(R);
        }
    }
    FRDGBufferRef Args = nullptr;
    if (!W.Counter.IsNone())
    {
        const int32 Width=Pass.Domain.Kind==EDreamDomainKind::Groups ? 1 : Stage.Threads.X;
        if (!Resources.CachedArgs || Resources.ArgsCounter!=W.Counter || Resources.ArgsWidth!=Width || Resources.ArgsLimit!=W.Limit)
        {
            Resources.CachedArgs=MakeIndirectArgs(Graph,Resources.Buf.FindChecked(W.Counter),W.Limit,Width,Program.Helpers);
            Resources.ArgsCounter=W.Counter; Resources.ArgsWidth=Width; Resources.ArgsLimit=W.Limit;
        }
        Args=Resources.CachedArgs;
    }
    Params->Args = Args;
    auto CB = BindConstants(Program.Plan, Pass, W, Stage, Scalars);
    const FIntVector Groups = FComputeShaderUtils::GetGroupCount(W.Extent, Stage.Threads);
    Graph.AddPass(
        RDG_EVENT_NAME("Dcs.%s", *Pass.Name.ToString()), Params, ERDGPassFlags::Compute,
        [Params, CB, Shader = Stage.Shader, Groups, Args,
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
                    B.SetUAVParameter(S, V->GetRHI());
                if (auto* V = Params->TexOut[S])
                    B.SetUAVParameter(S, V->GetRHI());
            }
            Cmd.SetBatchedShaderParameters(Shader, B);
            if (Args)
                Cmd.DispatchIndirectComputeShader(Args->GetIndirectRHICallBuffer(), 0);
            else
                Cmd.DispatchComputeShader(Groups.X, Groups.Y, Groups.Z);
        });
    for (const auto* R : ClampAfter)
    {
        if (Resources.ArgsCounter==R->Name) Resources.CachedArgs=nullptr;
        ClampCount(Graph, Resources.Buf.FindChecked(R->Name), Program.Plan.FindResource(R->CounterFor)->Capacity,
                   Program.Helpers);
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
        AddEnqueueCopyPass(Graph, CountStaging.Get(), Resources.Buf.FindChecked(Counter), sizeof(uint32));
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
    if (!Program)
    {
        Error = TEXT("No compiled graph");
        return false;
    }
    const auto& Plan = Program->Plan;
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
    if (Batch.IsEmpty())
        return true;
    LastSubmitted.Reset();
    for (const FSubmission& Item : Batch)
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
    ENQUEUE_RENDER_COMMAND(DcsExecute)(
        [P = Program, StateRef = State, Batch = MoveTemp(Batch)](FRHICommandListImmediate& Cmd) mutable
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
            FRDGBuilder Graph(Cmd);
            auto& Storage = *StateRef->Storage;
            for (auto It=Storage.Meshes.CreateIterator();It;++It)
                if (!P->Plan.TriangleMeshOutputs.ContainsByPredicate([&](const auto& O){return O.Name==It.Key();}))
                    It.RemoveCurrent();
            TSet<FName> MeshWrites;
            for (const FSubmission& Item : Batch)
            {
                RDG_EVENT_SCOPE(Graph, "Dcs.Pipeline.%s.%s", *P->Plan.Name.ToString(),
                    Item.Work.IsEmpty() ? TEXT("Upload") : *P->Plan.Passes[Item.Work[0].PassIndex].Trigger.ToString());
                const auto& External = Item.External;
                DreamGraph::FResources Resources;
                for (const auto& R : P->Plan.Resources)
                {
                    const bool Persist = R.Life != EDreamResourceLife::Temp;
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
                                Graph.Execute();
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
                    const int32 Stride = P->Plan.FindResource(U.Name)->Stride;
                    auto* Src = CreateStructuredBuffer(Graph, TEXT("Dcs.Upload"), Stride, U.Bytes.Num() / Stride,
                                                       U.Bytes.GetData(), U.Bytes.Num());
                    AddCopyBufferPass(Graph, Resources.Buf.FindChecked(U.Name), uint64(U.FirstElement) * Stride, Src, 0,
                                      U.Bytes.Num());
                }
                for (const auto& W : Item.Work)
                    DreamGraph::RunStage(Graph, Resources, *P, W, Item.Scalars);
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
                            Mesh->Publish(Graph,Out,Resources.Buf.FindChecked(Out.Positions),Resources.Buf.FindChecked(Out.Normals),
                                Resources.Buf.FindChecked(Out.Indices),Resources.Buf.FindChecked(Out.IndexCount));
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
                    else
                        Graph.SetBufferAccessFinal(Resources.Buf.FindChecked(R.Name), ERHIAccess::SRVMask);
                }
            }
            Graph.Execute();
        });
    if (!Requests.IsEmpty())
    {
        if (!EventQueue)
            EventQueue = MakeShared<FDreamGraphEventQueue, ESPMode::ThreadSafe>();
        EventQueue->Add_GameThread(MoveTemp(Requests));
    }
    return true;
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
            AddEnqueueCopyPass(Graph, &Download, Source, Size);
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
