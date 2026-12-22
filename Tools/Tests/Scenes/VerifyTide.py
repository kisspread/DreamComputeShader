"""Run via -ExecutePythonScript in the source editor to test the tank in PIE."""
import json
from pathlib import Path
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
assert levels.load_level("/DreamComputeShader/Examples/PipelineLab/L_Tide")
out = Path(u.Paths.project_saved_dir()) / "Validation" / "Tide"
out.mkdir(parents=True, exist_ok=True)
result = {
    "assets": sorted(u.EditorAssetLibrary.list_assets("/DreamComputeShader/Examples/PipelineLab/Tide")),
    "plugins": [k for k in ("DreamComputeShader", "Compushady", "PluginBrowser")
                if k in u.PluginBlueprintLibrary.get_enabled_plugin_names()],
    "sources": [str(s) for s in u.get_editor_subsystem(u.ContentBrowserDataSubsystem).get_active_data_sources()],
    "game_assets": len(u.EditorAssetLibrary.list_assets("/Game")),
    "cases": []
}
assert len(result["plugins"]) == 3 and "AssetData" in result["sources"] and len(result["assets"]) >= 2
steps = frames = 0


def finish():
    u.unregister_slate_post_tick_callback(handle)
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global frames, steps
    steps += 1
    try:
        if steps > 1200:
            raise RuntimeError("PIE did not finish")
        if steps == 10:
            levels.editor_request_begin_play()
        world = editor.get_game_world()
        if not levels.is_in_play_in_editor() or not world:
            return
        frames += 1
        if frames < 8:
            return
        tank, = u.GameplayStatics.get_all_actors_of_class(world, u.DreamTide)
        assert not tank.get_editor_property("last_error")
        if frames == 8:
            pawn = u.GameplayStatics.get_player_pawn(world, 0)
            result["pawn"] = pawn.get_class().get_name()
            assert result["pawn"] == "DreamTideCamera"
        if frames in (8, 72, 136, 200):
            tank.run_case(1 + (frames - 8) // 64)
        if frames in (71, 135, 199, 263):
            case = tank.get_editor_property("scenario")
            elapsed = tank.get_editor_property("time")
            assert elapsed > 0 and case == 1 + len(result["cases"])
            result["cases"].append(case)
            if case == 2:
                assert abs(tank.get_editor_property("tilt")) > .00001
        if frames == 263:
            tank.set_editor_property("paused", True)
            result["pause"] = tank.get_editor_property("time")
        if frames == 277:
            assert tank.get_editor_property("time") == result["pause"]
            u.log("TIDE_PIE_PASS " + json.dumps(result))
            (out / "PIE.json").write_text(json.dumps(result, indent=2))
            finish()
    except Exception:
        finish()
        raise


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
