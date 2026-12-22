"""D3D12 acceptance for terrain capture, compact shallow water, gate and material outputs in the saved map."""

import math
from pathlib import Path
import sys
import time

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps  # noqa: E402 -- The plugin path is added at runtime.

MAP = "/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach"
W, H, TILE = 192, 128, 8
N, TILES = W * H, (W // TILE) * (H // TILE)
DT = 1.0 / 60.0
LITRES_PER_CM = 0.4  # 20 cm x 20 cm x 1 cm = 400 cm3


def world_xy(i):
    return ((i % W - (W - 1) / 2) * 20.0, (i // W - (H - 1) / 2) * 20.0)


def uv(x, y):
    return ue.Vector2D(x / ((W - 1) * 20.0) + 0.5, y / ((H - 1) * 20.0) + 0.5)


def nearest(x, y):
    return round(x / 20.0 + (W - 1) / 2) + W * round(y / 20.0 + (H - 1) / 2)


def tile(i):
    return i % W // TILE + (W // TILE) * (i // W // TILE)


def disk(x, y, radius):
    return [i for i in range(N) if (world_xy(i)[0] - x) ** 2 + (world_xy(i)[1] - y) ** 2 <= radius**2]


def params(sim):
    return {str(k): v for k, v in sim.get_editor_property("parameters").items()}


def configure(sim, **changes):
    p = params(sim)
    p.update(changes)
    sim.set_editor_property("parameters", p)


def field(sim, name, stride=4):
    data = list(sim.inspect_floats(name))
    assert len(data) == stride * N and all(map(math.isfinite, data)), (name, len(data))
    return data


def state(sim):
    water = field(sim, "Water")
    memory = field(sim, "Memory")
    assert min(water[::4]) >= -1.0e-6
    assert min(water[3::4]) >= -1.0e-5 and max(water[3::4]) <= 1.0001
    assert min(memory[::4]) >= -1.0e-5 and max(memory[::4]) <= 1.0001
    return water, memory


def ledger(snapshot, initial=0):
    water, memory = snapshot
    values = [math.fsum(x) * LITRES_PER_CM for x in (water[::4], memory[1::4], memory[2::4], memory[3::4])]
    live, added, removed, discarded = values
    residual = live - initial - added + removed + discarded
    tolerance = max(0.015, 2.0e-4 * max(1.0, initial, added))
    assert abs(residual) < tolerance, ("water budget in litres", values, initial, residual, tolerance)
    return live, added, removed, discarded, residual


def reset(sim, defaults, **changes):
    setup = {
        **defaults,
        "InitialLevel": -100000.0,
        "UseSavedInitial": 0,
        "SourceA": 0,
        "SourceB": 0,
        "Drain": 0,
        "Outlet": 0,
        "StageEnabled": 0,
        "DenseMode": 0,
        "TapSerial": 0,
        **changes,
    }
    sim.set_editor_property("parameters", setup)
    assert sim.reset_pipeline(), sim.get_editor_property("last_error")


def step(sim):
    assert sim.step_simulation(DT), sim.get_editor_property("last_error")


def advance(sim, count):
    remaining = count
    calls = 0
    while remaining:
        steps = min(4, remaining)
        assert sim.advance_simulation(steps * DT), sim.get_editor_property("last_error")
        remaining -= steps
        calls += 1
        if calls % 8 == 0:
            yield


def active(sim):
    count = list(sim.inspect_integers("TileCount"))
    assert len(count) == 1 and 0 <= count[0] <= TILES, count
    coords = list(sim.inspect_integers("TileList"))[: count[0]]
    ids = set(coords)
    assert len(ids) == count[0] and all(0 <= p < TILES for p in ids), (
        "invalid compact coordinates",
        count,
        coords,
    )
    return ids


def compare(a, b, tolerances):
    maxima = []
    for lane, limit in enumerate(tolerances):
        delta = max(abs(x - y) for x, y in zip(a[lane::4], b[lane::4]))
        assert delta <= limit, ("sparse/dense discrepancy", lane, delta, limit)
        maxima.append(delta)
    return maxima


def capture_ground(sim, world):
    components = [
        comp
        for owner in ue.GameplayStatics.get_all_actors_with_tag(world, "WatershedBed")
        for comp in owner.get_components_by_class(ue.PrimitiveComponent)
    ]
    assert components, "No tagged scene geometry to verify captured height"
    transform = sim.get_actor_transform()
    bed = field(sim, "Bed", 1)
    errors = []
    for x, y in [
        (-1570, -270),
        (-760, 750),
        (-490, -220),
        (-210, -110),
        (55, 70),
        (650, -30),
        (940, -100),
        (1350, -80),
        (-1300, 900),
        (-1100, -750),
        (640, 800),
    ]:
        i = nearest(x, y)
        cx, cy = world_xy(i)
        top = ue.MathLibrary.transform_location(transform, ue.Vector(cx, cy, 4000))
        bottom = ue.MathLibrary.transform_location(transform, ue.Vector(cx, cy, -4000))
        hits = []
        for component in components:
            hit = component.line_trace_component(top, bottom, True, False, False)
            if hit:
                hits.append(ue.MathLibrary.inverse_transform_location(transform, hit[0]).z)
        assert hits, ("missing terrain collision", cx, cy)
        errors.append(abs(bed[i] - max(hits)))
    assert max(errors) < 0.8 and max(bed) - min(bed) > 80, (errors, min(bed), max(bed))
    return {
        "terrain_triangle_probes": len(errors),
        "max_bed_error_cm": max(errors),
        "bed_height_span_cm": max(bed) - min(bed),
    }


def geometry_revision(sim, world):
    # Edit one real surveyed stone only in the disposable PIE world. A checkpoint for the old
    # bed must survive as a handle but be rejected while its underlying terrain differs.
    beds = ue.GameplayStatics.get_all_actors_with_tag(world, "WatershedBed")
    stone = next(a for a in beds if a.get_actor_label() == "Reach | surveyed outcrop 4")
    mesh = stone.static_mesh_component
    mobility = mesh.get_editor_property("mobility")
    original = stone.get_actor_location()
    before = field(sim, "Bed", 1)
    sim.pulse_at(uv(-970, -310), 37)
    step(sim)
    saved = state(sim)
    assert sim.capture_checkpoint()
    mesh.set_mobility(ue.ComponentMobility.MOVABLE)
    try:
        stone.set_actor_location(original + ue.Vector(0, 0, 55), False, True)
        yield
        assert sim.recapture_terrain(), sim.get_editor_property("river_message")
        moved = field(sim, "Bed", 1)
        amount = [b - a for a, b in zip(before, moved)]
        footprint = sum(d > 0.05 for d in amount)
        assert 3 <= footprint < 250 and min(amount) > -0.03 and abs(max(amount) - 55) < 0.1, (
            footprint,
            min(amount),
            max(amount),
        )
        sim.pulse_at(uv(-970, -310), 23)
        yield from advance(sim, 5)
        before_rejection = state(sim)
        assert before_rejection != saved
        assert not sim.restore_checkpoint(), "A checkpoint from another bed was accepted"
        assert state(sim) == before_rejection, (
            "Refusing an old checkpoint modified the live water or wet history"
        )
    finally:
        stone.set_actor_location(original, False, True)
        mesh.set_mobility(mobility)
    yield
    assert sim.recapture_terrain(), sim.get_editor_property("river_message")
    assert field(sim, "Bed", 1) == before and sim.restore_checkpoint(), sim.get_editor_property(
        "river_message"
    )
    assert state(sim) == saved
    base = next(a for a in beds if a.get_actor_label() == "Reach | surveyed bedrock")
    component = base.static_mesh_component
    base_mobility = component.get_editor_property("mobility")
    base_location = base.get_actor_location()
    last_capture = sim.get_editor_property("bed_capture_count")
    component.set_mobility(ue.ComponentMobility.MOVABLE)
    try:
        # Uncover part of the survey grid. Keep the old bed, capture revision and water
        # as one committed state even when a scene query cannot produce every cell.
        base.set_actor_location(base_location + ue.Vector(12000, 0, 0), False, True)
        yield
        assert not sim.recapture_terrain(), "A partially missing terrain survey succeeded"
        assert sim.get_editor_property("bed_capture_count") == last_capture
        assert field(sim, "Bed", 1) == before and state(sim) == saved
        for xy in ((-1570, -270), (1350, -80), (640, 800)):
            i = nearest(*xy)
            assert abs(sim.sample_bed_local(ue.Vector2D(*world_xy(i))) - before[i]) < 0.01
    finally:
        base.set_actor_location(base_location, False, True)
        component.set_mobility(base_mobility)
    yield
    assert sim.recapture_terrain() and field(sim, "Bed", 1) == before
    return {
        "raised_terrain_footprint_cells": footprint,
        "recaptured_terrain_lift_cm": max(amount),
        "mismatched_checkpoint_rejected_without_state_change": True,
        "incomplete_survey_preserved_existing_bed": True,
    }


def compact_replay(sim, defaults, world):
    snapshots = []
    counts = []
    wet_areas = []
    max_water_error = [0.0] * 4
    max_memory_error = [0.0] * 4
    for dense in (0, 1):
        reset(sim, defaults, DenseMode=dense)
        step(sim)
        empty = len(active(sim))
        assert empty == (TILES if dense else 0), ("dry dispatch", dense, empty)
        assert not any(state(sim)[0][::4]), "dry reset retains water"
        p = uv(-970, -310)  # just inside a tile boundary in the main channel
        sim.pulse_at(p, 48)
        elapsed = 0
        for target in (1, 8, 32, 120):
            yield from advance(sim, target - elapsed)
            elapsed = target
            current = state(sim)
            ledger(current)
            ids = active(sim)
            wet = {tile(i) for i, h in enumerate(current[0][::4]) if h > 0.025}
            assert wet and wet.issubset(ids), (len(wet), sorted(wet - ids))
            if dense:
                assert len(ids) == TILES
                ref = snapshots[(1, 8, 32, 120).index(target)]
                wdiff = compare(current[0], ref[0], (0.02, 0.22, 0.22, 0.002))
                mdiff = compare(current[1], ref[1], (0.002, 0.02, 0.02, 0.02))
                max_water_error = list(map(max, max_water_error, wdiff))
                max_memory_error = list(map(max, max_memory_error, mdiff))
            else:
                assert 0 < len(ids) < TILES
                snapshots.append(current)
                counts.append(len(ids))
                wet_areas.append(wet)
        plan = sim.dump_plan()
        assert "indirect=TileCount (workgroup count" in plan, plan
    assert wet_areas[-1] - wet_areas[0], ("wetting front did not enter another tile", wet_areas)
    wet, mem = snapshots[-1]
    peak = max(range(N), key=lambda i: wet[i * 4])
    normals = sim.get_editor_property("normal_map")
    flow = sim.get_editor_property("flow_wet_map")
    offset = sim.get_editor_property("displacement_map")
    bed = field(sim, "Bed", 1)

    def pixel(tex, i):
        return ue.RenderingLibrary.read_render_target_raw_pixel(world, tex, i % W, i // W, False)

    pt = pixel(offset, peak)
    n = pixel(normals, peak)
    aux = pixel(flow, peak)
    depth = wet[4 * peak]
    assert abs(pt.b - bed[peak] - depth) < 0.08 and abs(pt.a - depth) < 0.04, (pt, bed[peak], depth)
    assert abs(aux.b - mem[4 * peak]) < 0.01 and abs(aux.a - depth) < 0.04
    assert (
        abs(n.a - wet[4 * peak + 3]) < 0.01 and abs(math.sqrt(n.r * n.r + n.g * n.g + n.b * n.b) - 1) < 0.015
    )
    mass = ledger(snapshots[-1])
    return {
        "total_tiles": TILES,
        "sparse_tile_counts": counts,
        "wet_tile_counts": [len(v) for v in wet_areas],
        "sparse_dense_max_depth_error_cm": max_water_error[0],
        "max_water_channel_errors": max_water_error,
        "max_memory_channel_errors": max_memory_error,
        "pulse_litres": mass[1],
        "pulse_budget_error_litres": mass[4],
        "probe_depth_cm": depth,
        "probe_speed_cm_s": math.hypot(aux.r, aux.g),
    }


def sources_and_stage(sim, defaults):
    reset(sim, defaults, SourceA=1, SourceB=1)
    yield from advance(sim, 20)
    w, m = state(sim)
    a = sum(m[4 * i + 1] for i in disk(-1570, -270, 250))
    b = sum(m[4 * i + 1] for i in disk(-760, 750, 250))
    assert a > 1 and b > 1, (a, b)
    both_input = ledger((w, m))[1]
    configure(sim, SourceA=0)
    yield from advance(sim, 20)
    w, m = state(sim)
    assert abs(sum(m[4 * i + 1] for i in disk(-1570, -270, 250)) - a) < 0.01
    assert sum(m[4 * i + 1] for i in disk(-760, 750, 250)) > b + 1
    mass = ledger((w, m))
    configure(sim, SourceB=0)
    yield from advance(sim, 35)
    detached = state(sim)
    later = ledger(detached)
    assert abs(later[1] - mass[1]) < 0.01 and max(abs(x - y) for x, y in zip(w[::4], detached[0][::4])) > 0.01
    reset(sim, defaults)
    bed = field(sim, "Bed", 1)
    station = nearest(1350, -80)
    configure(sim, StageEnabled=1, TargetStage=bed[station] + 55)
    yield from advance(sim, 60)
    supplied = ledger(state(sim))
    configure(sim, TargetStage=bed[station] - 120)
    yield from advance(sim, 60)
    removed = ledger(state(sim))
    assert supplied[1] > 1 and removed[2] - supplied[2] > 1, (supplied, removed)
    # With the stage inactive, this separate drain uses the remaining local water.
    reset(sim, defaults)
    sim.pulse_at(uv(1350, -80), 60)
    step(sim)
    configure(sim, Drain=1)
    yield from advance(sim, 15)
    drained = ledger(state(sim))
    assert drained[2] > 0.1, drained
    outfalls = []
    for open_east in (0, 1):
        reset(sim, defaults, Outlet=open_east)
        sim.pulse_at(uv(1885, -340), 55)
        yield from advance(sim, 30)
        outfalls.append(ledger(state(sim))[2])
    assert outfalls[0] < 0.001 and outfalls[1] > 1, ("sealed/open eastern outfall litres", outfalls)
    return {
        "two_source_input_litres": both_input,
        "independent_inlet_switches": True,
        "evolves_after_source_stop": True,
        "stage_added_litres": supplied[1],
        "stage_removed_litres": removed[2] - supplied[2],
        "independent_drain_litres": drained[2],
        "sealed_open_boundary_outflow_litres": outfalls,
    }


def river_front(sim, defaults):
    # A physical flood must reach the two branches, confluence and lower pool from the actual
    # remote headwaters. Do not seed water in any of the downstream observation zones.
    sim.set_gate_open(True)
    reset(sim, defaults, SourceA=1, SourceB=1)
    probes = {
        "west reach": disk(-920, -315, 120),
        "north reach": disk(-435, 525, 120),
        "confluence": disk(45, 36, 140),
        "lower pool": disk(1100, -120, 175),
    }
    first = {}
    for block in range(1, 31):
        yield from advance(sim, 120)
        water = field(sim, "Water")
        for name, ids in probes.items():
            if name not in first and LITRES_PER_CM * math.fsum(water[4 * i] for i in ids) > 4:
                first[name] = 2 * block
        if len(first) == len(probes):
            break
    assert set(first) == set(probes), ("observed flood arrival times in seconds", first)
    assert first["lower pool"] > first["confluence"], first
    snapshot = state(sim)
    live, added, removed, _, error = ledger(snapshot)
    return {
        "first_reach_seconds": first,
        "sample_period_seconds": 2,
        "flowing_volume_litres": live,
        "upstream_input_litres": added,
        "flowing_budget_error_litres": error,
        "flowing_compact_tiles": len(active(sim)),
    }


def gate_and_checkpoint(sim, defaults):
    assert sim.set_gate_open(False) is not False
    reset(sim, defaults)
    closed_bed = field(sim, "Bed", 1)
    assert sim.set_gate_open(True) is not False
    step(sim)
    open_bed = field(sim, "Bed", 1)
    delta = [i for i, (c, o) in enumerate(zip(closed_bed, open_bed)) if c - o > 4]
    assert len(delta) > 2 and all(160 < world_xy(i)[0] < 460 for i in delta), ("gate samples", len(delta))
    assert sim.set_gate_open(False) is not False
    reset(sim, defaults)
    # Both branches start from exactly one snapshot immediately upstream of the closing face.
    sim.pulse_at(uv(130, 0), 95)
    step(sim)
    source = state(sim)
    assert sim.capture_checkpoint()
    downstream = disk(515, -10, 148)

    def past_gate(w):
        return LITRES_PER_CM * math.fsum(w[4 * i] for i in downstream)

    yield from advance(sim, 140)
    shut = state(sim)
    closed_volume = past_gate(shut[0])
    assert sim.restore_checkpoint()
    restored = state(sim)
    assert source == restored, "Water or wetness/foam/ledger changed in checkpoint round trip"
    yield from advance(sim, 140)
    replay = state(sim)
    compare(shut[0], replay[0], (0.003, 0.05, 0.05, 0.003))
    compare(shut[1], replay[1], (0.003, 0.005, 0.005, 0.005))
    assert sim.restore_checkpoint()
    assert sim.set_gate_open(True) is not False
    yield from advance(sim, 140)
    opened = state(sim)
    open_volume = past_gate(opened[0])
    assert open_volume > closed_volume + 3, ("no downstream release", closed_volume, open_volume)
    balance = ledger(opened)
    peak_foam = max(opened[0][3::4])
    assert peak_foam > 0.001, peak_foam
    # Restore the captured gate as well as the state after manipulating both.
    assert sim.restore_checkpoint()
    assert field(sim, "Bed", 1) == closed_bed
    # Bake only into this disposable PIE copy. The normal restart control must reconstruct
    # the same water, foam, wet banks and selected gate even after all of them have changed.
    assert sim.bake_initial_water()
    baked = state(sim)
    sim.set_gate_open(True)
    yield from advance(sim, 16)
    assert sim.restart_reach(False)
    assert state(sim) == baked and field(sim, "Bed", 1) == closed_bed
    sim.set_editor_property("use_baked_initial", False)
    return {
        "gate_cells_changed": len(delta),
        "gate_lowering_cm": max(closed_bed[i] - open_bed[i] for i in delta),
        "closed_downstream_litres": closed_volume,
        "open_downstream_litres": open_volume,
        "open_foam_max": peak_foam,
        "gate_budget_error_litres": balance[4],
        "checkpoint_exact": True,
        "checkpoint_replay": True,
        "baked_restart_exact": True,
    }


def afterimage_and_clock(sim, defaults):
    reset(sim, defaults)
    p = uv(-970, -310)
    # Pause transport, stamp water and remove it using the public brush. Start from an
    # exactly dry bed with a wet footprint, then let normal fixed steps dry it out.
    sim.pulse_at(p, 38)
    assert sim.step_simulation(0)
    old = state(sim)
    sim.pulse_at(p, -180)
    assert sim.step_simulation(0)
    now = state(sim)
    erased = [i for i in range(N) if old[0][4 * i] > 1 and now[0][4 * i] < 0.05 and now[1][4 * i] > 0.01]
    assert erased, "Retreating water left no intensity on the cleared cells"
    yield from advance(sim, 120)
    faded = state(sim)
    witnesses = [i for i in erased if faded[0][4 * i] < 0.05 and faded[1][4 * i] < now[1][4 * i] - 0.003]
    assert witnesses, "Cleared terrain failed to dry"
    yield from advance(sim, 380)
    retired = len(active(sim))
    assert retired == 0, ("Dry historical tiles stayed scheduled", retired)
    ledger(state(sim))
    frames = []
    for fps in (15, 60):
        reset(sim, defaults)
        sim.pulse_at(p, 38)
        for f in range(fps):
            assert sim.advance_simulation(1 / fps), sim.get_editor_property("last_error")
            if f % 15 == 0:
                yield
        frames.append(state(sim))
    discrepancy = compare(frames[0][0], frames[1][0], (0.002, 0.01, 0.01, 0.001))
    return {
        "drying_witness_cells": len(witnesses),
        "tiles_after_full_drying": retired,
        "equal_time_15_60_depth_error_cm": discrepancy[0],
    }


def lake_at_rest(sim, defaults):
    bed = field(sim, "Bed", 1)
    level = bed[nearest(1350, -80)] + 27.0
    reset(sim, defaults, InitialLevel=level)
    first = state(sim)
    wet = [i for i, h in enumerate(first[0][::4]) if h > 0.05]
    assert 5 < len(wet) < N // 2, ("expected partial lake", len(wet), level)
    assert max(abs(bed[i] + first[0][4 * i] - level) for i in wet) < 0.002
    initial = LITRES_PER_CM * math.fsum(first[0][::4])
    yield from advance(sim, 60)
    last = state(sim)
    peak = max(abs(a - b) for a, b in zip(first[0][::4], last[0][::4]))
    assert peak < 0.02 and max(last[0][3::4]) < 0.001, ("lake at rest", peak)
    ledger(last, initial)
    return {"lake_wet_cells": len(wet), "lake_level_after_1s_max_drift_cm": peak}


def main():
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP)
    levels.editor_request_begin_play()
    try:
        expiry = time.monotonic() + 65
        while time.monotonic() < expiry:
            world = editor.get_game_world()
            sims = (
                ue.GameplayStatics.get_all_actors_of_class(world, ue.DreamWatershed)
                if world and levels.is_in_play_in_editor()
                else []
            )
            if sims and sims[0].get_editor_property("flow_wet_map"):
                sim = sims[0]
                break
            yield
        else:
            raise RuntimeError("No live StonewaterReach solver initialized in Play")
        sim.set_editor_property("run_simulation", False)
        sim.set_editor_property("use_baked_initial", False)
        defaults = params(sim)
        assert sim.set_gate_open(False) is not False
        reset(sim, defaults)
        report = capture_ground(sim, world)
        report.update((yield from geometry_revision(sim, world)))
        for name, case in (
            ("resting partial lake", lake_at_rest),
            ("compact dispatch", compact_replay),
            ("sources and water level", sources_and_stage),
            ("gate and checkpoint", gate_and_checkpoint),
            ("drying and fixed clock", afterimage_and_clock),
            ("authored remote headwaters", river_front),
        ):
            ue.log("Watershed QA: " + name)
            args = (sim, defaults, world) if case == compact_replay else (sim, defaults)
            report.update((yield from case(*args)))
        report["world"] = world.get_path_name()
        return report
    finally:
        levels.editor_request_end_play()


run_steps("stonewater-reach", main(), timeout=480)
