# Highland meadow

[Meadow.dcomp](../../DreamSource/Compute/Meadow.dcomp) and [Meadow.hlsl](../../DreamSource/Compute/Meadow.hlsl) turn an immutable terrain survey and a moving eye point into a single indexed mesh. The example is hosted by DreamGeology's **Natural terrain** tool in DreamWorkshop. Its optional provider registers when `DreamGeology/SDK/DreamLandCover.h` is present at build time. The pipeline itself can still be checked and compiled in a standalone DCS installation.

## Host

The game thread gives `DreamLandCover::IProvider::Create` a terrain actor with a registered root and a shared immutable `FSurvey`. Vertices are row-major. Supply the terrain-local XY of the first vertex, a uniform 50–1000 cm step, ground and water levels in local centimetres, and normalized habitat masks. Two triangles meet along the U + V = 1 diagonal of each cell. The dense cover vetoes water, steep slopes, zero grass and cleared samples. Mown patches keep short stubble.

Pass the active perspective viewport or player camera location in world centimetres to `IDisplay::Update`. The display reuses its terrain buffer across small motions and only uploads a new window when necessary. Release the display handle on the game thread before unregistering the actor.

### Interactive edits

With the `DreamLand.Cover.2` provider, call `IDisplay::Sculpt` with a rectangle in survey coordinates and a sample reader. The display reads only the intersection with its resident crop and never retains the reader. Replacing the rectangle also repairs the previous footprint. An empty rectangle restores the original ground. The next `Update` grows the blades against the new triangles. Flooded roots disappear and the density of untouched ground stays unchanged.

Use `Rebind` to swap in a new immutable survey with the same dimensions, origin and spacing. When both surveys have packed samples the display compares the resident rows and updates changed data in a single span. If the geometry of the lattice changes, create a new display and release the old handle after a successful first update.

Use `FSurvey::Seed` for plant variation and `StoneSeed` for loose stones. Set `FSettings::Density` to zero to keep stones alone, or disable `bStones` independently. `bFlowers` controls blossoms and seed heads, while `bFerns` controls ferns, broadleaf rosettes and wild herbs. A new view high above the land checks the cropped elevation range before loading the material or the GPU pipeline.

## Pipeline

1. Scatter uses jittered, terrain-anchored cells. Fine grass starts at 32 cm spacing. Groups of up to 24 curved blades thin into six wider blades. Colour follows the ground shader's warped value noise. A second grid of three-tip tufts gradually takes over between 11 and 30 m, thinning to one tuft per surviving cell before fading out at 87 m. While dragging a sculpt tool, the preview limits the second grid to two tufts per cell and skips flowering and understory plants.
2. Compact computes stable vertex and index offsets from the counts of valid sites. Culling an individual plant leaves other seeds unchanged.
3. Weave interpolates the final terrain triangles again under the blades. The 1.32 m grid grows shade ferns, folded broad leaves in damp openings, branching herbs in drier pockets, and clusters of wildflowers or ripening seed heads. Stones have their own 1 m grid. Per-vertex UVs carry the part, tint variation and relative growth height. Wind and rain shading are driven by the lit material. Neither requires per-frame mesh generation.

## Walking through grass

In play mode the first local player can bend the nearby grass by walking through it. The character must use `ACharacter` ground movement and be within 18 m of the observer. Jumping or teleporting starts a new path at the next contact. Pressure fades while the character is away. The material leaves the roots and stones fixed and keeps the breeze active as the stems recover. Deep snow buries most of the turf and leaves isolated straw-coloured patches.

| Display setting | Default | Meaning |
| --- | --- | --- |
| `Trample` | 0.85 | Contact strength, from 0 for off to 1 for maximum |
| `TrampleRadius` | 64 cm | Contact radius, clamped to 15–160 cm |
| `Recovery` | 1.3 s | Time to spring back, clamped to 0.1–8 game seconds |

After a successful `Update`, the host can read `IDisplay::GetTrail()` on the game thread. Copy the result to retain it across updates. This transient path contains at most six world-space points in centimetres, newest first. Each strength already includes recovery. A zero count clears the effect. `MaterialPoint(i)` packs the position and strength as RGBA and repeats the last contact for unused slots. `MaterialBounds()` returns the expanded minimum and maximum XY. The vertex shader checks those bounds before evaluating the five line segments. Pressure alone never triggers a terrain upload or a geometry dispatch.

## Limits and verification

The display follows one observer, receives scene lighting and has no collision or navigation. The DCS triangle component does not cast virtual shadow map shadows or participate in ray tracing. Buffer capacity per displayed terrain is independent of map dimensions. After 0.85 seconds outside the coverage range, or immediately after a distant teleport, the display drops its references to the old GPU buffers. The renderer may pool those allocations for reuse. Only immutable compiled code is kept between previews. If the material or shader is missing, displays share the same eight-second retry delay.

Include `/DreamComputeShader/Examples/PipelineLab/Meadow` in asset cooking rules. If a project restricts staging through `Config/DreamComputeStage.txt`, list `plugin:Meadow.dcomp` and `plugin:Meadow.hlsl` there too. [BuildMeadow.py](../../Scripts/Build/BuildMeadow.py) creates the material in an isolated editor with `/Engine/Maps/Entry`, `-unattended`, `-BuildMeadow` and `-ExecutePythonScript`. Add `-RefreshMeadow` only to rebuild a previously generated graph.

Run the DCS check, dump and compile operations for `plugin:Meadow.dcomp`. In an editor with the provider built, run `DreamWorkshop.Highlands.MeadowTrail` for contact, recovery, jumping, teleporting and distance limits. With rendering enabled, `DreamWorkshop.Highlands.MeadowGPU` checks the wind and pressure parameters, reads GPU geometry and tests grounding, water and clear masks, stubble height, plant topology, snow, stable seeds at a 128 km offset, deterministic camera shifts, overhead culling, crop reuse, draft thinning and component teardown. [Chinese guide](../zh-CN/examples/Meadow.md).
