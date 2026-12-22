# DreamComputeShader

[简体中文](README.zh-CN.md) · [Manual](Docs/index.md) · [Language](Docs/language/index.md) · [Dream MCP](Docs/tools/dreammcp.md) · [Contributing](CONTRIBUTING.md)

Write a stateful GPU program in a `.dcomp` file. Give its instances independent clocks, advance only what changed and feed the result to Unreal as scene instances, indexed triangles, textures or small asynchronous events.

![Two working reservoirs, a live GPU monitor and the DreamGUI control panel](Images/Waterworks.png)

*Waterworks is a separate integration level in ZerolUe. It combines DreamComputeShader, DreamSimulation, DreamShader, DreamFX and DreamGUI. The core installation needs only Compushady and Unreal's built-in ProceduralMeshComponent.*

This is an independent project by kisspread and contributors. It implements the DreamSource layout and protocol 1 of [dream-mcp](https://github.com/TypeDreamMoon/dream-mcp).

## Try it in your own project

The tested setup is **UE 5.8.4, Win64, D3D12 and SM6**. Use Git LFS for the included Unreal assets. Install DCS and [Compushady](https://github.com/rdeioris/CompushadyUnreal/tree/c3ef8337c8bbaa9da538d37b405966dee71c98de) once in the engine Marketplace directory, enable `DreamComputeShader` explicitly in the project, then build a complete C++ editor target. See [installation](Docs/getting-started/installation.md).

1. Open **Tools → Dream Compute**. Select `Plugin.DreamComputeShader:Basics/Ripple.dcomp`.
2. Click **Plan**, then **Compile HLSL**. Choose **Preview** with 30 steps to see a traveling ring.
3. Use **New example** to create an editable project file. Change the color, save, and preview it again. The installed example stays intact.
4. Select `Basics/Hello.dcomp` to inspect a buffer. Its 65th value is 128. The last thread group contains just one active lane.

![Inspecting live GPU state in Unreal](Images/Inspector.png)

These operations are available from PowerShell 7.2+ at the plugin root. Set `$project` to the path of your existing .uproject.

```powershell
./.skill/dcs.ps1 info -Project $project
./.skill/dcs.ps1 check plugin:Basics/Hello.dcomp -Project $project
./.skill/dcs.ps1 inspect plugin:Basics/Hello.dcomp -Project $project -Offset 64 -Count 1 -Json
./.skill/dcs.ps1 preview plugin:Basics/Ripple.dcomp -Project $project -Steps 30
```

## Choose a starting point

| Task | Source | What to inspect |
|---|---|---|
| First program | [Hello](DreamSource/Compute/Basics/Hello.dcomp) | Buffers, parameters, partial groups |
| Texture output | [Ripple](DreamSource/Compute/Basics/Ripple.dcomp) | Persistent RGBA state and GPU inspection |
| Draw the plugin icon | [Mark](DreamSource/Compute/Basics/Mark.dcomp) | A single self-contained compute pass |
| Scatter along a path | [SplineStairs](DreamSource/Compute/SplineStairs.dcomp) | Dirty ranges and event-specific work |
| Move many objects | [Crowd](DreamSource/Compute/Crowd.dcomp) | Counters, indirect dispatch, GPU Scene and async events |
| Generate geometry | [ArchWorkshop](DreamSource/Compute/ArchWorkshop.dcomp) | Vertex streams and an indexed draw |
| Simulate a near-field tank | [Tide](DreamSource/Compute/Tide/Tide.dcomp) | Sparse work lists, pressure iterations and whitewater |

The [example guide](Docs/examples/index.md) covers all 14 maps. For C++ start with [the host API](Docs/api/index.md). For camera-dependent rendering and post-processing, see [DreamShader's Custom Pass](https://github.com/TypeDreamMoon/DreamShader/blob/main/Docs/language-v2/passes.md). When simulation belongs to a machine, terrain patch or gameplay step, DCS gives the host explicit control over time.

## Shipping

DCS reads loose source units and compiles HLSL on the target backend. Ship only trusted inputs. Read the [packaging guide](Docs/guides/packaging.md) before cooking. A successful static check covers the DSL and bindings. Only a device run validates compiled kernels and actual output. Render probes may wait on a GPU fence.

[License](LICENSE) · [Third-party notices](THIRD_PARTY.md) · [Changelog](CHANGELOG.md) · [Release checks](Docs/contributing/testing.md)
