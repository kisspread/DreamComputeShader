# Using DCS from C++

Add `"DreamComputeShader"` to the dependencies of the module that consumes its public headers. Keep example game modes and editor dependencies out of runtime callers. Call GPU instance methods on the game thread in a rendering process.

```cpp
#include "DreamPipelineGPU.h"

bool WriteScale(FDreamPipelineGPU& Instance, double Scale, FString& Error)
{
    FDreamPipelineInvocation Init;
    Init.Trigger = TEXT("init");
    Init.Scalars.Add(TEXT("Scale"), Scale);
    return Instance.Execute(Init, Error);
}

bool CreatePair(FDreamPipelineGPU& Left, FDreamPipelineGPU& Right, FString& Error)
{
    FDreamPipelineGPU Program;
    if (!Program.LoadFile(TEXT("plugin:Basics/Hello.dcomp"), Error)) return false;
    Left = Program.CreateInstance();
    Right = Program.CreateInstance();
    return WriteScale(Left, 2, Error) && WriteScale(Right, 3, Error);
}
```

Multiple owners can also call LoadSharedFile with the same source identifier and batch size. Owners reuse compiled code and keep independent state, even when their counters occupy different ranges of one GPU allocation. A native caller explicitly reacquires a changed source, and level actors already handle this automatically in the editor.

Keep Left and Right on the owner. At index 64 they contain 128 and 192 respectively. Updating one leaves the other unchanged. For CPU-only validation use `DreamCompute::CheckFile` with [FDiagnostic](../../Source/DreamComputeShader/Public/DreamComputeDiagnostics.h). For integration with a specific event choose an invocation trigger matching the source and bind the required parameters.

## Submitting independent pipelines

Call ExecuteTogether once when a game-thread loop has one invocation for each independent pipeline. Collect only changed instances. The following example advances pipelines with the same tick trigger.

```cpp
bool TickSet(TArray<FDreamPipelineGPU>& Instances, FString& Error)
{
    TArray<FDreamPipelineCall> Calls;
    Calls.Reserve(Instances.Num());
    for (auto& Owner : Instances)
    {
        FDreamPipelineInvocation Tick;
        Tick.Trigger = TEXT("tick");
        Calls.Emplace(Owner, MoveTemp(Tick));
    }
    return FDreamPipelineGPU::ExecuteTogether(MoveTemp(Calls), Error);
}
```

A call stores a pointer to its owner. Keep owners alive at stable addresses until ExecuteTogether returns. Distinct programs may participate. Each render state may occur once, even if two C++ objects reference it. Use ExecuteBatch for multiple ordered steps of one owner. Existing Execute calls still submit immediately. No changes to .dcomp sources are required.

An empty group succeeds. A game-thread validation error identifies the zero-based call index and rejects the entire group before recording any work or reserving event delivery. Once accepted, the render command retains the compiled programs and states. A successful return means the jobs are queued. Render-time failures such as a missing streamed texture can still occur. Event order is per owner. Use separate submissions for dependencies on external work between calls.

## Reading counters

For a counter on the render thread, use `FindSRV_RenderThread(Name)` to get a single-element view. `FindPooled_RenderThread` and `FindBuffer_RenderThread` return the backing allocation, which can contain counters from other instances. Retain the owning render state through the queued use. A raw buffer reference by itself does not reserve its subrange. Never clear the entire allocation or use its pointer alone as a counter identity. Use the logical offset for RDG reads and buffer copies, including a triangle mesh's IndexCount.

```cpp
auto* Buffer = Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Name));
const uint32 Offset = State->GetBufferOffset_RenderThread(Name);
auto* Count = Graph.CreateSRV(FRDGBufferSRVDesc(Buffer, Offset, 1));
```

| Need | Public interface |
|---|---|
| Resolve a provider or project unit | [DreamCompute::Sources](../../Source/DreamComputeShader/Public/DreamComputeSources.h) |
| Default host with spline, parameters, mesh slots and events | [ADreamPipelineActor](../../Source/DreamComputeShader/Public/DreamPipelineActor.h) |
| Supply changed input records and ranges | Override GatherSceneInputs |
| Bind textures before init, tick, changed and custom work | Override BindSimulationResources |
| Render a displaced sheet | [ADreamGridSurface](../../Source/DreamComputeShader/Public/DreamGridSurface.h) |
| Attach a circuit or read a bed | [IDreamWaterProvider](../../Source/DreamComputeShader/Public/Adapters/DreamWaterProvider.h) |
| Inspect a buffer or one texture slice | SnapshotSync or SnapshotTextureSync. Both introduce a fence |
| Request occasional gameplay events | RequestNextEvents, OnGPUEvent or FDreamPipelineInvocation.Events |

The optional water interface uses an Unreal modular feature. Check for a provider before looking up a class. The reservoir component can expose a circuit to a custom driver. Return true from DriveCircuit only when the caller owns the clock. The default driver then skips its own step. Amounts are litres, rates are litres per second and positions use Unreal centimetres.
