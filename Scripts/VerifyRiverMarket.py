"""Exercise traffic in the River Market PIE world. Run from an isolated D3D12 editor through Unreal Bridge."""
from array import array
import math
from pathlib import Path
import struct
import sys
import time
from typing import NamedTuple

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

MAP = "/DreamComputeShader/Examples/PipelineLab/L_RiverMarket"
V2 = ue.Vector2D
ROW = struct.Struct("<8f8I")


class Walker(NamedTuple):
    x: float; y: float; z: float; yaw: float
    progress: float; speed: float; lane: float; density: float
    id: int; goal: int; version: int; state: int
    source: int; target: int; trips: int; bank: int


def roster(sim):
    high = sim.inspect_integers("Occupied")[0]
    words = array("i", sim.inspect_integers("People")[:16*high])
    return {slot: Walker(*row) for slot, row in enumerate(ROW.iter_unpack(words.tobytes())) if row[8]}


def step(sim, delta=0):
    assert sim.step_simulation(delta), sim.get_editor_property("last_error")


def status(sim, test, label):
    # The actor asks for one asynchronous Status packet when changed. Keep the simulation
    # still while polling; subsequent manual substeps must not apply the same command twice.
    end = time.monotonic() + 12
    while time.monotonic() < end:
        yield
        step(sim)
        if test():
            packet = sim.get_editor_property("last_packet")
            assert str(packet.channel) == "Status" and not packet.error
            assert packet.count == packet.available_count == 1 and packet.stride == len(packet.bytes) == 48
            return
    packet=sim.get_editor_property("last_packet")
    raw=bytes(packet.bytes)
    detail={"gpu_totals":list(sim.inspect_integers("Population")), "gpu_seen":list(sim.inspect_integers("Applied")),
            "host_count":sim.get_editor_property("population_count"),"host_refused":sim.get_editor_property("refused_recruits"),
            "readbacks":sim.get_editor_property("received_packets"),"last_status":list(struct.unpack("<8I4f",raw)) if len(raw)==48 else str(packet.error)}
    raise AssertionError(f"{label}: {detail}")


def check_rebuilds(sim, town):
    builds = sim.get_editor_property("route_builds")
    rev = town.get_editor_property("road_revision")
    assert sim.set_crossing(10, True)
    for _ in range(3):
        assert town.update_inputs(True)
        assert sim.update_inputs(True)
        step(sim, 0.05)
    assert town.get_editor_property("road_revision") == rev
    assert sim.get_editor_property("route_builds") == builds
    house = next(s for s in town.get_editor_property("strokes") if s.brush == ue.TownBrush.HOUSES)
    assert town.select_town_stroke(house.points[0])
    assert town.set_house_row((int(house.windows) + 1) % 9,house.foundation_height)
    assert sim.update_inputs() and town.get_editor_property("road_revision") == rev
    assert sim.get_editor_property("route_builds") == builds, "Changing a house reran market pathfinding"
    assert town.undo_town_edit() and sim.update_inputs()


def check_reroute(sim, town):
    assert sim.restart_traffic(160)
    step(sim, 0.05)
    sim.set_editor_property("parameters", {**dict(sim.get_editor_property("parameters")), "Speed": 320.0})
    original = roster(sim)
    candidates = [(s,p) for s,p in original.items() if s not in (0,len(original)-1)
                  and p.goal != p.bank and abs(p.y + 465) < 180 and
                  abs(p.x - town.river_center_x(p.y)) < town.river_width_at(p.y)*0.84]
    assert candidates, "Expected a walker actually occupying the primary bridge"
    slot, picked = min(candidates, key=lambda pair: abs(pair[1].x-town.river_center_x(pair[1].y)))
    sim.pick_villager(V2(picked.x,picked.y))
    yield from status(sim, lambda: sim.get_editor_property("tracked_id") == picked.id, "pick inside primary bridge")
    mark = sim.inspect_floats("Highlight")
    assert mark[3] > 0 and math.dist(mark[:2],picked[:2]) < 1
    direct = sim.get_editor_property("market_distance_cm")
    old_builds = sim.get_editor_property("route_builds")
    assert sim.set_crossing(10, False)
    step(sim)
    retreat = roster(sim)[slot]
    assert retreat.id == picked.id and retreat.version != picked.version and retreat.bank == picked.bank
    assert not town.is_river(V2(retreat.x,retreat.y)), (picked, retreat)
    assert (retreat.x < town.river_center_x(retreat.y)) == (picked.bank == 0)
    bypass = sim.get_editor_property("market_distance_cm")
    assert sim.get_editor_property("route_builds") == old_builds + 1 and bypass > 1.8 * direct
    crossed = None
    for batch in range(125):
        for _ in range(8):
            step(sim, 0.12)
        p = roster(sim)[slot]
        assert p.id == picked.id
        if town.is_river(V2(p.x,p.y)):
            assert p.y > 800 and p.z > 108, p
            crossed = p
            break
        if batch % 3 == 0:
            yield
    assert crossed, "Tracked villager did not use the northern detour"
    assert sim.set_crossing(11, False)
    step(sim, 0.08)
    waiting = roster(sim)[slot]
    assert sim.get_editor_property("market_distance_cm") < 0
    assert waiting.id == picked.id and waiting.state == 2 and waiting.speed == 0
    assert not town.is_river(V2(waiting.x,waiting.y))
    for _ in range(6):
        step(sim, .1)
    assert roster(sim)[slot][:3] == waiting[:3], "Disconnected villager drifted"
    assert sim.set_crossing(10, True)
    step(sim, .1)
    restarted = roster(sim)[slot]
    assert restarted.id == picked.id and restarted.state == 1 and restarted.speed > 0
    assert abs(sim.get_editor_property("market_distance_cm")-direct) < .05
    assert sim.set_crossing(11, True)
    step(sim)
    return {"direct_and_detour_cm": [round(direct,1),round(bypass,1)], "bridge_walker_id": picked.id,
            "occupant_recovered_to_departure_bank": True, "detour_crossing_xy": [round(crossed.x),round(crossed.y)],
            "waited_and_resumed_with_same_id": True}


def check_identity(sim):
    assert sim.restart_traffic(31)
    step(sim, .1)
    before = roster(sim)
    slot,person = list(before.items())[len(before)//2]
    sim.pick_villager(V2(person.x,person.y))
    yield from status(sim, lambda: sim.get_editor_property("tracked_id") == person.id, "pick middle occupant")
    assert sim.retire_tracked()
    yield from status(sim, lambda: sim.get_editor_property("tracked_id") == 0 and
                      sim.get_editor_property("population_count") == 30, "retire selected")
    assert slot not in roster(sim) and sim.inspect_floats("Highlight")[3] == 0
    sim.recruit_villagers(1)
    yield from status(sim, lambda: sim.get_editor_property("population_count") == 31, "reuse hole")
    after=roster(sim)
    reused=after[slot]
    assert reused.id > max(p.id for p in before.values())
    assert {s:p.id for s,p in before.items() if s!=slot} == {s:p.id for s,p in after.items() if s!=slot}
    assert not sim.retire_tracked(), "Expired UI selection retired a new occupant"
    sim.pick_villager(V2(reused.x,reused.y))
    yield from status(sim, lambda: sim.get_editor_property("tracked_id") == reused.id, "pick replacement")
    # Explicitly replay an obsolete retirement token to the GPU while the replacement is selected.
    commands = dict(sim.get_editor_property("parameters"))
    serial = int(sim.inspect_integers("Applied")[1]) + 1
    sim.set_editor_property("parameters",{**commands, "RetireTotal": serial, "RetireId": person.id})
    step(sim)
    assert roster(sim)[slot].id == reused.id
    assert sim.inspect_integers("Population")[0] == 31
    yield
    packet = sim.get_editor_property("last_packet")
    assert len(packet.bytes)==48
    messages=sim.get_editor_property("received_packets")
    for _ in range(20):
        step(sim,.01)
        yield
    assert sim.get_editor_property("received_packets")==messages, "Unexpected readback with no new request"
    return {"reused_slot":slot, "retired_and_new_id":[person.id,reused.id], "stale_handle_rejected":True,
            "on_demand_packet_bytes":48,"idle_ticks_without_readback":20}


def check_density_and_limits(sim):
    probes=[]
    for count in (1, 160):
        assert sim.restart_traffic(count,True)
        for _ in range(5):
            step(sim, .08)
        person=roster(sim)[0]
        assert person.id == 1 and math.isfinite(person.speed)
        probes.append(person)
    lone,crowded=probes
    assert lone.density < .01 and crowded.density > 1.0
    assert 0 < crowded.speed < .75*lone.speed, (lone,crowded)
    assert sim.restart_traffic(9999)
    step(sim,.01)
    sim.recruit_villagers(3)
    yield from status(sim, lambda: sim.get_editor_property("population_count")==10000 and
                      sim.get_editor_property("refused_recruits")==2, "capacity limit")
    totals=list(sim.inspect_integers("Population"))
    all_people=roster(sim)
    assert totals==[10000,10000,0,2] and len({p.id for p in all_people.values()})==10000
    return {"density_probe_speed_cm_s":[round(lone.speed,2),round(crowded.speed,2)],
            "same_id_density":[round(lone.density,1),round(crowded.density,1)],
            "capacity":totals[0],"refused":totals[3]}


def run():
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor=ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP)
    levels.editor_request_begin_play()
    try:
        deadline=time.monotonic()+45
        while time.monotonic()<deadline:
            world=editor.get_game_world()
            if world and levels.is_in_play_in_editor():
                town_actors=ue.GameplayStatics.get_all_actors_of_class(world,ue.DreamTownTraffic)
                if town_actors and town_actors[0].get_editor_property("market_distance_cm")>0:
                    break
            yield
        else:
            raise AssertionError("Market route graph failed to initialize in PIE")
        sim=town_actors[0]
        town=sim.get_editor_property("town")
        assert town.get_world()==world and sim.crossing_open(10) and sim.crossing_open(11)
        sim.set_editor_property("run_simulation",False)
        check_rebuilds(sim,town)
        result=yield from check_reroute(sim,town)
        result.update((yield from check_identity(sim)))
        result.update((yield from check_density_and_limits(sim)))
        result["playing_world"]=world.get_path_name()
        return result
    finally:
        levels.editor_request_end_play()


run_steps("river-market",run(),timeout=240)
