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

On D3D12 a pipeline instance packs its persistent counters into one structured buffer. Each shader binding still sees a single uint, including atomic operations and GetDimensions. A stage that reads and writes different counters uses a temporary copy for its reads to keep the SRV and UAV states separate. Temporary counters keep their original lifetime. Other RHIs keep separate counter allocations.

An instance output owns a six-word history slot. Different components have different slots even when they render the same rows. The same 64 KiB page holds the matching indirect dispatch triplets, each aligned to 16 bytes. The page fits 1,638 outputs. The writer reads its ranges from the history record. A fixed output uses the shader's MaxSourceRows parameter and needs no count upload. When a slot is reused its first write starts a new history. The pages belong to one pipeline instance and are released when their last output and queued write are gone.

Run the RHI preset and inspect the PackedStorage entry in index.json. It compares the D3D12 allocation requirements of four counters and 22 output histories with the same number of independent buffers held at once. The numbers cover these resources only. Heap reuse, outstanding GPU work, temporary resources and other editor allocations affect process-wide residency.

## Indirect work

A compute batch uses one indirect buffer. Commands can be reused within that batch while the counter, group width and limit are unchanged. Uploading or writing a counter invalidates its entries. Temporary counters start fresh on each invocation.

D3D12 triangle meshes store the five draw words after the packed tangents when a 32-byte-aligned command fits in the same allocation. Meshes without enough space use slots on shared 64 KiB argument pages owned by the pipeline instance. A single mesh with no spare space therefore saves no draw allocation. Other RHIs use the separate pages. A new output never reuses a slot that a scene proxy is still holding.

Run the All preset on Windows D3D12 and look for `DreamComputeShader.Indirect.Costs` in the JSON report. Prepare22 times preparation for 22 fixed outputs, excluding the GPU Scene write. Publish8 times conversion of eight arch meshes, excluding rasterization. Each reports 21 samples of 12 repetitions after warmup. Indirect64Queue measures 32 invocations of two alternating dispatches with stable counts. The paired Arch24 tests alternate a dedicated argument buffer and an inline command in the same process, with 24 separate regenerations per sample. Queue timestamps include submission gaps. Compare repeated runs and note device clocks and other workloads. Memory figures describe the tested buffers, not process residency.

## Workload checklist

- A stable source should trigger zero background reparses. ExternalFileWatch exercises an actual HLSL edit. SharedSource checks one build across 100 instances and rollback on failure.
- Give state a conservative maximum capacity. Use a separate counter for valid items. Indirect work still pays for the passes computing the counter.
- When topology allows, update a range or a rectangle. Check the work domain in DumpPlan. Account for any expansion at the edges.
- Avoid SnapshotSync in gameplay. Use bounded asynchronous events and always handle overflow and delayed delivery.
- For [Tide](../zh-CN/examples/Tide.md), compare dense and sparse passes with identical input, disable capture, and measure full frames separately. The display material and whitewater are separate costs. The [profiling scripts](../../Tools/Performance/) use a configured example host.
