"""Tick an editor task without blocking the render thread. Run from a disposable editor process."""
import json
import os
import time
import traceback
from pathlib import Path
import unreal as ue


def run_steps(name, steps, timeout=300):
    project_saved = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir()))
    saved = Path(os.environ.get("DCS_VALIDATION_DIR", project_saved / "Validation"))
    saved.mkdir(parents=True, exist_ok=True)
    result = saved / (name + ".json")
    result.write_text(json.dumps({"status": "running"}), encoding="utf-8")
    clock = time.monotonic()
    handle = None
    active = False
    scripted = "-executepythonscript=" in ue.SystemLibrary.get_command_line().lower()
    if scripted:
        ue.EditorPythonScripting.set_keep_python_script_alive(True)

    def on_tick(delta):
        nonlocal active
        if active:
            return
        active = True
        outcome = None
        try:
            if time.monotonic() - clock > timeout:
                raise TimeoutError(name + " timed out")
            next(steps)
        except StopIteration as done:
            outcome = {"status": "passed", "checks": done.value}
        except Exception:
            outcome = {"status": "failed", "exception": traceback.format_exc()}
        if outcome:
            result.write_text(json.dumps(outcome, indent=2, ensure_ascii=False), encoding="utf-8")
            ue.log("DREAM_RESULT " + name + " " + str(outcome))
            ue.unregister_slate_post_tick_callback(handle)
            if scripted:
                ue.EditorPythonScripting.set_keep_python_script_alive(False)
            else:
                ue.SystemLibrary.quit_editor()
        else:
            active = False

    handle = ue.register_slate_post_tick_callback(on_tick)


def wait_snapshot(ground):
    start = time.monotonic()
    while ground.is_busy():
        if time.monotonic() - start > 25:
            raise TimeoutError("Waiting for the ground GPU snapshot")
        yield


def stroke(ground, mode, radius, strength, points):
    ground.set_editor_property("brush_mode", mode)
    ground.set_editor_property("brush_radius", radius)
    ground.set_editor_property("brush_strength", strength)
    if not ground.begin_stroke():
        raise RuntimeError("Brush unavailable: " + ground.get_editor_property("last_brush_error"))
    try:
        for x, y in points:
            ground.apply_dab(ue.Vector(x, y, 0))
    finally:
        ground.end_stroke()
    yield from wait_snapshot(ground)
