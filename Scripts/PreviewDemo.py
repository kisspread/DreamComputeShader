"""Capture the shipped sample in a disposable editor process."""
import sys
from pathlib import Path
import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps


def main():
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    if not levels.load_level("/DreamComputeShader/Examples/L_DreamGround"):
        raise RuntimeError("Could not open sample")
    ground = next(a for a in actors.get_all_level_actors() if isinstance(a, ue.DreamGround))
    camera = next(a for a in actors.get_all_level_actors() if a.get_actor_label() == "Demo Overview Camera")
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    target = ue.RenderingLibrary.create_render_target2d(world, 1000, 680, ue.TextureRenderTargetFormat.RTF_RGBA8)
    eye = camera.get_actor_location() * 1.15
    aim = ue.Vector(0, -250, 120)
    capture = actors.spawn_actor_from_class(ue.SceneCapture2D, eye, ue.MathLibrary.find_look_at_rotation(eye, aim), True)
    comp = capture.capture_component2d
    comp.set_editor_property("texture_target", target)
    comp.set_editor_property("capture_source", ue.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
    comp.set_editor_property("fov_angle", 66.0)
    comp.set_editor_property("always_persist_rendering_state", True)
    comp.set_editor_property("capture_every_frame", True)
    # Resolve the live component's shader map before capturing.
    ue.MaterialEditingLibrary.get_statistics(ue.load_asset("/DreamComputeShader/Materials/M_DreamGround"))
    for _ in range(50):
        yield
    comp.capture_scene()
    for _ in range(3):
        yield
    saved = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir())) / "Validation"
    saved.mkdir(parents=True, exist_ok=True)
    path = saved / "Preview.png"
    ue.RenderingLibrary.export_render_target(world, target, str(path.parent), path.name)
    if not path.exists() or path.stat().st_size < 1000:
        raise RuntimeError("Missing image " + str(path))
    checks = {"height_after_reopen": ground.get_height_at(78,164), "road_after_reopen": ground.get_road_at(128,117), "capture": "Saved/Validation/Preview.png"}
    assert checks["height_after_reopen"] > 450 and checks["road_after_reopen"] > 0.2
    # Verify the exported mesh through the ordinary StaticMeshActor renderer, with the editable surface hidden.
    ground.set_actor_hidden_in_game(True)
    comp.hide_actor_components(ground)
    baked = actors.spawn_actor_from_object(ue.load_asset("/DreamComputeShader/Examples/SM_DreamGround_Example"), ground.get_actor_location(), ground.get_actor_rotation(), True)
    if not baked:
        raise RuntimeError("Could not instantiate the baked mesh")
    ue.MaterialEditingLibrary.get_statistics(ue.load_asset("/DreamComputeShader/Examples/M_DreamGroundBaked"))
    for _ in range(35):
        yield
    baked_path = saved / "PreviewBaked.png"
    ue.RenderingLibrary.export_render_target(world, target, str(baked_path.parent), baked_path.name)
    if not baked_path.exists() or baked_path.stat().st_size < 1000:
        raise RuntimeError("Missing baked preview")
    checks["baked_capture"] = "Saved/Validation/PreviewBaked.png"
    actors.destroy_actor(baked)
    ground.set_actor_hidden_in_game(False)
    actors.destroy_actor(capture)
    return checks


run_steps("preview", main())
