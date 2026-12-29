# Examples

Enable **Show Plugin Content** and **Show Engine Content**. The content mount is /DreamComputeShader. The first map below is directly under /Examples and the others live under /Examples/PipelineLab. Press Play to use the interactive examples. The [Chinese scene guide](../zh-CN/examples/index.md) lists the controls.

| Map | What it demonstrates |
|---|---|
| L_DreamGround | GPU terrain brush, editor strokes and mesh baking |
| L_SplineStairs | Slope classification, railings and local updates |
| L_Crowd | GPU-resident movement and asynchronous lap events |
| L_FishSchool | Cursor-ray input and flock motion |
| L_PlanterWorks | Procedural flowers, conveyor slots and changing recipes |
| L_MedievalTown | Roads, walls and buildings authored by strokes |
| L_RiverMarket | Route choice, recruitment and removal |
| L_WeaversWeir | Shallow water and cloth in the same space |
| L_StonewaterReach | Terrain sampling, sluice gates and checkpoints |
| L_Cistern | Finite storage, jet impacts, overflow and floating containers |
| L_FireRing | A moving obstruction through a flame plane |
| L_TorchFlow | Layered 2D flow and instanced torches |
| L_ArchWorkshop | Indexed GPU triangles and geometry measurements |
| L_Tide | FLIP/PIC tank and whitewater |

[Cloud Surfing](../../DreamSource/Compute/CloudSurfing/README.md) needs texture inputs prepared by its host. [Logistics](../zh-CN/examples/Logistics.md) uses an entry map with a game mode override. Neither adds another bundled map.

The companion [Waterworks](../integration/index.md) level depends on other projects and is maintained in its own host. It is intentionally absent from the standalone package.

## Authoring and testing

When built alongside the optional DreamGeology land-cover SDK, DreamComputeShaderExamples provides [Meadow](Meadow.md). It places grasses, fronds, flowers and loose stones directly on the triangles of an editable highland. The GPU emits a compact indexed mesh. Editor and game views share the same terrain-local seeds.

The optional DreamGeology road SDK enables [RoadMesh](../../DreamSource/Compute/RoadMesh.dcomp). It turns road sections and quadratic junction patches into indexed GPU geometry, clips pavement against terrain triangles and profiles curved kerbs. The map owns the editable graph and collision. See [inputs and verification](../zh-CN/examples/RoadMesh.md).

The same map river can also host [RiverBanks](../../DreamSource/Compute/RiverBanks.dcomp). With the DreamGeology river SDK, DreamComputeShaderExamples registers a shoreline provider for gravel, reeds, sedges, willows and generated outcrops. Each `init` samples the two wet edges and exclusion masks, lays out four GPU instance streams, then computes a compact indexed rock mesh. Painted stones share their centres and radii with the channel obstacles. See [host data and validation](../zh-CN/examples/RiverBanks.md).

When DreamGeology's optional river SDK is present at build time, DreamComputeShaderExamples also registers the Stonewater surface for map rivers. [GuidedReach](../../DreamSource/Compute/GuidedReach.dcomp) runs the original [AdvanceWater](../../DreamSource/Compute/Watershed.hlsl) kernel in channel coordinates. Each instance has independent 192 × 128 GPU state. The map controls the reference stage and shoreline. Use the standalone [Stonewater Reach](../zh-CN/examples/StonewaterReach.md) scene for a gate, sources, storage and flood routing. The map adapter needs no additional level.

With a sibling DreamWorkshop SDK present at editor build time, enabling DreamWorkshop adds the Ground brush (`DCS.Ground`) and Town brush (`DCS.Town`) to its tool library. Pick an editable actor in the panel, or create one at the viewport focus. In Workshop, choose the town stroke type from the panel so keys **1–8** always address the hotbar. In the Blender key preset, **S** followed by a scale factor adjusts the Ground brush radius. **Enter** applies the new radius and **Esc** cancels it.

For both ground and town, releasing the mouse commits a stroke. Pressing **Esc** during a stroke discards that draft, including any live GPU terrain preview. The original standalone modes work without DreamWorkshop.

[Builders](../../Scripts/Build/) regenerate example assets. Several builders replace generated packages. Use them only in a clean, dedicated editor. [Scene verifiers](../../Tools/Tests/Scenes/) can enter PIE, change the current level and close the process. Standard users can open the bundled maps directly. For the CMD launchers set DCS_DEMO_ROOT to the directory holding DreamGroundDemo.uproject, or configure the checkout with `git config --local dcs.demoRoot <host-directory>`.
