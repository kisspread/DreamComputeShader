#include "DreamTorchFlowDCS.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "Interfaces/IPluginManager.h"

FTorchFlowDCS::~FTorchFlowDCS()
{
    if (PostActorTick.IsValid()) FWorldDelegates::OnWorldPostActorTick.Remove(PostActorTick);
}

bool FTorchFlowDCS::Initialize(UWorld* World, UTextureRenderTarget2DArray* Target, FString& Error)
{
    OwnerWorld = World;
    Flow = Target;
    Wicks.SetNumZeroed(Target->Slices);
    // Only groups defer dispatch. Solo actors also work in editor-only viewports.
    if (Wicks.Num() > 1)
        PostActorTick = FWorldDelegates::OnWorldPostActorTick.AddSP(AsShared(), &FTorchFlowDCS::AfterActors);
    return Load(Error, false);
}

bool FTorchFlowDCS::Reload(FString& Error)
{
    return Load(Error, true);
}

bool FTorchFlowDCS::Load(FString& Error, bool bReload)
{
    check(IsInGameThread());
    Error.Reset();
    static TMap<int32, TWeakPtr<FDreamPipelineGPU>> Programs;
    const int32 Layers = Wicks.Num();
    TSharedPtr<FDreamPipelineGPU> Candidate = Programs.FindRef(Layers).Pin();
    if (!Candidate || bReload)
    {
        const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
        if (!Plugin) { Error = TEXT("DreamComputeShader plugin missing"); return false; }
        const FString Path = Plugin->GetBaseDir() / TEXT("DreamSource/Compute/TorchFlow/TorchFlow.dcomp");
        FDreamPipelinePlan Plan;
        if (!DreamPipelineLanguage::CompileFile(Path, Plan, Error, Layers)) return false;
        const auto* Output = Plan.FindResource(TEXT("Flow"));
        const auto* Inputs = Plan.FindResource(TEXT("Wicks"));
        if (!Output || Output->Kind != EDreamResourceKind::Texture2DArray || Output->Layers != Layers ||
            Output->ElementType != TEXT("half4") || Output->Size != FIntPoint(256,320) ||
            !Inputs || Inputs->Kind != EDreamResourceKind::Buffer || Inputs->ElementType != TEXT("float4") ||
            Inputs->Capacity != Layers ||
            !Plan.Passes.ContainsByPredicate([](const auto& Pass){return Pass.Trigger == TEXT("tick");}))
        {
            Error = TEXT("Expected Flow[256x320xbatch] half4, Wicks[batch] float4 and a tick event");
            return false;
        }
        Candidate = MakeShared<FDreamPipelineGPU>();
        if (!Candidate->LoadPlan(Plan, Error)) return false;
        UE_LOG(LogTemp,Display,TEXT("TORCH_DCS_COMPILED %s hash=%s layers=%d passes=%d"),
            *Path,*Plan.ProgramHash,Layers,Plan.Passes.Num());
        Programs.Add(Layers, Candidate);
    }
    Prototype = Candidate;
    Solver = Candidate->CreateInstance();
    DispatchError.Reset();
    bLogged = false;
    return true;
}

bool FTorchFlowDCS::Step(int32 Layer, float EndTime, float Dt, FVector2f Drift, int32 Steps, FString& Error)
{
    if (!DispatchError.IsEmpty() || !Prototype || !Wicks.IsValidIndex(Layer))
    {
        Error = DispatchError.IsEmpty() ? TEXT("Missing torch program or layer") : DispatchError;
        return false;
    }
    Wicks[Layer] = FVector4f(EndTime, Dt, Drift.X, Drift.Y);
    PendingSteps = FMath::Max(PendingSteps, Steps);
    return Wicks.Num() > 1 || Dispatch(Error);
}

void FTorchFlowDCS::AfterActors(UWorld* World, ELevelTick, float)
{
    if (World == OwnerWorld.Get() && PendingSteps > 0 && !Dispatch(DispatchError))
        UE_LOG(LogTemp, Error, TEXT("TORCH_DCS_BATCH_FAILED %s"), *DispatchError);
}

bool FTorchFlowDCS::Dispatch(FString& Error)
{
    auto* Target = Flow.Get();
    const int32 Steps = PendingSteps;
    PendingSteps = 0;
    if (!Target) { Error = TEXT("Torch flow array has expired"); return false; }
    TArray<FDreamPipelineInvocation> Batch;
    Batch.Reserve(Steps);
    for (int32 i = 0; i < Steps; ++i)
    {
        auto& Tick = Batch.AddDefaulted_GetRef();
        Tick.Trigger = TEXT("tick");
        Tick.ExternalTextureArrays.Add(TEXT("Flow"), Target);
        auto& Upload = Tick.Uploads.AddDefaulted_GetRef();
        Upload.Name = TEXT("Wicks");
        Upload.Bytes.Reserve(Wicks.Num()*sizeof(FVector4f));
        for (FVector4f Row : Wicks)
        {
            Row.X -= (Steps - 1 - i)*Row.Y;
            Upload.Bytes.Append(reinterpret_cast<const uint8*>(&Row), sizeof(Row));
        }
    }
    if (!Solver.ExecuteBatch(MoveTemp(Batch), Error)) return false;
    if (!bLogged)
    {
        UE_LOG(LogTemp,Display,TEXT("TORCH_DCS_ACTIVE %s %dx%dx%d RGBA16F steps=%d\n%s"), *Target->GetPathName(),
            Target->SizeX, Target->SizeY, Target->Slices, Steps, *Solver.DumpLastSubmission());
        bLogged = true;
    }
    return true;
}
