"""Verify a real Play-In-Editor world owns its simulation and optional gameplay events."""
import sys
import time
from pathlib import Path
import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps


def main():
    level=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor=ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert level.load_level("/DreamComputeShader/Examples/PipelineLab/L_Crowd")
    level.editor_request_begin_play()
    try:
        end=time.monotonic()+40
        sim=None
        while time.monotonic()<end:
            game=editor.get_game_world()
            if game and level.is_in_play_in_editor():
                found=ue.GameplayStatics.get_all_actors_of_class(game,ue.DreamPipelineActor)
                if found:
                    sim=found[0]
                    if sim.inspect_floats("Agents"): break
            yield
        if not sim or not sim.inspect_floats("Agents"):
            raise AssertionError("No initialized runtime pipeline in PIE")
        before=sim.inspect_floats("Agents")[0]
        for _ in range(8):
            yield
        after=sim.inspect_floats("Agents")[0]
        if not after>before: raise AssertionError("The PIE simulation did not advance")
        if not sim.request_next_events("Laps"): raise AssertionError("PIE event output missing")
        end=time.monotonic()+10
        while sim.get_editor_property("received_packets")==0 and time.monotonic()<end: yield
        packet=sim.get_editor_property("last_packet")
        if sim.get_editor_property("received_packets")==0 or packet.get_editor_property("error"):
            raise AssertionError("PIE event callback did not arrive")
        result={"world":game.get_path_name(),"live_agents":sim.inspect_integers("Live")[0],
                "angle_before":before,"angle_after":after,"received_packets":sim.get_editor_property("received_packets")}
    finally:
        level.editor_request_end_play()
    for _ in range(5): yield
    return result


run_steps("pipeline-play",main(),timeout=100)
