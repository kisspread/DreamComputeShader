"""Observe a live torus, exercise moving / toggling / reloading in PIE."""
from pathlib import Path
import json
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
if not levels.load_level("/DreamComputeShader/Examples/PipelineLab/L_FireRing"):
    raise RuntimeError("Cannot load the FireRing example")
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
steps = 0
frames = 0
result = {"assets": sorted(u.EditorAssetLibrary.list_assets("/DreamComputeShader/Examples/PipelineLab/FireRing"))}


def end():
    u.unregister_slate_post_tick_callback(handle)
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)


def tick(dt):
    global steps, frames
    steps += 1
    try:
        if steps > 600:
            raise RuntimeError("PIE timed out")
        if steps == 10:
            levels.editor_request_begin_play()
        if not levels.is_in_play_in_editor() or not editor.get_game_world():
            return
        frames += 1
        if frames not in (16, 32, 48):
            return
        world = editor.get_game_world()
        actors = u.GameplayStatics.get_all_actors_of_class(world,u.DreamFireRing)
        assert len(actors)==1
        actor = actors[0]
        assert not actor.get_editor_property("last_pipeline_error")
        parts = {m.get_name(): m for m in actor.get_components_by_class(u.ProceduralMeshComponent)}
        assert {"SilverRing","Brazier","Fire","TorusSection"} <= parts.keys()
        mid = parts["Fire"].get_material(0)
        cut = parts["TorusSection"].get_material(0).get_texture_parameter_value("Cut")
        gas = mid.get_texture_parameter_value("Flow")
        assert gas != cut
        if frames == 16:
            result["pawn"] = u.GameplayStatics.get_player_pawn(world,0).get_class().get_name()
            assert result["pawn"] == "DreamFireRingViewer"
            result["size"] = [gas.get_editor_property("size_x"),gas.get_editor_property("size_y")]
            assert result["size"] == [352,416]
            assert not parts["TorusSection"].is_visible()
            actor.set_editor_property("ring_offset",u.Vector(4,-18,47))
            actor.set_editor_property("ring_angles",u.Rotator(pitch=20, roll=32))
            actor.set_editor_property("inspect",True)
            actor.set_editor_property("wind",64)
        elif frames == 32:
            assert parts["TorusSection"].is_visible() and mid.get_scalar_parameter_value("Inspect")==1
            assert abs(parts["SilverRing"].get_world_location().z-47)<.01
            actor.set_editor_property("obstacle",False)
            actor.reload_pipeline()
            result["movement_and_section"] = True
        else:
            assert not parts["TorusSection"].is_visible()
            result["obstacle_toggle_and_reload"] = True
            result["plugins"] = [name for name in ("DreamComputeShader", "Compushady", "PluginBrowser")
                                 if name in u.PluginBlueprintLibrary.get_enabled_plugin_names()]
            sources = u.get_editor_subsystem(u.ContentBrowserDataSubsystem).get_active_data_sources()
            result["sources"] = [str(s) for s in sources]
            assert len(result["plugins"]) == 3 and "AssetData" in result["sources"] and len(result["assets"]) >= 5
            u.log("FIRE_RING_PIE " + json.dumps(result))
            folder = Path(u.Paths.project_saved_dir()) / "Validation" / "FireRing"
            folder.mkdir(parents=True, exist_ok=True)
            (folder / "PIE.json").write_text(json.dumps(result, indent=2) + "\n")
            end()
    except Exception:
        end()
        raise


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
