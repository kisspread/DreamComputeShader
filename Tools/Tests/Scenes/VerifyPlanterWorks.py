"""Exercise the shipped planter workshop in a real PIE world. Run via Unreal Bridge exec-file."""

import math
import sys
import time
from pathlib import Path

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

MAP = "/DreamComputeShader/Examples/PipelineLab/L_PlanterWorks"
PIPELINE = "plugin:PlanterWorks.dcomp"
SLOTS = 12
PITCH = 105.0
FLOWERS = ("Corals", "Golds", "Lilacs")
ROWS_PER_POT = {"Pots": 1, "Stones": 8, "Stems": 13, "Leaves": 24, **dict.fromkeys(FLOWERS, 6)}


def rows(values, stride, expected):
    assert len(values) == stride * expected, (len(values), stride, expected)
    return [tuple(values[i : i + stride]) for i in range(0, len(values), stride)]


def snapshot(sim):
    genome = rows(list(sim.inspect_integers("Genomes")), 4, SLOTS)
    factory = tuple(sim.inspect_integers("Factory"))
    assert len(factory) == 4
    graphics = {}
    for name, count in ROWS_PER_POT.items():
        all_rows = rows(list(sim.inspect_floats(name)), 12, SLOTS * count)
        assert all(math.isfinite(x) for row in all_rows for x in row), name
        graphics[name] = [all_rows[i * count : (i + 1) * count] for i in range(SLOTS)]
    graphics["LineMarks"] = rows(list(sim.inspect_floats("LineMarks")), 12, 33)
    return genome, factory, graphics


def near(a, b, tolerance=0.03):
    assert math.dist(a, b) <= tolerance, (a, b, tolerance)


def check_belt_motion(previous, current):
    before, after = previous[2], current[2]
    # Each row keeps its identity, with different wrap distances for pots and rubber.
    pot_delta = (after["Pots"][0][0][0] - before["Pots"][0][0][0]) % (SLOTS * PITCH)
    wrapped = False
    for a, b in zip(before["LineMarks"][:32], after["LineMarks"][:32]):
        wrapped |= b[0] < a[0]
        near(((b[0] - a[0]) % 1380.0,), (pot_delta,))
        near(a[1:4], b[1:4])
    return wrapped


def check_controls(sim, world):
    # Feed UE's local Enhanced Input subsystem. Nothing writes directly to the action scalars here.
    sim.set_editor_property("run_simulation", False)
    sim.set_editor_property(
        "parameters", {**dict(sim.get_editor_property("parameters")), "BeltSpeed": 55.0}
    )
    assert sim.reset_pipeline(), sim.get_editor_property("last_error")
    pc = ue.GameplayStatics.get_player_controller(world, 0)

    def key(command):
        ue.SystemLibrary.execute_console_command(world, command, pc)

    def travel():
        previous = sim.inspect_floats("Pots")[0]
        step(sim, 0.1)
        return (sim.inspect_floats("Pots")[0] - previous) % (SLOTS * PITCH)

    regular = travel()
    key("Input.+key LeftShift true")
    try:
        for _ in range(3):
            yield
        boosted = travel()
    finally:
        key("Input.-key LeftShift")
    for _ in range(3):
        yield
    released = travel()
    near((regular, boosted, released), (5.5, 16.5, 5.5))
    indicators = []
    for mode in (1, 2, 3, 0):
        existing = rows(sim.inspect_integers("Genomes"), 4, SLOTS)
        key("Input.+key C true")
        try:
            yield
        finally:
            key("Input.-key C")
        yield
        step(sim, 0)
        actual = sim.inspect_integers("Factory")[1]
        assert actual == mode, (actual, mode)
        assert existing == rows(sim.inspect_integers("Genomes"), 4, SLOTS)
        lamp = rows(sim.inspect_floats("LineMarks"), 12, 33)[-1]
        near(lamp[:4], (166.0 - 29.0 * mode, -101.5, 10.5, 1.0))
        indicators.append(lamp[0])
        # Each tap changes the next pot. Already born plants retain their breed and geometry.
        step(sim, PITCH / 55)
        replacement = [
            b for a, b in zip(existing, rows(sim.inspect_integers("Genomes"), 4, SLOTS)) if a != b
        ]
        assert len(replacement) == 1 and replacement[0][3] == mode, replacement
        if mode:
            assert replacement[0][2] == mode - 1
    return {
        "selector_x_by_recipe_1_2_3_0": indicators,
        "default_shift_released_cm_in_100ms": [regular, boosted, released],
        "recipe_key_changes_newborn_only": True,
    }


def stem_tip(row):
    x, y, z, w = row[4:8]
    axis = (2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y))
    return tuple(p + 100 * row[10] * d for p, d in zip(row[:3], axis))


def point_on_stem(point, stem):
    assert stem[3] > 0
    start, end = stem[:3], stem_tip(stem)
    direction = [b - a for a, b in zip(start, end)]
    t = sum((p - a) * d for p, a, d in zip(point, start, direction)) / sum(d * d for d in direction)
    assert -0.001 <= t <= 1.001, (point, start, end)
    near(point, [a + t * d for a, d in zip(start, direction)])


def local_shape(graphics, slot, name):
    base = graphics["Pots"][slot][0]
    return [
        tuple(round(v - base[i], 2) if i < 3 else round(v, 4) for i, v in enumerate(row))
        for row in graphics[name][slot]
        if row[3] > 0
    ]


def check_workpieces(sample, summary):
    genomes, factory, graphics = sample
    serials = [g[0] for g in genomes]
    assert sorted(serials) == list(range(1 + factory[0], SLOTS + factory[0] + 1)), (serials, factory)
    centers = [pots[0] for pots in graphics["Pots"]]
    ordered = sorted(p[0] for p in centers)
    assert all(abs((b - a) - PITCH) < 0.05 for a, b in zip(ordered, ordered[1:])), ordered
    for slot, (serial, _, variety, _) in enumerate(genomes):
        pot = centers[slot]
        assert pot[3] > 0
        near(pot[1:3], (0, 0))
        progress = (pot[0] + 630) / (SLOTS * PITCH)
        assert -0.001 <= progress <= 1.001, progress
        blooms = [graphics[n][slot] for n in FLOWERS]
        stems = graphics["Stems"][slot]
        stones = graphics["Stones"][slot]
        leaves = graphics["Leaves"][slot]
        count = 0
        for k, alternatives in enumerate(zip(*blooms)):
            basal, distal = stems[1 + 2 * k : 3 + 2 * k]
            if basal[3] > 0:
                point_on_stem(basal[:3], stems[0])
            if distal[3] > 0:
                assert basal[3] > 0
                near(stem_tip(basal), distal[:3])
            for i, leaf in enumerate(leaves[4 * k : 4 * k + 4]):
                if leaf[3] > 0:
                    point_on_stem(leaf[:3], basal if i < 2 else distal)
            active = [i for i, row in enumerate(alternatives) if row[3] > 0]
            assert len(active) <= 1, (slot, k, active)
            if active:
                color = active[0]
                assert stems[2 + 2 * k][3] > 0
                near(alternatives[color][:3], stem_tip(stems[2 + 2 * k]))
                count += 1
                summary["palette"].add(color)
        if progress < 0.12:
            assert count == 0 and not any(r[3] > 0 for r in leaves), (slot, progress)
        if progress > 0.89:
            seen_stones = [r for r in stones if r[3] > 0]
            assert seen_stones and any(r[3] > 0 for r in leaves) and count > 0, (slot, progress)
            positions = set()
            for rock in seen_stones:
                radius = math.dist(rock[:2], pot[:2])
                # The mesh fits inside a 6 cm horizontal radius; the inner rim is 23.7 cm.
                assert radius + 6 * max(rock[8:10]) <= 23.7, (slot, radius, rock)
                positions.add(tuple(round(x, 2) for x in rock[:2]))
            assert len(positions) == len(seen_stones)
            summary["mature_serials"].add(serial)
            summary["flower_counts"].add(count)
            summary["varieties"].add(variety)
            summary["stone_scales"].update(round(r[8], 2) for r in seen_stones)
            summary["stone_layouts"].add(
                tuple((round(r[0] - pot[0], 1), round(r[1], 1)) for r in seen_stones)
            )


def step(sim, delta):
    assert sim.step_simulation(delta), sim.get_editor_property("last_error")


def verify(sim):
    sim.set_editor_property("run_simulation", False)
    settings = dict(sim.get_editor_property("parameters"))
    sim.set_editor_property("parameters", {**settings, "BeltSpeed": 230.0})
    assert sim.reset_pipeline(), sim.get_editor_property("last_error")
    step(sim, 0)
    initial = snapshot(sim)
    summary = {
        name: set()
        for name in (
            "palette",
            "mature_serials",
            "flower_counts",
            "varieties",
            "stone_scales",
            "stone_layouts",
        )
    }
    check_workpieces(initial, summary)
    step(sim, 0.02)
    next_frame = snapshot(sim)
    assert initial[0] == next_frame[0]
    for slot in range(SLOTS):
        before = initial[2]["Pots"][slot][0]
        after = next_frame[2]["Pots"][slot][0]
        assert after[0] > before[0]
        if (before[0] + 630) / (SLOTS * PITCH) > 0.5:
            old = local_shape(initial[2], slot, "Stones")
            new = local_shape(next_frame[2], slot, "Stones")
            assert len(old) == len(new)
            for a, b in zip(old, new):
                near(a, b, 0.025)

    previous = next_frame
    wrapped = False
    for tick in range(600):
        step(sim, 0.1)
        if tick % 4:
            continue
        current = snapshot(sim)
        check_workpieces(current, summary)
        wrapped |= check_belt_motion(previous, current)
        for old, new in zip(previous[0], current[0]):
            if new[0] == old[0]:
                assert new == old, (old, new)
            else:
                assert new[0] == old[0] + SLOTS and new[1] != old[1], (old, new)
        previous = current
        if current[1][0] >= 2 * SLOTS:
            break
        yield
    assert previous[1][0] >= 2 * SLOTS, previous[1]
    assert wrapped, "Missing conveyor edge marker wrap"
    assert len(summary["palette"]) == 3 and len(summary["flower_counts"]) >= 2
    assert (
        len(summary["varieties"]) >= 2
        and len(summary["stone_layouts"]) >= 5
        and len(summary["stone_scales"]) >= 3
    )
    assert sim.reset_pipeline(), sim.get_editor_property("last_error")
    step(sim, 0)
    replay = snapshot(sim)
    assert initial == replay, "Equal seed and elapsed time must reconstruct the same plants and placement"

    # Cross exactly one station. Change the stock seed, repeat, and check who inherited it.
    crossing = 1.1 * PITCH / 230
    step(sim, crossing)
    reference_genes = snapshot(sim)[0]
    assert sim.reset_pipeline(), sim.get_editor_property("last_error")
    sim.set_editor_property(
        "parameters", {**settings, "BeltSpeed": 230.0, "Seed": int(settings.get("Seed", 137)) + 1}
    )
    step(sim, crossing)
    new_genes = snapshot(sim)[0]
    replacements = [i for i in range(SLOTS) if initial[0][i][0] != new_genes[i][0]]
    assert len(replacements) == 1
    newborn = replacements[0]
    assert new_genes[newborn][0] == reference_genes[newborn][0]
    assert new_genes[newborn][1] != reference_genes[newborn][1]
    assert all(new_genes[i] == initial[0][i] for i in range(SLOTS) if i != newborn)
    return {
        "completed": previous[1][0],
        "simultaneous_pots": SLOTS,
        "mature_products_checked": len(summary["mature_serials"]),
        "observed_flower_counts": sorted(summary["flower_counts"]),
        "colors_observed": len(summary["palette"]),
        "varieties_observed": len(summary["varieties"]),
        "stone_arrangements": len(summary["stone_layouts"]),
        "same_seed_replay": True,
        "changed_stock_seed_only_affects_newborns": True,
        "belt_markers_move_with_carriers_and_wrap": True,
    }


def main():
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP), MAP
    levels.editor_request_begin_play()
    try:
        deadline = time.monotonic() + 40
        while time.monotonic() < deadline:
            world = editor.get_game_world()
            if world and levels.is_in_play_in_editor():
                actors = ue.GameplayStatics.get_all_actors_of_class(world, ue.DreamPipelineActor)
                sim = next((a for a in actors if a.get_editor_property("pipeline_file") == PIPELINE), None)
                if sim and list(sim.inspect_integers("Genomes")):
                    break
            yield
        else:
            raise AssertionError("PIE failed to initialize PlanterWorks")
        assert sim.get_editor_property("run_simulation")
        before = list(sim.inspect_floats("Pots"))
        for _ in range(6):
            yield
        after = list(sim.inspect_floats("Pots"))
        assert before != after, "The line must auto-advance in ordinary Play"
        camera = ue.GameplayStatics.get_player_controller(world, 0).get_view_target()
        assert isinstance(camera, ue.CameraActor), camera
        report = yield from verify(sim)
        report.update((yield from check_controls(sim, world)))
        report.update(world=world.get_path_name(), camera=camera.get_actor_label())
    finally:
        levels.editor_request_end_play()
    for _ in range(4):
        yield
    return report


run_steps("planter-works", main(), timeout=240)
