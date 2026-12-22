# GPU mesh instance output

A pipeline can publish a persistent record buffer as a scene primitive:

```text
output Railings = instances(RailMesh, RailRows, RailCount);
```

`RailMesh` selects the actor's mesh slot. Each record in `RailRows` is a 48-byte `DreamInstance`:

| HLSL field | Meaning |
|---|---|
| `float4 Position` | Component-local position in centimeters. A positive W marks an active slot. |
| `float4 Rotation` | Quaternion in XYZW order. Use `float4(0,0,0,1)` for an identity rotation. |
| `float4 Scale` | Per-axis mesh scale in XYZ. W is reserved. |

An optional counter supplies the active prefix length. The renderer clamps that length to capacity. Inactive rows inside the prefix are hidden individually. This supports stable sparse slot IDs as well as densely packed outputs. Set the pipeline actor's **Local Bounds Extent** to cover the possible translations plus the mesh extents at their largest scale.

## Transfer to the scene

The pipeline publishes its pooled buffers. A mesh output registers GPU-only instance slots with Unreal's GPU Scene and uses a compute pass to write a local transform per visible slot. The engine's instanced mesh or Nanite proxy then draws the mesh using its ordinary materials. No renderer-side CPU array of transforms is maintained. The publisher tracks the previous live count on GPU, so a shrinking count or an inactive flag hides old instances as well as publishing new ones.

When the host marks a range dirty, the writer intersects the range with the GPU live count, then covers any extra interval affected by a change in count. A full update on 416 live agents with 16,384 slots therefore requests 416 ordinary writes. A rebuilt proxy or transformed component initializes all reserved slots. The graphics path targets D3D12 SM6. Per-instance collision, dynamic ray tracing, mesh distance fields and Lumen surface-card updates are outside this output interface.

## Inspecting a real update

`UDreamInstanceComponent::InspectLastSceneWrite()` performs an explicit GPU snapshot and returns six integers:

```text
liveCount, dirtyBegin, dirtyEnd, visibilityBegin, visibilityEnd, publishNumber
```

Intervals are half-open. The second interval is the live-count delta that still needs visits. The writer suppresses redundant writes where intervals overlap. An empty return means the scene has not run a writer for this component yet. The publish number counts GPU writer executions for this output. This inspection intentionally waits for the renderer, and is suitable for acceptance tests or an explicit diagnostic command.

[VerifyInstanceRender.py](../../../Tools/Tests/Scenes/VerifyInstanceRender.py) exercises the ordinary mesh rendering path against an orthographic depth capture in a disposable editor. It checks nonuniform scales and positions, hiding a sparse row, live-count shrink and zero, and regrowth with rotated geometry.
