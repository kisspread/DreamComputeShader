"""Create the sample map once, through real editor strokes. Existing user maps are preserved."""
import math
import sys
from pathlib import Path
import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps, stroke

LEVEL = "/DreamComputeShader/Examples/L_DreamGround"
BAKE = "/DreamComputeShader/Examples/SM_DreamGround_Example"
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)


def main():
    if ue.EditorAssetLibrary.does_asset_exist(LEVEL):
        raise RuntimeError("Map already exists; refusing to replace " + LEVEL)
    world = ue.EditorLoadingAndSavingUtils.new_map_from_template("/Engine/Maps/Templates/Template_Default", False)
    if not world:
        raise RuntimeError("Cannot create sample level")
    for actor in actors.get_all_level_actors():
        if isinstance(actor, ue.StaticMeshActor) and actor.get_actor_label().lower().startswith("floor"):
            actors.destroy_actor(actor)
    ground = actors.spawn_actor_from_class(ue.DreamGround, ue.Vector(0, 0, 0))
    ground.set_actor_label("Dream Ground")
    if not ground.reload_brush():
        raise RuntimeError(ground.get_editor_property("last_brush_error"))
    mode = ue.DreamBrushMode
    # Two connected hills and a raised clearing above the road.
    hills = [
        (-1250, 900, 1790, 610), (-190, 1550, 1590, 420), (1300, 730, 1160, 285),
        (1750, 1930, 1160, 380), (-2020, -1650, 920, 155), (1100, -1070, 1080, 125)
    ]
    for x, y, radius, height in hills:
        yield from stroke(ground, mode.RAISE, radius, height, [(x, y)])
    yield from stroke(ground, mode.FLATTEN, 440, 1.0, [(-950, 1000), (-760, 1080), (-600, 1100)])
    main_road = [(float(x), -520.0 + 650.0 * math.sin((x + 500.0) / 1230.0)) for x in range(-3000, 3001, 60)]
    yield from stroke(ground, mode.PAINT_ROAD, 165, 0.92, main_road)
    spur = [(-1450.0 + t * 610.0 + 160.0 * math.sin(t * math.pi), -965.0 + 2000.0 * t) for t in [i / 40.0 for i in range(41)]]
    yield from stroke(ground, mode.PAINT_ROAD, 108, 0.95, spur)
    if ground.get_height_at(78, 164) < 450 or ground.get_road_at(128, 117) < 0.2:
        raise RuntimeError("Demo strokes did not reach the expected model points")

    ground.set_editor_property("brush_mode", mode.PAINT_ROAD)
    ground.set_editor_property("brush_radius", 240)
    ground.set_editor_property("brush_strength", 0.8)
    eye, aim = ue.Vector(3700, -5700, 4050), ue.Vector(0, 220, 165)
    rotation = ue.MathLibrary.find_look_at_rotation(eye, aim)
    ue.get_editor_subsystem(ue.UnrealEditorSubsystem).set_level_viewport_camera_info(eye, rotation)
    camera = actors.spawn_actor_from_class(ue.CameraActor, eye, rotation)
    camera.set_actor_label("Demo Overview Camera")
    camera.camera_component.set_editor_property("field_of_view", 61.0)
    actors.set_selected_level_actors([ground])
    if not ue.EditorLoadingAndSavingUtils.save_map(world, LEVEL):
        raise RuntimeError("Could not save the demonstration ground")
    assets = ue.EditorAssetLibrary
    mesh = assets.load_asset(BAKE) if assets.does_asset_exist(BAKE) else None
    if mesh is None:
        _, name = ue.AssetToolsHelpers.get_asset_tools().create_unique_asset_name("/Game/Dream/Bakes/SM_DreamGround_Example", "")
        scratch = "/Game/Dream/Bakes/" + name
        try:
            source = ue.DreamGroundBakeLibrary.bake_ground(ground, scratch)
            if not source:
                raise RuntimeError("Could not bake the worked example")
            mesh = assets.duplicate_asset(scratch, BAKE)
            if not mesh or not assets.save_loaded_asset(mesh, False):
                raise RuntimeError("Could not save the baked mesh in plugin content")
        finally:
            if assets.does_asset_exist(scratch):
                assets.delete_asset(scratch)
    return {"map": LEVEL, "static_mesh": BAKE, "vertices": mesh.get_num_vertices(0), "height_cm": ground.get_height_at(78, 164), "road_weight": ground.get_road_at(128, 117)}


run_steps("demo", main())
