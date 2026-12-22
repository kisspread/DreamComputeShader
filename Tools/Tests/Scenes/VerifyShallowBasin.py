"""Verify the fixed-step GPU shallow-water flume in the shipped PIE map. Run via Unreal Bridge exec-file."""
import math
from pathlib import Path
import sys
import time

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

MAP = "/DreamComputeShader/Examples/PipelineLab/L_WeaversWeir"
WIDTH = 64
DT = 1.0 / 60.0


def cell(x, y):
    return x + WIDTH * y


def obstacle(x, y):
    return x in (31, 32) and not 26 <= y <= 37


def field(actor):
    data = list(actor.inspect_floats("Water"))
    assert len(data) == WIDTH * WIDTH * 4
    assert all(math.isfinite(v) for v in data), "Non-finite water state"
    return list(zip(data[0::4], data[1::4], data[2::4], data[3::4]))


def surface(water):
    return [h + z if h >= 0 else 0 for h, _, _, z in water]


def volume(water):
    # Each control volume has a 10 x 10 cm base. Convert cm^3 to litres.
    return math.fsum(max(h, 0) for h, _, _, _ in water) * 0.1


def set_input(actor, serial, x, y):
    values = {str(k): v for k, v in actor.get_editor_property("parameters").items()}
    values.update({"PulseSerial": serial, "HitU": x / 63.0, "HitV": y / 63.0, "PaddleSpeed": 112.0})
    actor.set_editor_property("parameters", values)


def step(actor, count):
    for _ in range(count):
        assert actor.step_simulation(DT), actor.get_editor_property("last_error")


def reset(actor, serial):
    set_input(actor, serial, 20, 20)
    assert actor.reset_pipeline(), actor.get_editor_property("last_error")
    seen = list(actor.inspect_integers("LastPulse"))
    assert seen == [serial], (serial, seen, dict(actor.get_editor_property("parameters")))


def verify(actor, world):
    actor.set_editor_property("run_simulation", False)
    reset(actor, 4)
    initial = field(actor)
    wet_indices = []
    for i, row in enumerate(initial):
        if obstacle(i % WIDTH, i // WIDTH):
            assert row == (-1, 0, 0, 0), row
        else:
            h, qx, qy, z = row
            assert 20 < h < 34 and h == -z and qx == qy == 0
            wet_indices.append(i)
    mass = volume(initial)
    step(actor, 24)
    assert field(actor) == initial, "A quiet lake with a varying bed must remain at rest"
    set_input(actor, 5, 31, 20)
    step(actor, 2)
    assert field(actor) == initial, "Solid baffles cannot be disturbed"

    set_input(actor, 6, 20, 20)
    step(actor, 6)
    early = field(actor)
    h_early = surface(early)
    trough = h_early[cell(20, 20)]
    assert -14 < trough < -7, trough
    assert max(abs(v) for i, v in enumerate(h_early) if i % WIDTH >= 33) < .002
    # The material reads the same signed centimetres used by the solver; a flat placeholder would fail this.
    displacement = actor.get_editor_property("displacement_map")
    normals = actor.get_editor_property("normal_map")
    pixel = ue.RenderingLibrary.read_render_target_raw_pixel(world, displacement, 20, 20, False)
    assert abs(pixel.b - trough) < .08, (pixel.b, trough)
    sample = ue.RenderingLibrary.read_render_target_raw_pixel(world, normals, 22, 20, False)
    normal_length = math.sqrt(sample.r**2 + sample.g**2 + sample.b**2)
    assert abs(normal_length - 1) < .01 and sample.b > .6 and sample.a > .05, sample

    step(actor, 24)
    around = field(actor)
    signal = surface(around)
    in_opening = abs(signal[cell(33, 30)])
    in_shadow = abs(signal[cell(33, 20)])
    assert in_opening > .06 and in_shadow < in_opening * .1, (in_opening, in_shadow)
    assert all(around[i] == initial[i] for i in range(WIDTH * WIDTH) if obstacle(i % WIDTH, i // WIDTH))
    for _ in range(11):
        step(actor, 30)
        yield
    late = field(actor)
    remaining = max(map(abs, surface(late)))
    assert remaining < .3 and remaining < .04 * abs(trough), remaining
    volume_error = max(abs(volume(s) - mass) / mass for s in (early, around, late))
    assert volume_error < 2e-5, volume_error
    assert min(late[i][0] for i in wet_indices) > 0

    # The host subdivides render frames. The two frame cadences must reach the same GPU state.
    replays = []
    for fps in (15, 60):
        reset(actor, 30)
        set_input(actor, 31, 20, 20)
        for frame in range(fps):
            actor.advance_simulation(1.0 / fps)
        replays.append(field(actor))
        yield
    error = max(abs(a - b) for p, q in zip(*replays) for a, b in zip(p, q))
    assert error < .001, error

    # Repeated impacts near a sealed outer edge and baffle stress positivity and closed-volume conservation.
    reset(actor, 40)
    for n in range(24):
        x, y = ((0, 1), (30, 20), (32, 31))[n % 3]
        set_input(actor, 41 + n, x, y)
        step(actor, 3)
        if n % 6 == 0:
            yield
    storm = field(actor)
    minimum = min(storm[i][0] for i in wet_indices)
    storm_error = abs(volume(storm)-mass) / mass
    assert minimum > 0 and storm_error < 2e-5, (minimum, storm_error)
    return {"wet_cells": len(wet_indices), "sealed_baffle_cells": WIDTH**2-len(wet_indices),
            "quiescent_lake_exact": True, "pulse_trough_cm_at_0_1s": trough,
            "opening_wave_cm_at_0_5s": in_opening, "baffle_shadow_cm_at_0_5s": in_shadow,
            "residual_peak_cm_at_6s": remaining, "initial_litres": mass,
            "max_relative_mass_error": max(storm_error, volume_error), "stress_min_depth_cm": minimum,
            "dt_15_vs_60_max_state_error": error, "gpu_surface_pixel_z_cm": pixel.b,
            "gpu_normal_length": normal_length}


def main():
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP)
    levels.editor_request_begin_play()
    try:
        deadline = time.monotonic() + 45
        found = None
        while time.monotonic() < deadline:
            world = editor.get_game_world()
            if world and levels.is_in_play_in_editor():
                actors = ue.GameplayStatics.get_all_actors_of_class(world, ue.DreamPipelineActor)
                found = next((a for a in actors if a.get_editor_property("pipeline_file").endswith("ShallowBasin.dcomp")), None)
                if found and found.get_editor_property("displacement_map"):
                    break
            yield
        else:
            raise RuntimeError("No live basin in L_WeaversWeir")
        result = yield from verify(found, world)
        result["world"] = world.get_path_name()
        return result
    finally:
        levels.editor_request_end_play()


run_steps("shallow-basin", main(), timeout=210)
