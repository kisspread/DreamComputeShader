# Independent review guide

This is a local release intended for independent review. No affiliation or upstream endorsement is implied.

## Minimal acceptance

1. Use an existing UE 5.8.4 C++ project with Compushady and DCS enabled. Leave all optional Dream integrations disabled for the first test.
2. From the plugin directory read [the quick reference](../cheatsheet.md) and check Basics/Hello. Confirm the last value is 128.
3. Add a second pipeline actor using the same file with a different Scale. Step them independently. In the editor change one expression and verify that compatible state survives. Introduce an invalid port and confirm the last good state remains visible.
4. Open a second editor viewport. Verify that the host owns the simulation step. Record the RHI, project type, steps, source revision and CPU/GPU observations.
5. Open the companion integration if available. Confirm that a closed valve stops the stream after its tail, a power loss prevents new pump transfers, and the monitor follows the measured state.

## Questions for the Dream maintainers

- Is `DreamSource/Compute` appropriate for a new independent source provider?
- Does the identifier `dream_compute` fit the protocol naming plans?
- Which resource names or diagnostics should be shared with .dsp without coupling either plugin to the other's internals?

An initial [DreamShader discussion](https://github.com/TypeDreamMoon/DreamShader/discussions) could use this short description.

> I’m developing DreamComputeShader, an independent UE 5.8 plugin for stateful GPU simulation. Each instance can advance on its own clock while sharing immutable program code. Outputs include instanced meshes, indexed triangles, textures and bounded asynchronous events.
>
> The .dsp wind-field example already covers view-driven compute and texture history. I’m concentrating on workloads owned by a gameplay event or a machine. I’ve integrated DreamSource/Compute and the dream_compute protocol 1 tool in a test host alongside DreamGUI and DreamShader. Would these names fit your plans? Are there resource conventions that would make the two workflows easier to combine?

Record independent results separately from maintainer-run tests. Do not mark an external review complete until a reviewer has actually run it.
