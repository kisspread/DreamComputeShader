"""Independent raster oracle for a .dcomp GPU scene output. Run with a disposable UE editor and real RHI."""

import sys
from pathlib import Path

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

program = '''pipeline SceneOutput {
    state Rows : buffer<DreamInstance>(capacity=3);
    state Count : counter(of=Rows);
    param Alive : uint = 3;
    param ActiveMiddle : uint = 1;
    param Turn : uint = 0;
    hlslfun Emit {
        threads=(8,1,1);
        write OutRows:buffer<DreamInstance>; param Middle:uint; param Turn:uint;
        hlsl="""
            DreamInstance d;
            d.Position = float4((float(Index)-1.0)*200.0,0,0,(Index==1u && Middle==0u)?0.0:1.0);
            d.Rotation = Turn==0u ? float4(0,0,0,1) : float4(0,0.70710678,0,0.70710678);
            d.Scale = float4(1.4,0.6,0.5,0);
            OutRows[Index]=d;
        """;
    }
    hlslfun CountRows {
        threads=(1,1,1); param Requested:uint; write Result:counter;
        hlsl="""Result[0] = Requested;""";
    }
    on changed(ActiveMiddle,Turn) {
        pass EmitRows { run=Emit; over=elements(Rows); OutRows=Rows; Middle=ActiveMiddle; Turn=Turn; }
    }
    on changed(Alive) {
        pass PublishCount { run=CountRows; over=one; Requested=Alive; Result=Count; }
    }
    output Cubes=instances(CubeMesh,Rows,Count);
}
'''


def bounds_of_shapes(pixels, extent):
    """Four-connected visible components from orthographic scene depth; independent of materials and tone mapping."""
    remaining = {
        (i % extent, i // extent) for i, px in enumerate(pixels) if 0.1 < px.r < 2000
    }
    boxes = []
    while remaining:
        start = remaining.pop()
        stack = [start]
        min_x, min_y = start
        max_x, max_y = start
        count = 0
        while stack:
            x, y = stack.pop()
            min_x, min_y = min(x, min_x), min(y, min_y)
            max_x, max_y = max(x, max_x), max(y, max_y)
            count += 1
            for xy in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if xy in remaining:
                    remaining.remove(xy)
                    stack.append(xy)
        if count >= 8:
            boxes.append([min_x, min_y, max_x, max_y, count])
    return sorted(boxes)


def sample(capture, target, world):
    for _ in range(6):
        yield
    capture.capture_scene()
    for _ in range(3):
        yield
    pixels = ue.RenderingLibrary.read_render_target_raw_pixel_area(
        world, target, 0, 0, 96, 96, False
    )
    if len(pixels) != 96 * 96:
        raise AssertionError("Unexpected depth capture size: " + str(len(pixels)))
    return bounds_of_shapes(pixels, 96)


def main():
    path = project / "Saved" / "Validation" / "SceneOutputOracle.dcomp"
    path.write_text(program, encoding="utf-8")
    world = ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    actor = actors.spawn_actor_from_class(
        ue.DreamPipelineActor, ue.Vector(0, 0, 0), transient=True
    )
    actor.set_actor_location(ue.Vector(0, 0, 0), False, False)
    actor.set_editor_property("pipeline_file", str(path))
    actor.set_editor_property(
        "mesh_slots", {"CubeMesh": ue.load_asset("/Engine/BasicShapes/Cube")}
    )
    actor.set_editor_property("parameters", {"Alive": 1.0})
    actor.set_editor_property("run_simulation", False)
    if not actor.reset_pipeline():
        raise RuntimeError(actor.get_editor_property("last_error"))
    camera = actors.spawn_actor_from_class(
        ue.SceneCapture2D, ue.Vector(0, -1000, 0), ue.Rotator(0, 0, 90), True
    )
    camera.set_actor_location(ue.Vector(0, -1000, 0), False, False)
    camera.set_actor_rotation(
        ue.MathLibrary.find_look_at_rotation(ue.Vector(0, -1000, 0), ue.Vector()), False
    )
    comp = camera.get_editor_property("capture_component2d")
    target = ue.RenderingLibrary.create_render_target2d(
        world, 96, 96, ue.TextureRenderTargetFormat.RTF_RGBA32F
    )
    comp.set_editor_property("texture_target", target)
    comp.set_editor_property("projection_type", ue.CameraProjectionMode.ORTHOGRAPHIC)
    comp.set_editor_property("ortho_width", 800.0)
    comp.set_editor_property("capture_source", ue.SceneCaptureSource.SCS_SCENE_DEPTH)
    comp.set_editor_property("capture_every_frame", False)
    comp.set_editor_property("capture_on_movement", False)
    checks = {}

    def settings(alive, middle, turn):
        actor.set_editor_property(
            "parameters",
            {"Alive": float(alive), "ActiveMiddle": float(middle), "Turn": float(turn)},
            notify_mode=ue.PropertyAccessChangeNotifyMode.NEVER,
        )
        if not actor.update_inputs(False):
            raise RuntimeError(actor.get_editor_property("last_error"))

    output = actor.get_components_by_class(ue.DreamInstanceComponent)[0]
    initial = yield from sample(comp, target, world)
    if len(initial) != 1:
        raise AssertionError("Uninitialized reserve produced geometry: " + str(initial))
    checks["initial_unused_slots_hidden"] = True
    settings(3, 1, 0)
    baseline = yield from sample(comp, target, world)
    if len(baseline) != 3 or any((b[2] - b[0]) < 2 * (b[3] - b[1]) for b in baseline):
        raise AssertionError(
            "Expected three wide rasterized GPUScene instances: " + str(baseline)
        )
    checks["three_independent_positions_and_scales"] = baseline
    settings(3, 0, 0)
    masked = yield from sample(comp, target, world)
    if len(masked) != 2 or any(
        abs(a[0] - b[0]) > 1 for a, b in zip(masked, [baseline[0], baseline[-1]])
    ):
        raise AssertionError("Inactive middle instance still visible: " + str(masked))
    checks["one_sparse_slot_hidden"] = masked
    settings(1, 0, 0)
    shrunk = yield from sample(comp, target, world)
    if len(shrunk) != 1:
        raise AssertionError(
            "GPU live-count shrink left stale instances: " + str(shrunk)
        )
    checks["gpu_count_shrink"] = shrunk
    work = list(output.inspect_last_scene_write())
    if work[:5] != [1, 0, 0, 1, 3]:
        raise AssertionError(
            "Count-only publish should visit only retired rows [1,3): " + str(work)
        )
    checks["count_only_retired_range"] = work
    settings(1, 1, 0)
    yield from sample(comp, target, world)
    work = list(output.inspect_last_scene_write())
    if work[:3] != [1, 0, 1]:
        raise AssertionError("Full row update should stop at live count: " + str(work))
    checks["full_notification_clamped_to_live_count"] = work
    settings(0, 1, 0)
    empty = yield from sample(comp, target, world)
    if empty:
        raise AssertionError("Zero GPU count still produced depth: " + str(empty))
    checks["zero_count"] = True
    settings(3, 1, 1)
    turned = yield from sample(comp, target, world)
    if len(turned) != 3 or any((b[3] - b[1]) < 2 * (b[2] - b[0]) for b in turned):
        raise AssertionError(
            "Expected three tall instances after GPU quaternion rotation: "
            + str(turned)
        )
    checks["regrow_and_rotated_on_gpu"] = turned
    actors.destroy_actor(camera)
    actors.destroy_actor(actor)
    return checks


run_steps("instance-render", main())
