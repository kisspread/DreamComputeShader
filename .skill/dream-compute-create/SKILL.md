---
name: dream-compute-create
description: Author a project-owned GPU pipeline in DreamSource/Compute using existing .dcomp declarations and UE scene bindings.
---

# Create a pipeline

Read [the language](../../Docs/language/index.md) and [the quick reference](../../Docs/cheatsheet.md) first. A pipeline describes resources, kernels, events and outputs. Its HLSL body is only one part.

1. Identify who owns time, persistent state, inputs and the output consumer. A camera-bound custom pass may already fit DreamShader. A depot or saved inventory belongs to a CPU system.
2. Ask dream_compute lookup for declarations and use dump on an analogous example. Choose Hello for buffers, Ripple for a field, Crowd for instances, ArchWorkshop for indexed triangles.
3. Start with a project file in DreamSource/Compute. Keep relative HLSL paths portable. Explicitly declare capacity, element type, access, work domain and every port binding.
4. Check the file without writing assets, compile on a supported device and verify a numerical invariant. Use the [verify workflow](../dream-compute-verify/SKILL.md). For a host-bound resource inspect the real level.
5. Leave the user a source path, the trigger and parameters to change, and the measured result.

From the plugin directory the CLI fallback is `pwsh -File .skill/dcs.ps1 check <file> -Project <host.uproject>`. Help and reference are provided by dream-mcp.
