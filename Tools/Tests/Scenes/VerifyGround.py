"""Run in a disposable, real-RHI editor. It creates and removes only its own temporary test level."""
import math
import sys
import uuid
from pathlib import Path
import unreal as ue

PROJECT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps, stroke

levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
mode = ue.DreamBrushMode
checks = {}


def eq(actual, wanted, label):
    if not math.isclose(actual, wanted, rel_tol=1e-4, abs_tol=0.002):
        raise AssertionError(f"{label}: got {actual}, expected {wanted}")
    checks[label] = round(actual, 4)


def main():
    token = uuid.uuid4().hex[:10]
    test_level = "/Game/Dream/Validation_" + token
    test_mesh = "/Game/Dream/ValidationMesh_" + token
    level_file = PROJECT / "Content" / (test_level.removeprefix("/Game/") + ".umap")
    if level_file.exists() or ue.EditorAssetLibrary.does_asset_exist(test_level) or ue.EditorAssetLibrary.does_asset_exist(test_mesh):
        raise FileExistsError(f"Ground test packages already exist for {token}")
    scratch = PROJECT / "Saved" / "Validation" / ("Shader_" + token + ".hlsl")
    try:
        if not levels.new_level(test_level):
            raise RuntimeError("Cannot create verification level")
        ground = actors.spawn_actor_from_class(ue.DreamGround, ue.Vector(0, 0, 0))
        ground.set_actor_label("Validation Ground")
        ground.set_editor_property("grid_size", 17)
        default_source = ground.get_editor_property("brush_file")
        if default_source != "plugin:Ground.dcomp" or not ground.reload_brush():
            raise AssertionError("Expected the working bundled Ground.dcomp pipeline, got " + str(default_source))
        checks["default_dcs"] = default_source
        # Grid covers [-200,200] cm on each axis.
        yield from stroke(ground, mode.RAISE, 26, 28, [(0, 0)])
        eq(ground.get_height_at(8, 8), 28, "raise_center")
        eq(ground.get_height_at(10, 8), 0, "outside_dirty_rect")
        yield from stroke(ground, mode.PAINT_ROAD, 26, 1, [(0, 0)])
        eq(ground.get_road_at(8, 8), 1, "paint_center")
        yield from stroke(ground, mode.ERASE_ROAD, 26, 0.25, [(0, 0)])
        eq(ground.get_road_at(8, 8), 0.75, "erase_center")
        yield from stroke(ground, mode.LOWER, 26, 7, [(0, 0)])
        eq(ground.get_height_at(8, 8), 21, "lower_center")
        yield from stroke(ground, mode.FLATTEN, 26, 1, [(0, 0), (100, 0)])
        eq(ground.get_height_at(12, 8), 21, "flatten_target")
        yield from stroke(ground, mode.RAISE, 28, 11, [(200, 200), (200, 200)])
        eq(ground.get_height_at(16, 16), 22, "two_dabs_last_texel")
        eq(ground.get_height_at(15, 14), 0, "edge_neighbor_unchanged")
        hit = ground.raycast_ground(ue.Vector(200,200,800), ue.Vector(0,0,-1))
        if hit is None:
            raise AssertionError("Vertical terrain pick missed")
        eq(hit.z, 22, "cpu_pick_height")

        # Immediate consecutive releases queue independent readbacks in stroke order.
        ground.set_editor_property("brush_strength", 3)
        for _ in range(2):
            assert ground.begin_stroke()
            ground.apply_dab(ue.Vector(-100, 0, 0))
            ground.end_stroke()
        world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
        ue.SystemLibrary.execute_console_command(world, "TRANSACTION UNDO")
        yield
        eq(ground.get_height_at(4, 8), 3, "immediate_one_stroke_undo")
        ue.SystemLibrary.execute_console_command(world, "TRANSACTION REDO")
        yield
        eq(ground.get_height_at(4, 8), 6, "redo")

        # No C++ rebuild. Verify pass order with non-commutative arithmetic.
        scratch.write_text("// @dream pass Add\n// @dream pass Multiply\nfloat2 Add(float2 s,DreamBrush b){s.x += 3*b.Weight;return s;}\nfloat2 Multiply(float2 s,DreamBrush b){s.x *= 2;return s;}\n", encoding="utf-8")
        ground.set_editor_property("brush_file", str(scratch))
        yield from stroke(ground, mode.RAISE, 20, 1, [(-100, 100)])
        eq(ground.get_height_at(4,12), 6, "two_hlsl_passes_in_order")
        scratch.write_text("float EditHeight(float h, float w, float cm){return h + 9*w;}\n", encoding="utf-8")
        yield from stroke(ground, mode.RAISE, 20, 1, [(-100, 100)])
        eq(ground.get_height_at(4,12), 15, "hot_edit_next_stroke")
        # Same path, byte count and last-write timestamp: detection must follow contents.
        import os
        stamp = scratch.stat()
        scratch.write_text(scratch.read_text(encoding="utf-8").replace("9*w", "8*w"), encoding="utf-8")
        os.utime(scratch, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        yield from stroke(ground, mode.RAISE, 20, 1, [(-100, 100)])
        eq(ground.get_height_at(4,12), 23, "same_size_same_timestamp_reload")
        scratch.write_text("float EditHeight(float h,float w,float cm){ return DOES_NOT_EXIST; }\n", encoding="utf-8")
        if ground.reload_brush() or not ground.get_editor_property("last_brush_error"):
            raise AssertionError("Invalid HLSL did not produce a diagnostic")
        yield from stroke(ground, mode.RAISE, 20, 1, [(-100, 100)])
        eq(ground.get_height_at(4,12), 31, "bad_shader_retains_last_good")
        ground.set_editor_property("brush_file", str(_plugin_dir / "Brushes" / "Ground.hlsl"))
        assert ground.reload_brush()
        # Exercise explicit save before pending readback is delivered.
        ground.set_editor_property("brush_strength", 12)
        assert ground.begin_stroke()
        ground.apply_dab(ue.Vector(100, -100, 0))
        ground.end_stroke()
        if not levels.save_current_level():
            raise RuntimeError("Save with pending brush data failed")
        if not levels.load_level("/Engine/Maps/Entry") or not levels.load_level(test_level):
            raise RuntimeError("Reopen failed")
        ground = next(a for a in actors.get_all_level_actors() if isinstance(a, ue.DreamGround))
        eq(ground.get_height_at(12,4), 12, "save_before_async_commit")
        eq(ground.get_height_at(4,12), 31, "reload_persistent_height")
        eq(ground.get_road_at(8,8), 0.75, "reload_persistent_road")
        mesh = ue.DreamGroundBakeLibrary.bake_ground(ground, test_mesh)
        if not mesh:
            raise AssertionError("Bake did not return a mesh")
        eq(mesh.get_num_vertices(0), 289, "baked_vertex_count")
        eq(mesh.get_bounding_box().max.z, 31, "baked_bounds_max_z")
        assert mesh.get_material(0).get_path_name().startswith("/DreamComputeShader/Materials/M_DreamGroundBaked")
        checks["standalone_material"] = True
        if ue.DreamGroundBakeLibrary.bake_ground(ground, test_mesh):
            raise AssertionError("Duplicate bake overwrote the existing mesh")
        checks["existing_export_preserved"] = True
        return checks
    finally:
        if not levels.load_level("/Engine/Maps/Entry"):
            raise RuntimeError("Could not unload the temporary ground map")
        for path in [test_mesh, test_level]:
            if ue.EditorAssetLibrary.does_asset_exist(path):
                ue.EditorAssetLibrary.delete_asset(path)
        # UE 5.8 can drop the world from the registry while its saved .umap remains on disk.
        level_file.unlink(missing_ok=True)
        if scratch.exists():
            scratch.unlink()


run_steps("ground", main())
