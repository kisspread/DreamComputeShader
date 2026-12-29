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

An instance output owns a six-word history slot. Different components have different slots even when they render the same rows. A 64 KiB page holds 2,730 slots. When a slot is reused its first write starts a new history. The pages belong to one pipeline instance and are released when their last output and queued write are gone.

Run the RHI preset and inspect the PackedStorage entry in index.json. It compares the D3D12 allocation requirements of four counters and 22 output histories with the same number of independent buffers held at once. The numbers cover these resources only. Heap reuse, outstanding GPU work, temporary resources and other editor allocations affect process-wide residency.

## Workload checklist

- A stable source should trigger zero background reparses. ExternalFileWatch exercises an actual HLSL edit. SharedSource checks one build across 100 instances and rollback on failure.
- Give state a conservative maximum capacity. Use a separate counter for valid items. Indirect work still pays for the passes computing the counter.
- When topology allows, update a range or a rectangle. Check the work domain in DumpPlan. Account for any expansion at the edges.
- Avoid SnapshotSync in gameplay. Use bounded asynchronous events and always handle overflow and delayed delivery.
- For [Tide](../zh-CN/examples/Tide.md), compare dense and sparse passes with identical input, disable capture, and measure full frames separately. The display material and whitewater are separate costs. The [profiling scripts](../../Tools/Performance/) use a configured example host.
