"""Exercise filling, cascading, float response and the closed-valve tail in PIE."""
from pathlib import Path
import json
import os
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
if not levels.load_level("/DreamComputeShader/Examples/PipelineLab/L_Cistern"):
    raise RuntimeError("Cannot load the Cistern example")
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
steps = 0
frames = 0
phase = 0
started = 0
result = {"assets": sorted(u.EditorAssetLibrary.list_assets("/DreamComputeShader/Examples/PipelineLab/Cistern"))}


def end():
    u.unregister_slate_post_tick_callback(handle)
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global steps, frames, phase, started
    steps += 1
    try:
        if steps > 4200:
            raise RuntimeError("PIE timed out")
        if steps == 10:
            levels.editor_request_begin_play()
        if not levels.is_in_play_in_editor() or not editor.get_game_world():
            return
        frames += 1
        world = editor.get_game_world()
        lab = u.GameplayStatics.get_all_actors_of_class(world, u.DreamCisternLab)[0]
        assert not lab.get_editor_property("pipeline_error")
        if phase == 0 and frames > 15:
            result["initial"] = lab.stored_liters()
            assert result["initial"] > 2900 and lab.floor_liters() == 0
            result["bowl_x0"] = lab.container_location(3).x
            lab.set_editor_property("valve",1.0)
            phase = 1
        elif phase == 1 and lab.floor_liters() > 230:
            result["tank"] = lab.stored_liters()
            result["floor"] = lab.floor_liters()
            result["pots"] = [lab.container_liters(i) for i in range(4)]
            result["bowl_x"] = lab.container_location(3).x
            assert result["pots"][0] > 125 and min(result["pots"][1:3]) > 10
            assert result["bowl_x"] > result["bowl_x0"] + 8
            result["residual"] = lab.balance_error_liters()
            assert abs(result["residual"]) < 0.001
            lab.set_editor_property("valve",0.0)
            started = u.GameplayStatics.get_time_seconds(world)
            phase = 2
        elif phase == 2 and u.GameplayStatics.get_time_seconds(world) - started > 1.5:
            result["closed"] = lab.stored_liters()
            lab.reload_water()
            phase = 3
        elif phase == 3 and u.GameplayStatics.get_time_seconds(world) - started > 1.95:
            assert abs(lab.stored_liters()-result["closed"]) < 0.001
            assert abs(lab.balance_error_liters()) < 0.001
            lab.reset_water()
            assert abs(lab.stored_liters()-result["initial"]) < 0.001 and lab.floor_liters()==0
            lab.set_editor_property("valve",0.5)
            lab.set_editor_property("supply",True)
            started = u.GameplayStatics.get_time_seconds(world)
            phase = 4
        elif phase == 4 and u.GameplayStatics.get_time_seconds(world) - started > 1.2:
            assert abs(lab.stored_liters()-result["initial"]) < 0.001 and lab.container_liters(0) > 10
            result["supply_ok"] = True
            result["plugins"] = [name for name in ("DreamComputeShader","Compushady","PluginBrowser")
                                 if name in u.PluginBlueprintLibrary.get_enabled_plugin_names()]
            result["sources"] = [str(s) for s in u.get_editor_subsystem(u.ContentBrowserDataSubsystem).get_active_data_sources()]
            assert len(result["plugins"])==3 and "AssetData" in result["sources"]
            folder = Path(os.environ.get("DCS_VALIDATION_DIR", Path(u.Paths.project_saved_dir()) / "Validation"))/"Cistern"
            folder.mkdir(parents=True,exist_ok=True)
            (folder/"PIE.json").write_text(json.dumps(result, indent=2)+"\n")
            u.log("CISTERN_PIE_OK " + json.dumps(result))
            end()
    except Exception:
        end()
        raise


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
