"""Open each installed DCS example in an isolated editor. No package saves or PIE."""
import json
import os
from pathlib import Path
import unreal as u

enabled = set(u.PluginBlueprintLibrary.get_enabled_plugin_names())
needed = {"PluginBrowser", "DreamComputeShader", "Compushady"}
assert needed <= enabled, sorted(needed - enabled)
registry = u.AssetRegistryHelpers.get_asset_registry()
registry.wait_for_completion()
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
content = u.get_editor_subsystem(u.ContentBrowserDataSubsystem)
active = [str(name) for name in content.get_active_data_sources()]
assert "AssetData" in active, active
game = registry.get_assets_by_path("/Game", True)
base = "/DreamComputeShader/Examples"
maps = [base + "/L_DreamGround"] + [
    f"{base}/PipelineLab/L_{name}" for name in (
        "ArchWorkshop", "Cistern", "Crowd", "FireRing", "FishSchool", "MedievalTown", "PlanterWorks",
        "RiverMarket", "SplineStairs", "StonewaterReach", "Tide", "TorchFlow", "WeaversWeir"
    )
]
# ShallowBasin runs inside WeaversWeir. Additional hosts can provide these integration levels.
if "DreamSimulation" in enabled:
    maps.extend(["/DreamSimulation/Examples/L_Verdant", "/DreamSimulation/Examples/L_Reclaim"])
waterworks = "/Game/Experiments/DreamWaterworks/L_DreamWaterworks"
if u.EditorAssetLibrary.does_asset_exist(waterworks):
    maps.append(waterworks)
report = {"plugins": sorted(needed), "sources": active, "game_assets": len(game), "maps": {}, "pipelines": {}}
compute = Path(u.Paths.convert_relative_path_to_full(
    u.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader"))) / "DreamSource" / "Compute"
root = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
if any((root / "Content").rglob("*.uasset")) or any((root / "Content").rglob("*.umap")):
    assert game, "The content browser did not see the host's /Game packages."
for name in maps:
    assert levels.load_level(name), name
    world = editor.get_editor_world()
    assert world.get_path_name().split(".")[0] == name
    current = actors.get_all_level_actors()
    count = len(current)
    # A level can load even if a serialized actor still points at a renamed source.
    if name.startswith(base + "/"):
        for actor in current:
            if not isinstance(actor, u.DreamPipelineActor):
                continue
            source = str(actor.get_editor_property("pipeline_file"))
            if not source:
                continue
            assert source.lower().endswith(".dcomp"), (name, actor.get_name(), source)
            if source.startswith("plugin:"):
                assert (compute / source.removeprefix("plugin:")).is_file(), (name, source)
            report["pipelines"].setdefault(name, []).append(source)
    assert count > 0
    report["maps"][name] = count
    if name == waterworks:
        settings = world.get_world_settings()
        assert settings.get_editor_property("default_game_mode").get_name() == "DreamWaterworksGameMode"
        assert len(u.GameplayStatics.get_all_actors_of_class(world, u.DreamReclaim)) == 1
output = Path(os.environ.get("DCS_VALIDATION_DIR", root / "Saved" / "DreamCompute" / "Reports"))
output.mkdir(parents=True, exist_ok=True)
(output / "Host.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
u.log(f'DCS_HOST_PASS maps={len(maps)} game={len(game)} browser=PluginBrowser assetSource=AssetData')
