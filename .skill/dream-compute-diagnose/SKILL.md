---
name: dream-compute-diagnose
description: Diagnose DCS codes, source and HLSL binding failures, stale plans, device restrictions and missing scene outputs.
---

# Diagnose a pipeline

Read [the code catalog](../../Docs/diagnostics/index.md) or call lookup with the reported code. Keep the original failing source or a minimal reproduction.

1. Verify which root supplied the file. Use `Plugin.Name:relative.dcomp` for an enabled plugin, and project-relative paths for project files.
2. Resolve the earliest check error. Verify the pass name, entry, port types and access. Use dump to see the actual resource and port tables.
3. If only compile fails, read the DXC source line, check thread dimensions and sampler slots. Reproduce with the same RHI.
4. If the old image still draws, inspect LastError. The previous working program can survive a bad edit. An incompatible state layout needs a deliberate reset or migration.
5. When the data is correct but the output is missing, examine mesh and material slots, bounds, counts and external texture lifetime. Recheck the neighboring operation and the original failure.

The [CLI](../../Docs/tools/cli.md) and MCP return structured diagnostics. Never edit cached reports to mask an error.
