# Runtime and state

An actor owns a simulation clock and bindings. Its source can outlive individual instances. At the native boundary the three key objects are [FDreamPipelinePlan](../../Source/DreamComputeShader/Public/DreamPipelineLanguage.h), [FDreamPipelineGPU](../../Source/DreamComputeShader/Public/DreamPipelineGPU.h) and [ADreamPipelineActor](../../Source/DreamComputeShader/Public/DreamPipelineActor.h).

## Program lifecycle

1. Resolve the source and read its imports. The front end validates the file before any GPU allocation. A failed check leaves the previous output plan intact.
2. Compile and reflect the HLSL. A successful program contains immutable kernels and the execution plan. An individual GPU instance owns its allocation state and event queue.
3. On the game thread, supply a named invocation. The render thread translates it into Render Dependency Graph passes, including indirect argument construction and counter clamping when necessary.
4. A state resource retains its contents between invocations. A temp resource has an invocation-local lifetime. Mesh and instance consumers use GPU-resident buffers. Event outputs read back only when requested.

The actor path shares a program for the same resolved source and batch size within the running process. The registry holds weak references. Resources are released when the last instance and queued work let go. Editor directory watches cover the importing .dcomp and external HLSL. An edit is coalesced before checking. The runtime game has no periodic source reparse. Native callers can use LoadSharedFile for one-shot acquisition of shared code, CreateInstance for more state, AdoptProgram to switch a compatible program, or LoadFile for a fresh read. Native callers decide when to adopt a new revision.

## Clock

Trigger work with StepSimulation, AdvanceSimulation or RunCustomEvent. FixedStepHz=0 forwards the elapsed time. A positive value runs discrete steps. MaxCatchUpSteps bounds a frame's work. DroppedSimulationSeconds records the whole steps discarded after that cap. If your model needs lossless time accounting, run an authoritative clock in the host and explicitly submit the required work. The RECLAIM network uses this pattern.

A change in code updates ProgramHash. A change in persistent schema updates LayoutHash. A compatible reload retains GPU state. An incompatible layout requires a reset or a caller-supplied migration. Preview probes use separate state. Saving a map does not serialize arbitrary GPU buffers.

## Scene bindings

Inputs can include read-only textures or volumes, host textures and arrays, scalar overrides, dirty spans and byte uploads. Keep referenced texture objects alive until work has been submitted. The backend checks dimensions and views. A renderer cannot infer individual collision bodies, navigation agents or network ownership from GPU instances. Arrange bounding volumes, gameplay and lifetime separately.
