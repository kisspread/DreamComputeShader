# The .dcomp language

One unit produces a validated plan. Each execution receives a trigger, parameters, optional uploads and named resources. The same program can back several independent states.

## First unit

```text
pipeline Hello {
    state Values : buffer<float>(capacity=65);
    param Scale : float = 2;
    hlslfun Fill {
        threads=(32,1,1);
        write Result : buffer<float>;
        param Factor : float;
        hlsl="""Result[Index] = Factor * float(Index);""";
    }
    on init {
        pass WriteValues {
            run=Fill;
            over=elements(Values);
            Result=Values;
            Factor=Scale;
        }
    }
}
```

The last of three groups has one active element. Inline code receives an automatic tail guard. The last value is 128. For a full external function, use `source=file("File.hlsl"); entry=Main;` and handle bounds in HLSL. Group barriers belong in a full entry where every lane reaches them.

## Storage

Declare host-provided read-only inputs, persistent state or scratch data with `input`, `state` and `temp`. A scratch read requires a preceding write in the same event. Use `readwrite` for a single in-place binding. A separate read and write to the same storage in one pass is rejected. Record fields are 32-bit scalars or vectors. A DreamInstance has three float4 fields in order, Position, Rotation and Scale. Position.w controls visibility.

Textures accept fixed dimensions. External textures must be bound by a host. `texture3d` is a read-only volume input. The third dimension of `texture2darray` can use `batch`, from 1 to 2048. The backend checks real RHI limits. Half textures use full precision shader views and half storage.

## Events and outputs

A pass names a kernel, a domain and a complete port mapping. Domains include one, fixed, elements, groups, range and rect. Range and rect receive a host-provided dirty domain. elements(counter) selects a bounded item count and groups(counter) selects a bounded group count. The two have different thread semantics. Each trigger runs its selected passes in declaration order. Inline kernels cannot assume neighboring threads participate.

Use [Crowd](../../DreamSource/Compute/Crowd.dcomp) to see a counter, events and instance output, [ArchWorkshop](../../DreamSource/Compute/ArchWorkshop.dcomp) for indexed triangles and [SplineStairs](../../DreamSource/Compute/SplineStairs.dcomp) for dirty ranges. Use [the Chinese reference](../PipelineLanguage.md) for additional binding examples.
