---
name: dream-compute-optimize
description: Measure and reduce execution, dispatch and readback costs in Dream Compute without changing simulation semantics.
---

# Optimize a pipeline

Read [performance measurement](../../Docs/performance/index.md). Choose a stable seed, timestep, population, camera and viewport. Record CPU time, GPU time and memory on the original implementation before changing it.

1. Separate cold compilation, dispatch and scene cost. Keep screenshots and synchronous inspection outside frame-time captures.
2. Verify program sharing and measure the number of active instances. Prefer a dirty range or rectangle for sparse edits, and a counter for bounded indirect work. Check the cost of generating the work list.
3. Test edge cases at 0, one below a group, a full group, a partial group and capacity. Preserve state when changing a kernel. Use events for occasional CPU results.
4. Use profile for a small self-contained tick batch. For a scene capture frame times and render work separately. Compare equal configurations, record variability and identify what remains unmeasured.

Only accept a speedup after comparing the numerical result and the actual visual output. A display-only approximation must preserve gameplay accounting.
