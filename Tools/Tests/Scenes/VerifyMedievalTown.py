"""Read back the shipped medieval-town DCS outputs in an isolated Play-in-Editor world.

Run through Unreal Bridge with exec-file. Edits are made to the PIE duplicate only.
"""
import math
import sys
import time
from array import array
from collections import Counter
from pathlib import Path

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

MAP = "/DreamComputeShader/Examples/PipelineLab/L_MedievalTown"
V = ue.Vector2D


def read(town, name, stride=12):
    values = array("f", town.inspect_floats(name))
    assert values and len(values) % stride == 0, name
    return [tuple(values[n:n+stride]) for n in range(0, len(values), stride)]


def sites(town, name):
    return {i: r for i, r in enumerate(read(town, name, 16)) if r[3] > 0}


def visible(rows):
    return [r for r in rows if r[3] > 0]


def close(a, b, epsilon=0.05):
    assert abs(a-b) <= epsilon, (a, b, epsilon)


def top(row):
    return row[2] + 50 * row[10]


def bottom(row):
    return row[2] - 50 * row[10]


def stroke(town, brush, points):
    assert town.begin_town_stroke(brush, V(*points[0]))
    for p in points[1:]:
        town.extend_town_stroke(V(*p))
    assert town.finish_town_stroke(), town.get_editor_property("brush_message")
    return town.get_editor_property("selected_id")


def baseline(town):
    houses = sites(town, "HouseSites")
    walls = sites(town, "WallSites")
    roads = sites(town, "RoadSites")
    props = sites(town, "StructureSites")
    vegetation = sites(town, "PlantSites")
    assert houses and walls and roads and props and vegetation
    assert town.get_editor_property("road_junctions") > 0
    apertures = read(town, "Windows")
    for i, h in houses.items():
        assert len(visible(apertures[8*i:8*i+8])) == int(h[8])

    ways = {n: read(town, n) for n in ("PavedWays", "DirtWays", "BridgeDecks")}
    beds = read(town, "RoadBeds")
    count = Counter()
    for i, s in roads.items():
        kind = "BridgeDecks" if s[3] == 7 else ("PavedWays" if s[9] == 2 else "DirtWays")
        assert ways[kind][i][3] == 1
        assert all(ways[n][i][3] == 0 for n in ways if n != kind)
        if s[3] == 6 and s[10] > 0.5:
            assert beds[i][3] == 1 and beds[i][10]*100 >= s[10]
            count["filled_approaches"] += 1
        count[kind] += 1
    assert min(count[n] for n in ways) > 0, count
    assert count["filled_approaches"] > 0, "A deck approach should carry visible earth down to the bank"
    road_length = [sum(s[4] for s in roads.values() if s[3] == 6 and (s[9] == 2) == urban)
                   for urban in (False, True)]
    lamps = read(town, "Lanterns")
    lamp_count = [sum(1 for i,s in props.items() if s[3] == 11 and lamps[i][3] and (s[9] == 2) == urban)
                  for urban in (False, True)]
    assert lamp_count[1]/road_length[1] > lamp_count[0]/road_length[0]
    assert any(s[3] == 9 for s in vegetation.values()) and any(s[3] == 10 for s in vegetation.values())
    assert any(s[3] == 12 for s in vegetation.values()) and any(s[3] == 11 for s in props.values())
    assert all(not town.is_river(V(*s[:2])) for s in vegetation.values())

    feet = read(town, "Footings")
    posts = read(town, "Supports")
    steps = read(town, "LandingsAndSteps")
    decks = [s for s in roads.values() if s[3] == 7]
    porches = {(p[13], p[14], p[15]): steps[28*i] for i,p in props.items() if p[3] == 3}
    floors = {(int(h[13]), int(h[15])//64): h[2] for h in houses.values()}
    counts = Counter()
    for i, s in props.items():
        kind = int(s[3])
        if kind in (2, 8):
            shoe = feet[2*i]
            assert shoe[3] == 1 and bottom(shoe) < town.terrain_height(V(*s[:2]))
            if kind == 2 and s[8] > 0.5:
                close(top(shoe), s[2]+s[6])
                assert posts[3*i][3] == 0
                counts["stone_pads"] += 1
                continue
            upper = feet[2*i+1] if kind == 8 else posts[3*i]
            assert upper[3] == 1
            close(top(shoe), bottom(upper))
            close(top(upper), s[2]+s[6])
            if kind == 8:
                # Inland bridge-end foundations can be abutments. Check immersion in the actual channel.
                if town.is_river(V(*s[:2])):
                    assert bottom(shoe) < 0 < top(upper)
                    counts["immersed_piers"] += 1
                nearest = min(decks, key=lambda d: math.dist(s[:2], d[:2]))
                close(top(upper), nearest[2], 4)
            else:
                counts["house_posts"] += 1
        elif kind == 4:
            n = int(s[8])
            treads = visible(steps[28*i:28*i+28])
            assert len(treads) == n
            for a, b in zip(treads, treads[1:]):
                assert 0 < top(b)-top(a) <= 19.05
                close(top(a), bottom(b))
            if s[14] == 14:
                low = porches[(s[13],14,s[15]-1)]
                high = porches[(s[13],14,s[15]+1)]
                close(bottom(treads[0]), top(low))
                close(top(treads[-1]), top(high))
                counts["gallery_stairs"] += 1
            else:
                porch = porches[(s[13],3,s[15]+1)]
                assert porch[3] == 1
                close(top(treads[-1]), top(porch))
            counts["connected_stairs"] += 1
        elif kind == 3 and s[14] == 14:
            slot = int(s[15])//128
            levels = [floors[(int(s[13]),n)] for n in (slot,slot+1)]
            expected = min(levels) if int(s[15])%128 == 0 else max(levels)
            close(top(steps[28*i]), expected)
            counts["gallery_landings"] += 1
    assert all(counts[k] for k in ("house_posts", "stone_pads", "immersed_piers", "connected_stairs", "gallery_landings")), counts
    return houses, walls, {"road_pieces": dict(count), "houses": len(houses), "wall_sections": len(walls),
                           "rural_and_urban_lamps_per_100m": [round(10000*n/d,2) for n,d in zip(lamp_count,road_length)],
                           "vegetation_sites": len(vegetation), "structure_checks": dict(counts)}


def change_vines(town):
    original = dict(town.get_editor_property("parameters"))
    leaves = []
    bricks = read(town, "MasonryBlocks")
    for maturity in (0.0, 0.45, 1.0):
        town.set_editor_property("parameters", {**original, "VineGrowth": maturity})
        assert town.update_inputs(False), town.get_editor_property("last_error")
        leaves.append(len(visible(read(town, "IvyLeaves"))))
    assert leaves[0] == 0 < leaves[1] < leaves[2], leaves
    assert read(town, "MasonryBlocks") == bricks
    town.set_editor_property("parameters", original)
    assert town.update_inputs(False)
    return leaves


def road_edit(town, houses, walls):
    h = min(houses.values(), key=lambda s: math.dist(s[:2], (-2750,-1150)))
    w = min(walls.values(), key=lambda s: math.dist(s[:2], (-3450,h[1])))
    wall_signature = read(town, "MasonryBlocks")
    shell_signature = read(town, "HouseShells")
    road_id = stroke(town, ue.TownBrush.ROAD,
                     [(w[0]-350,w[1]-40),w[:2],h[:2],(h[0]+400,h[1]+15)])
    assert any(s[13] == road_id for s in sites(town, "RoadSites").values())
    assert all(math.dist(row[:2],w[:2])>65 for row in visible(read(town, "MasonryBlocks")))
    assert all(math.dist(row[:2],h[:2])>75 for row in visible(read(town, "HouseShells")))
    assert town.undo_town_edit()
    assert read(town, "MasonryBlocks") == wall_signature and read(town, "HouseShells") == shell_signature

    # A stroke ending in mid-river must stop on the bank; a complete crossing must get a deck.
    y = 2490.0
    x = town.river_center_x(y)
    radius = town.river_width_at(y)
    points = [(x-radius-420, y), (x, y)]
    half_id = stroke(town, ue.TownBrush.ROAD, points)
    half = [s for s in sites(town,"RoadSites").values() if s[13] == half_id]
    assert half and all(s[3] == 6 and not town.is_river(V(*s[:2])) for s in half)
    assert town.undo_town_edit()
    full_id = stroke(town, ue.TownBrush.ROAD, [points[0],(x+radius+420,y)])
    full = [s for s in sites(town,"RoadSites").values() if s[13] == full_id]
    assert any(s[3] == 7 for s in full)
    assert town.undo_town_edit()
    return {"house_and_wall_clear": True, "bridge_on_two_banks_only": True}


def scene_write(town, resource):
    component = next(c for c in town.get_components_by_class(ue.DreamInstanceComponent)
                     if str(c.get_instance_resource_name()) == resource)
    return list(component.inspect_last_scene_write())


def row_edit(town):
    brush = ue.TownBrush.HOUSES
    owner = stroke(town, brush, [(-3730,-2750),(-2410,-2750)])
    new = {i:s for i,s in sites(town,"HouseSites").items() if s[13] == owner}
    assert new, "Test lot did not place houses on the dry terrace"
    for _ in range(5): yield
    previous_write = scene_write(town, "Windows")
    assert town.set_house_row(6, 158.0), town.get_editor_property("last_error")
    edits = {i:s for i,s in sites(town,"HouseSites").items() if s[13] == owner}
    assert edits and all(s[8] == 6 for s in edits.values())
    assert any(s[2] > new[i][2]+40 for i,s in edits.items() if i in new)
    all_windows = read(town, "Windows")
    assert all(len(visible(all_windows[8*i:8*i+8])) == 6 for i in edits)
    for _ in range(7): yield
    report = scene_write(town, "Windows")
    assert len(previous_write) == len(report) == 6 and report[5] > previous_write[5], (previous_write,report)
    # Check the renderer's actual GPU publication, not just CPU-side requested DCS ranges.
    assert 0 < report[1] <= 8*min(edits) < 8*(max(edits)+1) <= report[2] < len(all_windows), report
    assert town.delete_selected_stroke()
    gone = read(town,"Windows")
    assert all(not visible(gone[8*i:8*i+8]) for i in edits)
    assert town.undo_town_edit()
    assert read(town,"Windows") == all_windows
    assert town.redo_town_edit()
    assert read(town,"Windows") == gone
    return {"house_row_size":len(edits), "windows_per_house":6, "window_gpu_publish_span":report[1:3],
            "deleted_window_slots_hidden":True, "undo_and_redo_restore_gpu_rows":True}


def main():
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor=ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP)
    levels.editor_request_begin_play()
    try:
        deadline=time.monotonic()+45
        while time.monotonic()<deadline:
            world=editor.get_game_world()
            if world and levels.is_in_play_in_editor():
                towns=ue.GameplayStatics.get_all_actors_of_class(world,ue.DreamMedievalTown)
                if towns and towns[0].update_inputs(True):
                    break
            yield
        else:
            raise AssertionError("Town did not initialize in PIE")
        town=towns[0]
        assert str(town.get_editor_property("pipeline_file"))=="plugin:MedievalTown.dcomp"
        houses,walls,report=baseline(town)
        before=read(town,"HouseShells")
        for _ in range(5): yield
        assert read(town,"HouseShells")==before
        report["vine_leaf_counts_at_0_45_100_percent"]=change_vines(town)
        report.update(road_edit(town,houses,walls))
        report.update((yield from row_edit(town)))
        report["world"]=world.get_path_name()
        return report
    finally:
        levels.editor_request_end_play()


run_steps("medieval-town",main(),timeout=240)
