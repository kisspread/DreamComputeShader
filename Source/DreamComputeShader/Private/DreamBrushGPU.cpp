#include "DreamBrushGPU.h"
#include "DreamPipelineGPU.h"

#include "CompushadyTypes.h"
#include "Containers/Ticker.h"
#include "Engine/TextureRenderTarget2D.h"
#include "PipelineStateCache.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RHIUniformBufferLayoutInitializer.h"
#include "TextureResource.h"

struct FDreamBrushKernel
{
    FString Name;
    FComputeShaderRHIRef Shader;
    FIntVector GroupSize = FIntVector::ZeroValue;
    int32 BrushSlot = INDEX_NONE;
    int32 SurfaceSlot = INDEX_NONE;
};

struct FDreamBrushProgram
{
    TArray<FDreamBrushKernel> Kernels;
    FUniformBufferLayoutRHIRef ConstantLayout;
};

namespace DreamBrush
{
BEGIN_SHADER_PARAMETER_STRUCT(FPassParameters, )
    SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Surface)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FUploadParameters, )
    RDG_TEXTURE_ACCESS(Surface, ERHIAccess::CopyDest)
END_SHADER_PARAMETER_STRUCT()

// Three HLSL cbuffer registers, shared by every brush. Positions and radius use grid cells.
struct alignas(16) FConstants
{
    uint32 OriginX, OriginY, Width, Height;
    float CenterX, CenterY, Radius, Strength;
    float TargetHeight;
    uint32 Mode, Padding0, Padding1;
};
static_assert(sizeof(FConstants) == 48);

static const TCHAR* Prelude = TEXT(R"HLSL(
struct DreamBrush {
    float Weight;
    float Strength;
    float TargetHeight;
    uint Mode;
    int2 Cell;
    float2 Center;
    float Radius;
};
cbuffer DreamParams : register(b0) {
    uint4 DreamRect;
    float4 DreamShape;
    float DreamTarget;
    uint DreamMode;
    uint2 DreamPadding;
};
RWTexture2D<float4> DreamSurface : register(u0);
)HLSL");

static const TCHAR* HeightOnly = TEXT(R"HLSL(
#line 1 "DreamBrush.generated.hlsl"
float2 DreamApplyHeightBrush(float2 state, DreamBrush brush) {
    float amount = saturate(brush.Weight * brush.Strength);
    if (brush.Mode == 0) state.y = lerp(state.y, 1.0, amount);
    else if (brush.Mode == 1) state.y = lerp(state.y, 0.0, amount);
    else if (brush.Mode == 2 || brush.Mode == 3) {
        float signedStrength = brush.Mode == 3 ? -brush.Strength : brush.Strength;
        state.x = EditHeight(state.x, brush.Weight, signedStrength);
    }
    else if (brush.Mode == 4) state.x = lerp(state.x, brush.TargetHeight, amount);
    return state;
}
)HLSL");

static const TCHAR* Wrapper = TEXT(R"HLSL(
#line 1 "DreamBrush.generated.hlsl"
[numthreads(8, 8, 1)]
void DreamBrushMain(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= DreamRect.zw)) return;
    uint2 cell = DreamRect.xy + id.xy;
    float distanceToCenter = length(float2(cell) - DreamShape.xy);
    if (distanceToCenter > DreamShape.z) return;
    DreamBrush b;
    b.Weight = 1.0 - smoothstep(0.0, DreamShape.z, distanceToCenter);
    b.Strength = DreamShape.w;
    b.TargetHeight = DreamTarget;
    b.Mode = DreamMode;
    b.Cell = int2(cell);
    b.Center = DreamShape.xy;
    b.Radius = DreamShape.z;
    float2 oldState = DreamSurface[cell].xy;
    float2 nextState = DREAM_USER_CALL;
    if (all(isfinite(nextState))) {
        DreamSurface[cell] = float4(nextState.x, saturate(nextState.y), 0.0, 1.0);
    }
}
)HLSL");

bool IsIdentifier(const FString& Name)
{
    if (Name.IsEmpty() || !(FChar::IsAlpha(Name[0]) || Name[0] == '_')) return false;
    for (TCHAR C : Name)
    {
        if (C > 127 || !(FChar::IsAlnum(C) || C == '_')) return false;
    }
    return true;
}

bool ParsePassNames(const FString& Source, TArray<FString>& Names, FString& Error)
{
    TArray<FString> Lines;
    Source.ParseIntoArrayLines(Lines, false);
    for (int32 Index = 0; Index < Lines.Num(); ++Index)
    {
        FString Line = Lines[Index].TrimStartAndEnd();
        if (!Line.RemoveFromStart(TEXT("//"))) continue;
        Line.TrimStartInline();
        if (!Line.StartsWith(TEXT("@dream"))) continue;
        TArray<FString> Words;
        Line.ParseIntoArrayWS(Words);
        if (Words.Num() != 3 || Words[0] != TEXT("@dream") || Words[1] != TEXT("pass") || !IsIdentifier(Words[2]))
        {
            Error = FString::Printf(TEXT("Line %d: expected // @dream pass FunctionName"), Index + 1);
            return false;
        }
        Names.Add(Words[2]);
    }
    return true;
}

FTextureRenderTargetResource* GetSurface(UTextureRenderTarget2D* Surface, int32 Size)
{
    if (!IsValid(Surface) || Size <= 1 || Surface->SizeX != Size || Surface->SizeY != Size ||
        Surface->GetFormat() != PF_A32B32G32R32F || !Surface->bCanCreateUAV) return nullptr;
    return Surface->GameThread_GetRenderTargetResource();
}
}

bool FDreamBrushGPU::LoadBrushSource(const FString& Source, const FString& Path, FString& OutError)
{
    check(IsInGameThread());
    OutError.Reset();
    TArray<FString> Passes;
    if (!DreamBrush::ParsePassNames(Source, Passes, OutError)) return false;
    const bool bHeightOnly = Passes.Num() == 0;
    if (bHeightOnly) Passes.Add(TEXT("EditHeight"));

    auto Program = MakeShared<FDreamBrushProgram, ESPMode::ThreadSafe>();
    for (const FString& Name : Passes)
    {
        const FString UserCall = bHeightOnly
            ? TEXT("DreamApplyHeightBrush(oldState, b)")
            : Name + TEXT("(oldState, b)");
        const FString Body = FString(DreamBrush::Wrapper).Replace(TEXT("DREAM_USER_CALL"), *UserCall);
        const FString Code = FString(DreamBrush::Prelude) + TEXT("\n#line 1 \"Ground.hlsl\"\n") + Source + TEXT("\n") +
            (bHeightOnly ? DreamBrush::HeightOnly : TEXT("")) + Body;
        FDreamBrushKernel Kernel;
        Kernel.Name = Name;
        FCompushadyResourceBindings Bindings;
        FString CompilerMessages;
        Kernel.Shader = Compushady::Utils::CreateComputeShaderFromHLSL(Code, TEXT("DreamBrushMain"), Bindings, Kernel.GroupSize, CompilerMessages);
        if (!Kernel.Shader)
        {
            OutError = FString::Printf(TEXT("%s [%s]: %s"), *Path, *Name, *CompilerMessages);
            return false;
        }
        const auto* Uniform = Bindings.CBVsMap.Find(TEXT("DreamParams"));
        const auto* UAV = Bindings.UAVsMap.Find(TEXT("DreamSurface"));
        if (Bindings.CBVs.Num() != 1 || !Uniform || Bindings.UAVs.Num() != 1 || !UAV ||
            !Bindings.SRVs.IsEmpty() || !Bindings.Samplers.IsEmpty() || Kernel.GroupSize != FIntVector(8, 8, 1))
        {
            OutError = FString::Printf(TEXT("%s: expected only DreamParams (constant buffer) and DreamSurface (UAV)."), *Name);
            return false;
        }
        Kernel.BrushSlot = Uniform->SlotIndex;
        Kernel.SurfaceSlot = UAV->SlotIndex;
        Program->Kernels.Add(MoveTemp(Kernel));
    }
    FRHIUniformBufferLayoutInitializer Layout(TEXT("DreamBrushConstants"), sizeof(DreamBrush::FConstants));
    Program->ConstantLayout = RHICreateUniformBufferLayout(Layout);
    ActiveProgram = Program;
    Scripted.Reset();
    return true;
}

bool FDreamBrushGPU::LoadPipelineFile(const FString& Path, FString& OutError)
{
    FDreamPipelinePlan Plan;
    if (!DreamPipelineLanguage::CompileFile(Path, Plan, OutError)) return false;
    const FDreamResourceDecl* Field = Plan.FindResource(TEXT("Surface"));
    if (!Field || Field->Kind!=EDreamResourceKind::Texture2D || Field->ElementType!=TEXT("float4") ||
        Field->Size!=FIntPoint::ZeroValue || !Plan.Passes.ContainsByPredicate([](const FDreamPassDecl& P){ return P.Trigger==TEXT("stroke"); }))
    {
        OutError = TEXT("Ground requires external texture2d<float4> Surface and an on stroke block.");
        return false;
    }
    if (Scripted && Scripted->GetPlan()->ProgramHash == Plan.ProgramHash) return true;
    auto Next = Scripted ? Scripted : MakeShared<FDreamPipelineGPU>();
    if (!Next->LoadPlan(Plan, OutError)) return false;
    Scripted = Next;
    ActiveProgram.Reset();
    return true;
}

void FDreamBrushGPU::Submit(UTextureRenderTarget2D* Surface, int32 Size, const TArray<FDreamDab>& Dabs)
{
    check(IsInGameThread());
    FTextureRenderTargetResource* Resource = DreamBrush::GetSurface(Surface, Size);
    if (Resource && Scripted)
    {
        TArray<FDreamPipelineInvocation> Batch;
        for (const FDreamDab& Dab : Dabs)
        {
            if (Dab.GridCenter.ContainsNaN() || !FMath::IsFinite(Dab.RadiusCells) || Dab.RadiusCells <= 0) continue;
            const int32 X0=FMath::Clamp(FMath::FloorToInt(Dab.GridCenter.X-Dab.RadiusCells),0,Size);
            const int32 Y0=FMath::Clamp(FMath::FloorToInt(Dab.GridCenter.Y-Dab.RadiusCells),0,Size);
            const int32 X1=FMath::Clamp(FMath::CeilToInt(Dab.GridCenter.X+Dab.RadiusCells)+1,0,Size);
            const int32 Y1=FMath::Clamp(FMath::CeilToInt(Dab.GridCenter.Y+Dab.RadiusCells)+1,0,Size);
            auto& I=Batch.AddDefaulted_GetRef();
            I.Trigger=TEXT("stroke");
            I.ExternalTextures.Add(TEXT("Surface"),Surface);
            I.Rects.Add(TEXT("BrushRect"),FIntRect(X0,Y0,X1,Y1));
            auto Put=[&](FName Key,double Value){ if (Scripted->GetPlan()->FindParam(Key)) I.Scalars.Add(Key,Value); };
            Put(TEXT("CenterX"),Dab.GridCenter.X); Put(TEXT("CenterY"),Dab.GridCenter.Y);
            Put(TEXT("Radius"),Dab.RadiusCells); Put(TEXT("Strength"),Dab.Strength);
            Put(TEXT("TargetHeight"),Dab.TargetHeight); Put(TEXT("Mode"),Dab.Mode);
        }
        FString Error;
        if (!Scripted->ExecuteBatch(MoveTemp(Batch),Error)) UE_LOG(LogTemp, Error, TEXT("Dream ground dispatch: %s"), *Error);
        return;
    }
    if (!Resource || !ActiveProgram.IsValid() || Dabs.IsEmpty()) return;
    ENQUEUE_RENDER_COMMAND(DreamBrushDispatch)(
        [Resource, Size, Dabs, Program = ActiveProgram](FRHICommandListImmediate& Cmd)
        {
            const FTextureRHIRef RHITexture = Resource->GetRenderTargetTexture();
            if (!RHITexture) return;
            FRDGBuilder Graph(Cmd);
            FRDGTextureRef Texture = RegisterExternalTexture(Graph, RHITexture, TEXT("Dream.Ground"));
            for (const FDreamDab& Dab : Dabs)
            {
                if (!(Dab.RadiusCells > 0) || Dab.GridCenter.ContainsNaN() || !FMath::IsFinite(Dab.RadiusCells)) continue;
                const int32 X = FMath::Max(0, FMath::FloorToInt(Dab.GridCenter.X - Dab.RadiusCells));
                const int32 Y = FMath::Max(0, FMath::FloorToInt(Dab.GridCenter.Y - Dab.RadiusCells));
                const int32 MaxX = FMath::Min(Size - 1, FMath::CeilToInt(Dab.GridCenter.X + Dab.RadiusCells));
                const int32 MaxY = FMath::Min(Size - 1, FMath::CeilToInt(Dab.GridCenter.Y + Dab.RadiusCells));
                if (X > MaxX || Y > MaxY) continue;
                const int32 Width = MaxX - X + 1;
                const int32 Height = MaxY - Y + 1;
                const DreamBrush::FConstants Constants = {
                    uint32(X), uint32(Y), uint32(Width), uint32(Height), Dab.GridCenter.X, Dab.GridCenter.Y,
                    Dab.RadiusCells, Dab.Strength, Dab.TargetHeight, uint32(Dab.Mode), 0, 0
                };
                FUniformBufferRHIRef CB = RHICreateUniformBuffer(&Constants, Program->ConstantLayout, UniformBuffer_SingleFrame);
                for (const FDreamBrushKernel& Kernel : Program->Kernels)
                {
                    auto* Params = Graph.AllocParameters<DreamBrush::FPassParameters>();
                    Params->Surface = Graph.CreateUAV(Texture);
                    const FIntVector Groups = FComputeShaderUtils::GetGroupCount(FIntVector(Width, Height, 1), Kernel.GroupSize);
                    Graph.AddPass(RDG_EVENT_NAME("Dream.Brush.%s", *Kernel.Name), Params, ERDGPassFlags::Compute,
                        [Kernel, Params, Groups, CB](FRHIComputeCommandList& RHICmdList)
                        {
                            SetComputePipelineState(RHICmdList, Kernel.Shader);
                            FRHIBatchedShaderParameters& Bindings = RHICmdList.GetScratchShaderParameters();
                            Bindings.SetShaderUniformBuffer(Kernel.BrushSlot, CB);
                            Bindings.SetUAVParameter(Kernel.SurfaceSlot, Params->Surface->GetRHI());
                            RHICmdList.SetBatchedShaderParameters(Kernel.Shader, Bindings);
                            RHICmdList.DispatchComputeShader(Groups.X, Groups.Y, Groups.Z);
                        });
                }
            }
            Graph.SetTextureAccessFinal(Texture, ERHIAccess::SRVMask);
            Graph.Execute();
        });
}

void FDreamBrushGPU::Upload(UTextureRenderTarget2D* Surface, int32 Size, const TArray<FVector2f>& Cells)
{
    check(IsInGameThread());
    FTextureRenderTargetResource* Resource = DreamBrush::GetSurface(Surface, Size);
    if (!Resource || Cells.Num() != int64(Size) * Size) return;
    TArray<FVector4f> Pixels;
    Pixels.Reserve(Cells.Num());
    for (const FVector2f& Cell : Cells) Pixels.Emplace(Cell.X, Cell.Y, 0.0f, 1.0f);
    ENQUEUE_RENDER_COMMAND(DreamBrushUpload)(
        [Resource, Size, Pixels = MoveTemp(Pixels)](FRHICommandListImmediate& Cmd) mutable
        {
            const FTextureRHIRef RHITexture = Resource->GetRenderTargetTexture();
            if (!RHITexture) return;
            FRDGBuilder Graph(Cmd);
            FRDGTextureRef Texture = RegisterExternalTexture(Graph, RHITexture, TEXT("Dream.Ground"));
            auto* Params = Graph.AllocParameters<DreamBrush::FUploadParameters>();
            Params->Surface = Texture;
            Graph.AddPass(RDG_EVENT_NAME("Dream.Upload"), Params, ERDGPassFlags::Copy,
                [Texture, Size, Pixels = MoveTemp(Pixels)](FRHICommandList& RHICmdList)
                {
                    RHICmdList.UpdateTexture2D(Texture->GetRHI(), 0, FUpdateTextureRegion2D(0, 0, 0, 0, Size, Size),
                        Size * sizeof(FVector4f), reinterpret_cast<const uint8*>(Pixels.GetData()));
                });
            Graph.SetTextureAccessFinal(Texture, ERHIAccess::SRVMask);
            Graph.Execute();
        });
}

struct FDreamSnapshotRequest
{
    // The render thread owns Download and publishes Cells before setting bReady.
    TUniquePtr<FRHIGPUTextureReadback> Download;
    TAtomic<bool> bReady{false};
    TAtomic<bool> bPollQueued{false};
    TArray<FVector2f> Cells;
    TFunction<void(TArray<FVector2f>&&)> OnReady;
    FIntRect Rect = FIntRect(0, 0, 0, 0);

    void Resolve_RenderThread(FRHICommandListImmediate& Cmd, bool bWait)
    {
        if (!bReady.Load() && Download)
        {
            if (bWait) Download->Wait(Cmd, Download->GetLastCopyGPUMask());
            if (!bWait && !Download->IsReady())
            {
                bPollQueued.Store(false);
                return;
            }
            int32 Pitch = 0;
            int32 MappedHeight = 0;
            const FVector4f* Pixels = static_cast<const FVector4f*>(Download->Lock(Pitch, &MappedHeight));
            const int32 Width = Rect.Width();
            const int32 Height = Rect.Height();
            if (Pixels && Pitch >= Width && MappedHeight >= Height)
            {
                Cells.SetNumUninitialized(Width * Height);
                for (int32 Y = 0; Y < Height; ++Y)
                {
                    for (int32 X = 0; X < Width; ++X)
                    {
                        const FVector4f& Pixel = Pixels[Y * Pitch + X];
                        Cells[Y * Width + X] = FVector2f(Pixel.X, Pixel.Y);
                    }
                }
            }
            if (Pixels) Download->Unlock();
            Download.Reset();
        }
        bReady.Store(true);
        bPollQueued.Store(false);
    }
};

struct FDreamSnapshotQueue
{
    TArray<TSharedPtr<FDreamSnapshotRequest, ESPMode::ThreadSafe>> Requests;
    bool bTickerActive = false;

    void DeliverReady_GameThread()
    {
        while (!Requests.IsEmpty() && Requests[0]->bReady.Load())
        {
            auto Head = Requests[0];
            Requests.RemoveAt(0, 1, EAllowShrinking::No);
            Head->OnReady(MoveTemp(Head->Cells));
        }
    }
};

void FDreamBrushGPU::ReadbackRegion(UTextureRenderTarget2D* Surface, int32 Size, FIntRect Rect, TFunction<void(TArray<FVector2f>&&)>&& OnReady)
{
    check(IsInGameThread());
    if (!OnReady) return;
    if (!Snapshots) Snapshots = MakeShared<FDreamSnapshotQueue, ESPMode::ThreadSafe>();
    const auto Queue = Snapshots;
    const auto Request = MakeShared<FDreamSnapshotRequest, ESPMode::ThreadSafe>();
    Request->Rect = Rect;
    Request->OnReady = MoveTemp(OnReady);
    Queue->Requests.Add(Request);
    FTextureRenderTargetResource* Resource = DreamBrush::GetSurface(Surface, Size);
    if (Resource && Rect.Min.X >= 0 && Rect.Min.Y >= 0 && Rect.Max.X <= Size && Rect.Max.Y <= Size &&
        Rect.Width() > 0 && Rect.Height() > 0)
    {
        ENQUEUE_RENDER_COMMAND(DreamEnqueueSnapshot)(
            [Resource, Request](FRHICommandListImmediate& Cmd)
            {
                const FTextureRHIRef RHITexture = Resource->GetRenderTargetTexture();
                if (!RHITexture)
                {
                    Request->bReady.Store(true);
                    return;
                }
                Request->Download = MakeUnique<FRHIGPUTextureReadback>(TEXT("Dream.GroundSnapshot"));
                FRDGBuilder Graph(Cmd);
                FRDGTextureRef Texture = RegisterExternalTexture(Graph, RHITexture, TEXT("Dream.Ground"));
                const FIntRect& Region = Request->Rect;
                AddEnqueueCopyPass(Graph, Request->Download.Get(), Texture,
                    FResolveRect(Region.Min.X, Region.Min.Y, Region.Max.X, Region.Max.Y));
                Graph.SetTextureAccessFinal(Texture, ERHIAccess::SRVMask);
                Graph.Execute();
            });
    }
    else
    {
        Request->bReady.Store(true);
    }
    if (Queue->bTickerActive) return;
    Queue->bTickerActive = true;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Queue](float)
    {
        Queue->DeliverReady_GameThread();
        if (Queue->Requests.IsEmpty())
        {
            Queue->bTickerActive = false;
            return false;
        }
        const auto Head = Queue->Requests[0];
        if (!Head->bPollQueued.Exchange(true))
        {
            ENQUEUE_RENDER_COMMAND(DreamPollSnapshot)([Head](FRHICommandListImmediate& Cmd)
            {
                Head->Resolve_RenderThread(Cmd, false);
            });
        }
        return true;
    }));
}

void FDreamBrushGPU::FinishReadbacks()
{
    check(IsInGameThread());
    if (!Snapshots || Snapshots->Requests.IsEmpty()) return;
    const auto Queue = Snapshots;
    ENQUEUE_RENDER_COMMAND(DreamFinishSnapshots)([Requests = Queue->Requests](FRHICommandListImmediate& Cmd)
    {
        // A same-frame undo/save may arrive before the copy has reached the GPU queue.
        // D3D12's fence Wait only waits on its sync point; submit before waiting so the
        // pending signal can be executed while the game thread is waiting for this command.
        if (Requests.ContainsByPredicate([](const auto& Request)
            { return !Request->bReady.Load() && Request->Download && !Request->Download->IsReady(); }))
        {
            Cmd.SubmitAndBlockUntilGPUIdle();
        }
        for (const auto& Request : Requests) Request->Resolve_RenderThread(Cmd, true);
    });
    FlushRenderingCommands();
    Queue->DeliverReady_GameThread();
}
