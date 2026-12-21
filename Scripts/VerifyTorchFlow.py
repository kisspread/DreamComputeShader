"""Exercise PIE duplication, per-instance RT creation and light/field toggles."""
from pathlib import Path
import json
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
if not levels.load_level("/DreamComputeShader/Examples/PipelineLab/L_TorchFlow"):
    raise RuntimeError("Cannot load the TorchFlow example")
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
steps = 0
frames = 0
result = {"assets": sorted(u.EditorAssetLibrary.list_assets("/DreamComputeShader/Examples/PipelineLab/TorchFlow"))}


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
        torches = u.GameplayStatics.get_all_actors_of_class(world, u.DreamFluidTorch)
        assert len(torches) == 1
        actor = torches[0]
        light = actor.get_component_by_class(u.PointLightComponent)
        meshes = actor.get_components_by_class(u.ProceduralMeshComponent)
        assert len(meshes) == 3
        mid = next(x for x in (m.get_material(0) for m in meshes) if isinstance(x, u.MaterialInstanceDynamic))
        rt = mid.get_texture_parameter_value("Flow")
        if frames == 16:
            assert light.is_visible() and mid.get_scalar_parameter_value("Inspect") == 0
            result["viewer"] = u.GameplayStatics.get_player_pawn(world, 0).get_class().get_name()
            result["flow"] = [rt.get_editor_property("size_x"), rt.get_editor_property("size_y")]
            result["meshComponents"] = len(meshes)
            assert isinstance(rt, u.TextureRenderTarget2DArray)
            result["slices"] = rt.get_editor_property("slices")
            assert result["slices"] == 1 and mid.get_scalar_parameter_value("SliceIndex") == 0
            actor.set_editor_property("inspect", True)
            actor.set_editor_property("enable_light", False)
        elif frames == 32:
            assert result["viewer"] == "DreamTorchViewer" and result["flow"] == [256, 320]
            assert not light.is_visible() and mid.get_scalar_parameter_value("Inspect") == 1
            result["displayAndLightToggle"] = True
            actor.reload_dcs()
            actor.set_editor_property("wind", 35)
        else:
            assert not actor.get_editor_property("last_pipeline_error")
            result["reloaded"] = True
            result["plugins"] = [name for name in ("DreamComputeShader", "Compushady", "PluginBrowser")
                                 if name in u.PluginBlueprintLibrary.get_enabled_plugin_names()]
            sources = u.get_editor_subsystem(u.ContentBrowserDataSubsystem).get_active_data_sources()
            result["sources"] = [str(s) for s in sources]
            assert len(result["plugins"]) == 3 and "AssetData" in result["sources"] and len(result["assets"]) >= 5
            u.log("TORCH_FLOW_PIE " + json.dumps(result))
            folder = Path(u.Paths.project_saved_dir()) / "Validation" / "TorchFlow"
            folder.mkdir(parents=True, exist_ok=True)
            (folder / "PIE.json").write_text(json.dumps(result, indent=2) + "\n")
            end()
    except Exception:
        end()
        raise


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_slate_post_tick_callback(tick)
