#include "DreamInstanceComponent.h"

#include "DreamPipelineGPU.h"
#include "Scene/DreamSceneHistory.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GlobalShader.h"
#include "GPUSceneWriter.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "InstanceDataSceneProxy.h"
#include "NaniteSceneProxy.h"
#include "PrimitiveSceneDesc.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "ShaderParameterStruct.h"

namespace
{
class FDreamPrepareSceneWriteCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FDreamPrepareSceneWriteCS);
    SHADER_USE_PARAMETER_STRUCT(FDreamPrepareSceneWriteCS, FGlobalShader);
public:
    class FFixedCount : SHADER_PERMUTATION_BOOL("DCS_FIXED_COUNT");
    using FPermutationDomain = TShaderPermutationDomain<FFixedCount>;
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, Capacity)
        SHADER_PARAMETER(uint32, MaxSourceRows)
        SHADER_PARAMETER(uint32, DirtyStart)
        SHADER_PARAMETER(uint32, DirtyStop)
        SHADER_PARAMETER(uint32, InitializeAllSlots)
        SHADER_PARAMETER(uint32, HistoryBase)
        SHADER_PARAMETER(uint32, ResetHistory)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, LiveCount)
        SHADER_PARAMETER(uint32, DispatchBase)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, PriorCount)
    END_SHADER_PARAMETER_STRUCT()
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& P, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(P, Env);
        Env.SetDefine(TEXT("DCS_PAGED_HISTORY"), 1);
        Env.SetDefine(TEXT("DCS_INDIRECT_HISTORY"), 1);
    }
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return UseGPUScene(P.Platform) && IsFeatureLevelSupported(P.Platform, ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FDreamPrepareSceneWriteCS, "/DreamCompute/Private/WriteInstanceScene.usf", "PrepareWrite", SF_Compute);

class FDreamWriteSceneCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FDreamWriteSceneCS);
    SHADER_USE_PARAMETER_STRUCT(FDreamWriteSceneCS, FGlobalShader);
public:
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(uint32, DreamPrimitiveId)
        SHADER_PARAMETER(uint32, PayloadFlags)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<DreamInstanceRow>, Instances)
        SHADER_PARAMETER(uint32, HistoryBase)
        SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Ranges)
        RDG_BUFFER_ACCESS(DispatchArgs, ERHIAccess::IndirectArgs)
#if ENABLE_SCENE_DATA_DX11_UB_ERROR_WORKAROUND
        SHADER_PARAMETER_STRUCT_INCLUDE(FGPUSceneWriterParameters, Writer)
#else
        SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FGPUSceneWriterUniformParameters, GPUSceneWriterUB)
#endif
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& P)
    {
        return FDreamPrepareSceneWriteCS::ShouldCompilePermutation(P);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& P, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(P, Env);
        Env.SetDefine(TEXT("VF_SUPPORTS_PRIMITIVE_SCENE_DATA"), 1);
        Env.SetDefine(TEXT("DCS_PAGED_HISTORY"), 1);
        Env.SetDefine(TEXT("DCS_INDIRECT_HISTORY"), 1);
    }
};
IMPLEMENT_GLOBAL_SHADER(FDreamWriteSceneCS, "/DreamCompute/Private/WriteInstanceScene.usf", "WriteScene", SF_Compute);
}

TSharedRef<FDreamSceneOutputHistory, ESPMode::ThreadSafe> FDreamPipelineRenderState::AcquireHistory_GameThread()
{
    check(IsInGameThread());
    auto Lease = MakeShared<FDreamSceneOutputHistory, ESPMode::ThreadSafe>();
    HistoryPages.RemoveAllSwap([](const auto& Page) { return !Page.IsValid(); });
    int32 Slot = 0;
    for (auto& WeakPage : HistoryPages)
    {
        auto Page = WeakPage.Pin();
        if (!Page) continue;
        Slot = Page->Owners.IndexOfByPredicate([](const auto& Owner) { return !Owner.IsValid(); });
        if (Slot == INDEX_NONE) Slot = Page->Owners.Num();
        if (uint32(Slot) >= FDreamSceneHistoryPage::Slots) continue;
        Lease->Page = Page;
        break;
    }
    if (!Lease->Page)
    {
        Lease->Page = MakeShared<FDreamSceneHistoryPage, ESPMode::ThreadSafe>();
        HistoryPages.Add(Lease->Page);
        Slot = 0;
    }
    if (Slot == Lease->Page->Owners.Num()) Lease->Page->Owners.AddDefaulted();
    Lease->Page->Owners[Slot] = Lease;
    Lease->Base = Slot * FDreamSceneHistoryPage::Words;
    return Lease;
}

FRDGBufferRef FDreamSceneOutputHistory::Register(FRDGBuilder& Graph)
{
    if (Page->Buffer) return Graph.RegisterExternalBuffer(Page->Buffer);
    auto* Buffer = Graph.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc(
        (FDreamSceneHistoryPage::Words + FDreamSceneHistoryPage::DispatchWords) * FDreamSceneHistoryPage::Slots), TEXT("Dream.SceneWriteHistory"));
    Page->Buffer = Graph.ConvertToExternalBuffer(Buffer);
    return Buffer;
}

FRDGBufferRef FDreamSceneOutputHistory::Prepare(FRDGBuilder& Graph, FRDGBufferSRVRef LiveCount, uint32 Capacity, uint32 MaxRows,
    uint32 First, uint32 Stop, bool bNewProxy)
{
    FRDGBufferRef Previous = Register(Graph);
    auto* Plan = Graph.AllocParameters<FDreamPrepareSceneWriteCS::FParameters>();
    Plan->Capacity = Capacity;
    Plan->MaxSourceRows = MaxRows;
    Plan->DirtyStart = First;
    Plan->DirtyStop = Stop;
    Plan->InitializeAllSlots = bNewProxy ? 1u : 0u;
    Plan->HistoryBase = Base;
    Plan->ResetHistory = bInitialized ? 0u : 1u;
    bInitialized = true;
    Plan->LiveCount = LiveCount;
    Plan->PriorCount = Graph.CreateUAV(Previous, PF_R32_UINT);
    Plan->DispatchBase = DispatchOffset() / sizeof(uint32);
    FDreamPrepareSceneWriteCS::FPermutationDomain Permutation;
    Permutation.Set<FDreamPrepareSceneWriteCS::FFixedCount>(LiveCount == nullptr);
    const TShaderMapRef<FDreamPrepareSceneWriteCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel), Permutation);
    FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Dream.PrepareInstanceWrite"), Shader, Plan, FIntVector(1,1,1));
    return Previous;
}

UDreamInstanceComponent::UDreamInstanceComponent()
{
    SetMobility(EComponentMobility::Movable);
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCanEverAffectNavigation(false);
    // These engine features require per-instance transforms available on the CPU.
    bAffectDynamicIndirectLighting = false;
    bAffectDistanceFieldLighting = false;
    bVisibleInRayTracing = false;
}

void UDreamInstanceComponent::SetInstanceSource(TSharedPtr<FDreamPipelineRenderState, ESPMode::ThreadSafe> State,
    FName Instances, FName Count, int32 Capacity, const FBox& LocalBounds)
{
    check(IsInGameThread());
    Capacity = State && !Instances.IsNone() && LocalBounds.IsValid ? FMath::Max(0, Capacity) : 0;
    const bool bSizeChanged = Slots != Capacity;
    const bool bSourceChanged = Source != State || Instances != InstanceName || Count != CountName;
    const bool bBoundsChanged = OutputBounds != LocalBounds;
    Source = MoveTemp(State);
    Slots = Capacity;
    InstanceName = Instances;
    CountName = Count;
    OutputBounds = LocalBounds;

    if (bSizeChanged || bSourceChanged || !History)
    {
        History.Reset();
        if (Source && Slots > 0) History = Source->AcquireHistory_GameThread();
        bRefreshProxy.Store(true);
        RefreshInstances();
    }
    if (bSizeChanged || bBoundsChanged)
    {
        UpdateBounds();
        MarkRenderStateDirty();
    }
}

void UDreamInstanceComponent::RefreshInstances(int32 FirstSlot, int32 NumSlots)
{
    check(IsInGameThread());
    if (NumSlots < 0 || Slots == 0) return;
    const int32 Start = FMath::Clamp(FirstSlot, 0, Slots);
    const int32 End = int32(FMath::Clamp<int64>(int64(FirstSlot) + NumSlots, Start, Slots));
    DirtyFirst = FMath::Min(DirtyFirst, Start);
    DirtyEnd = FMath::Max(DirtyEnd, End);
}

void UDreamInstanceComponent::OnRegister()
{
    Super::OnRegister();
    if (!PreRender.IsValid())
        PreRender = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddUObject(this, &UDreamInstanceComponent::Publish);
}

void UDreamInstanceComponent::OnUnregister()
{
    FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.Remove(PreRender);
    PreRender.Reset();
    Super::OnUnregister();
}

void UDreamInstanceComponent::CreateRenderState_Concurrent(FRegisterComponentContext* Context)
{
    Super::CreateRenderState_Concurrent(Context);
    bRefreshProxy.Store(true);
}

void UDreamInstanceComponent::SendRenderTransform_Concurrent()
{
    Super::SendRenderTransform_Concurrent();
    bRefreshProxy.Store(true);
}

FBoxSphereBounds UDreamInstanceComponent::CalcBounds(const FTransform& LocalToWorld) const
{
    if (OutputBounds.IsValid) return FBoxSphereBounds(OutputBounds).TransformBy(LocalToWorld);
    return FBoxSphereBounds(ForceInit).TransformBy(LocalToWorld);
}

FPrimitiveSceneProxy* UDreamInstanceComponent::CreateSceneProxy()
{
    if (Slots == 0 || !Source || !GetStaticMesh() || !GetScene() || !UseGPUScene(GetScene()->GetShaderPlatform()))
        return nullptr;
    return Super::CreateSceneProxy();
}

FPrimitiveSceneProxy* UDreamInstanceComponent::CreateStaticMeshSceneProxy(Nanite::FMaterialAudit& Materials, bool bCreateNanite)
{
    FInstanceSceneDataBuffers GpuInstances(true);
    const FInstanceSceneDataBuffers::FAccessTag Edit(PointerHash(this));
    auto View = GpuInstances.BeginWriteAccess(Edit);
    GpuInstances.SetPrimitiveLocalToWorld(GetRenderMatrix(), Edit);
    View.NumInstancesGPUOnly = Slots;
    View.InstanceLocalBounds.Add(GetStaticMesh()->GetBounds());
    GpuInstances.EndWriteAccess(Edit);
    GpuInstances.ValidateData();

    FInstancedStaticMeshSceneProxyDesc Desc;
    Desc.InitializeFromStaticMeshComponent(this);
    Desc.InstanceDataSceneProxy = MakeShared<FInstanceDataSceneProxy, ESPMode::ThreadSafe>(MoveTemp(GpuInstances));
    Desc.bUseGpuLodSelection = true;
    if (bCreateNanite) return ::new Nanite::FSceneProxy(Materials, Desc);
    return ::new FInstancedStaticMeshSceneProxy(Desc, GetScene()->GetFeatureLevel());
}

void UDreamInstanceComponent::Publish(UWorld* World)
{
    if (World != GetWorld() || !Source || !SceneProxy || !History || Slots == 0) return;
    const bool bNewProxy = bRefreshProxy.Exchange(false);
    if (History->bRetry.Exchange(false) || bNewProxy) RefreshInstances();
    if (DirtyFirst == MAX_int32) return;

    const uint32 First = FMath::Clamp(DirtyFirst, 0, Slots);
    const uint32 Stop = FMath::Clamp(DirtyEnd, int32(First), Slots);
    DirtyFirst = MAX_int32;
    DirtyEnd = 0;

    FPrimitiveSceneDesc Target;
    Target.SceneProxy = SceneProxy;
    PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
    GetScene()->UpdatePrimitiveInstancesFromCompute(&Target, FGPUSceneWriteDelegate::CreateLambda(
        [Data=Source, Prev=History, RowsName=InstanceName, LiveName=CountName, Capacity=uint32(Slots), First, Stop, bNewProxy]
        (FRDGBuilder& Graph, const FGPUSceneWriteDelegateParams& Scene)
        {
            const TRefCountPtr<FRDGPooledBuffer> Rows = Data->FindPooled_RenderThread(RowsName);
            TRefCountPtr<FRDGPooledBuffer> Counts;
            if (!LiveName.IsNone()) Counts = Data->FindPooled_RenderThread(LiveName);
            const bool bValid = Rows && Rows->Desc.BytesPerElement == 48 &&
                (LiveName.IsNone() || (Counts && Counts->Desc.BytesPerElement == 4 && Counts->Desc.NumElements > 0));
            const uint32 MaxRows = bValid ? FMath::Min(Capacity, Rows->Desc.NumElements) : 0u;
            if (!bValid) Prev->bRetry.Store(true);

            // Hide stale output while a replacement producer is being initialized.
            const FVector4f Dummy[3] = { FVector4f(0), FVector4f(0), FVector4f(0) };
            FRDGBufferRef RowBuffer = bValid ? Graph.RegisterExternalBuffer(Rows)
                : CreateStructuredBuffer(Graph, TEXT("Dream.EmptyInstances"), 48, 1, Dummy, sizeof(Dummy));
            // A fixed output already has its exact length in MaxRows, including the zero-row fallback.
            FRDGBufferSRVRef Live = bValid && Counts ? Graph.CreateSRV(FRDGBufferSRVDesc(
                Graph.RegisterExternalBuffer(Counts), Data->GetBufferOffset_RenderThread(LiveName), 1)) : nullptr;
            FRDGBufferRef Args = Prev->Prepare(Graph, Live, Capacity, MaxRows, First, Stop, bNewProxy);

            auto* Write = Graph.AllocParameters<FDreamWriteSceneCS::FParameters>();
            Write->DreamPrimitiveId = Scene.PersistentPrimitiveId;
            Write->PayloadFlags = Scene.PackedInstanceSceneDataFlags;
            Write->Instances = Graph.CreateSRV(RowBuffer);
            Write->HistoryBase = Prev->Base;
            Write->Ranges = Graph.CreateSRV(FRDGBufferSRVDesc(Args, PF_R32_UINT));
            Write->DispatchArgs = Args;
#if ENABLE_SCENE_DATA_DX11_UB_ERROR_WORKAROUND
            PRAGMA_DISABLE_DEPRECATION_WARNINGS
            Write->Writer = Scene.GPUWriteParams;
            PRAGMA_ENABLE_DEPRECATION_WARNINGS
#else
            Write->GPUSceneWriterUB = Scene.GPUSceneWriterUB;
#endif
            const TShaderMapRef<FDreamWriteSceneCS> Writer(GetGlobalShaderMap(GMaxRHIFeatureLevel));
            // GPU Scene is the externally visible result. The indirect AddPass convenience overload in
            // UE 5.7 only accepts Compute/AsyncCompute, so register this externally visible write explicitly.
            ClearUnusedGraphResources(Writer, Write, { Args });
            Graph.AddPass(RDG_EVENT_NAME("Dream.PublishInstanceRange"), Write, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
                [Writer, Write, Args, Offset=Prev->DispatchOffset()](FRHIComputeCommandList& Cmd)
                {
                    Args->MarkResourceAsUsed();
                    FComputeShaderUtils::DispatchIndirect(Cmd, Writer, *Write, Args->GetIndirectRHICallBuffer(), Offset);
                });
        }));
    PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
}

TArray<int32> UDreamInstanceComponent::InspectLastSceneWrite() const
{
    check(IsInGameThread());
    TArray<int32> Result;
    if (!History) return Result;
    ENQUEUE_RENDER_COMMAND(DreamInspectSceneWrite)([Last=History, &Result](FRHICommandListImmediate& Cmd)
    {
        if (!Last->bInitialized) return;
        FRHIGPUBufferReadback Readback(TEXT("Dream.InspectSceneWrite"));
        FRDGBuilder Graph(Cmd);
        FRDGBufferRef Buffer = Graph.RegisterExternalBuffer(Last->Page->Buffer);
        const uint32 Bytes = (Last->Base + FDreamSceneHistoryPage::Words) * sizeof(uint32);
        AddEnqueueCopyPass(Graph, &Readback, Buffer, Bytes);
        Graph.Execute();
        Cmd.SubmitAndBlockUntilGPUIdle();
        if (const void* Raw = Readback.Lock(Bytes))
        {
            Result.Append(static_cast<const int32*>(Raw) + Last->Base, FDreamSceneHistoryPage::Words);
            Readback.Unlock();
        }
    });
    FlushRenderingCommands();
    return Result;
}
