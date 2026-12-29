# Measuring the right cost

Separate first-load compilation, steady simulation, rendering and readback. A single frame rate hides those costs. Report the device, RHI, viewport, number of active instances, allocated capacity and whether captures were running.

## Core probes

```powershell
./.skill/dcs.ps1 profile plugin:Basics/Ripple.dcomp -Project $project -Steps 64 -Json
./.skill/dcs.ps1 compare plugin:Basics/Hello.dcomp -Project $project -Json
```

The timer places RHI timestamps around the tick batch when supported. cpuSubmitMs covers submission on the calling thread. elapsedMs includes waiting for completion. gpuMs includes queue gaps between timestamps. No compilation, image encoding or numerical readback is inside that interval. resourceBytes is a sum over declarations. Alignment, copies, allocations by the driver, material work and GPU Scene can increase actual use.

A repeatable result needs multiple runs after warm-up. A timestamp is a debugging aid, not a promise for all PCs. The scope of an interval matters more than the number of decimal places.

## Counter and scene history storage

On D3D12 each pipeline instance leases a contiguous range for its persistent counters, including single counters. Instances with the same power-of-two range size share a 64 KiB structured buffer. A range larger than a page gets its own allocation. Only newly allocated pages receive a full clear. Recycled ranges are cleared individually. Each shader binding still sees a single uint, including atomic operations and GetDimensions. A stage that reads and writes different counters uses a temporary copy for its reads to keep the SRV and UAV states separate. Temporary counters keep their original lifetime. Other RHIs keep separate counter allocations.

An instance output owns a six-word history slot. Different components have different slots even when they render the same rows. The same 64 KiB page holds the matching indirect dispatch triplets, each aligned to 16 bytes. The page fits 1,638 outputs. The writer reads its ranges from the history record. A fixed output uses the shader's MaxSourceRows parameter and needs no count upload. When a slot is reused its first write starts a new history. Independent pipeline instances can share a page. The component and its queued render work retain the lease. The pool holds weak references to pages, so the final release returns the allocation to RDG. A graph may overlap writes to disjoint slots. Another write to the same slot starts a new ordered set.

Run the RHI preset and inspect the PackedStorage entry in index.json. It compares the D3D12 allocation requirements of four counters and 22 output histories with the same number of independent buffers held at once. The numbers cover these resources only. Heap reuse, outstanding GPU work, temporary resources and other editor allocations affect process-wide residency.

## Indirect work

A compute batch uses one indirect buffer. Commands can be reused within that batch while the counter, group width and limit are unchanged. Uploading or writing a counter invalidates its entries. Temporary counters start fresh on each invocation.

D3D12 triangle meshes store the five draw words after the packed tangents when a 32-byte-aligned command fits in the same allocation. Meshes without enough space use slots on 64 KiB argument pages shared across pipeline instances (2,048 slots per page). If only one mesh in the entire pool needs a fallback slot, one draw page is still required. Other RHIs use the separate pages. A new output never reuses a slot that a scene proxy is still holding.

Run the All preset on Windows D3D12 and look for `DreamComputeShader.Indirect.Costs` in the JSON report. Prepare22 times preparation for 22 fixed outputs, excluding the GPU Scene write. Publish8 times conversion of eight arch meshes, excluding rasterization. Each reports 21 samples of 12 repetitions after warmup. Indirect64Queue measures 32 invocations of two alternating dispatches with stable counts. The paired Arch24 tests alternate a dedicated argument buffer and an inline command in the same process, with 24 separate regenerations per sample. Queue timestamps include submission gaps. Compare repeated runs and note device clocks and other workloads. Memory figures describe the tested buffers, not process residency.

## Measuring many independent pipelines

On Windows D3D12 run the All preset and inspect DreamComputeShader.Pages.Scale in index.json. It exercises 128 then 1,024 live instances with two counters, one history record and one mesh whose tangents fill a page. It deduplicates GPU addresses and queries D3D12 allocation sizes. The total includes all persistent input, state and mesh buffers in this fixture. It excludes the transient graph, driver heaps and readbacks. Pipelines with inline draw arguments need no draw page.

Each timing series discards three warmup samples and reports 15 observations in microseconds. The tick_queue interval covers separate Execute calls and includes submission gaps. The prepare and publish intervals measure the history preparation and mesh conversion passes in separate render graphs. They exclude rasterization. Each instance's live count and indexed draw count are read back after timing. PageReuse verifies a recycled range after queued work, neighboring counts and a page boundary.

For an in-process layout control, pass -DcsPagePair to the D3D12 editor while running the Pages.Scale test. The private_prepare and private_publish samples use the same geometry and shaders with individual counter buffers, history pages and draw pages. Each sample alternates the order. The allocation summary excludes the extra control allocations. This comparison isolates the two publication passes and does not replay the old pipeline CPU code.

## Cross-instance submission

The road and river-bank builders collect changed chunks and call ExecuteTogether before publishing their components. One render command owns the group. Each RDG graph handles at most 256 instances, with earlier splits based on estimated temporary storage, uploads and graph size. The 64 MiB scratch estimate is a grouping heuristic. A single large job can run alone. D3D12 can clamp terminal counters once per shared page before publishing meshes. Intermediate consumers, external textures and event readbacks keep their original ordering.

Pages.Scale alternates individual and grouped submissions of the same instances. The DCS_SUBMIT lines give microsecond percentiles after three warmups and 15 observations per path. cpu_game includes building the call list and enqueueing. cpu_render_span measures the render-thread interval between commands and can include idle time. gpu_queue spans the two graphics queue timestamps and includes submission gaps. cpu_to_gpu_complete is host wall time through the test fence. These spans overlap. The fence belongs only to the benchmark.

In a development test editor, -DcsJobsPerGraph=32 overrides the graph cap (1 to 256). -DcsGraphTimes enables seven additional diagnostic replays. DCS_GRAPHS sums timestamp pairs inside the graphs to exclude inter-graph gaps. The extra marker passes influence these numbers, especially for very small graphs.

## Fusing identical kernels

ExecuteTogether can combine consecutive instances of a compiled program on D3D12. The last direct inline pass must match by program, pass and extent. The input and thread-group Z dimensions must be one. DCS generates an optional variant on the first qualifying group, retains it with the compiled program, and uses dispatch Z to select a set of independent buffer views and constants. The user kernel sees its original local IDs, origin, extent and scalar parameters. Keep like instances adjacent. Reuse a compiled template through CreateInstance or LoadSharedFile to avoid redundant variants.

The width is 2, 4 or 8 according to binding and constant limits. Partial groups use the original kernel. The same fallback covers external entries, indirect work, textures, samplers, events, mixed counter reads and writes and unsupported variants. Earlier passes keep their original order. Variant creation can add a first-use compilation cost. Existing Execute calls remain immediate and ExecuteBatch keeps its per-instance sequencing.

On PC D3D12 SM6 the publication stage separately groups three compatible meshes. They must have matching capacities and the same command page or all use inline arguments. Up to eight compatible meshes can publish just indices and commands when vertex data is unchanged. A newly allocated mesh, changed position or normal stream, or a different source binding requires a full publication. The fallback shader also handles wrapped dispatches. This publication optimization applies even when the producer uses external HLSL.

To reproduce the A/B comparison run DreamComputeShader.Pages.Scale with -DcsFusionPair -DcsGraphTimes. Both paths use ExecuteTogether, the same data and the same graph limits. DCS_FUSION records kernel, mesh and clamp dispatch counts. -DcsFullMesh adds vertex and normal writes for all 8,192 vertices per instance. Without that flag the stress case changes only counts. -DcsNoMeshFusion disables grouped mesh publication for attribution, and -DcsNoFusion disables both optimizations in development tests. CPU render spans include waits, GPU queue spans include submission gaps, and the diagnostic graph sums include the overhead of the extra timestamps. Compare warm measurements separately from first-use compilation.

## Workload checklist

- A stable source should trigger zero background reparses. ExternalFileWatch exercises an actual HLSL edit. SharedSource checks one build across 100 instances and rollback on failure.
- Give state a conservative maximum capacity. Use a separate counter for valid items. Indirect work still pays for the passes computing the counter.
- When topology allows, update a range or a rectangle. Check the work domain in DumpPlan. Account for any expansion at the edges.
- Avoid SnapshotSync in gameplay. Use bounded asynchronous events and always handle overflow and delayed delivery.
- For [Tide](../zh-CN/examples/Tide.md), compare dense and sparse passes with identical input, disable capture, and measure full frames separately. The display material and whitewater are separate costs. The [profiling scripts](../../Tools/Performance/) use a configured example host.
