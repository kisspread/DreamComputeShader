---
name: dream-compute-verify
description: Validate .dcomp source, HLSL reflection, GPU output and a host scene with the Dream Compute tools.
---

# Verify a change

Run check, dump, compile and the relevant output check on the same source revision. The first two can use NullRHI. A static pass does not compile shader code.

- Confirm scope with dream_compute info. Use a saved file under a registered root. Inspect the reported program and layout hashes.
- With trusted standalone programs, inspect a known element including the last active one. Compare two fresh runs and read data.equal. Preview one frame and check the shape, channel and orientation.
- If inputs come from an actor, verify a real map. Check init, a normal tick, a parameter change, pause and a reset on a disposable instance. Confirm two instances retain independent state.
- For publication run [the host tests](../../Docs/contributing/testing.md), [plugin packaging and the game smoke test](../../Docs/guides/packaging.md). Look for absent as well as failed tests.

From the plugin root use `./.skill/dcs.ps1 inspect plugin:Basics/Hello.dcomp -Offset 64 -Count 1 -Project $project -Json` as a device control. Expect 128. Include actual results and untested configurations in the handoff.
