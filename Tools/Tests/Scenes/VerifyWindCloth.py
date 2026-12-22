"""GPU acceptance tests for the fixed-topology sail. Run in an isolated D3D12 editor."""
import math
import sys
import time
from pathlib import Path

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

MAP = "/DreamComputeShader/Examples/PipelineLab/L_WeaversWeir"
NX, NY = 33, 25
STEP = 1.0 / 60.0
BALL = (48, 70, -137)


def points(sail):
    flat = list(sail.inspect_floats("Particles"))
    assert len(flat) == 4*NX*NY and all(math.isfinite(x) for x in flat)
    assert all(flat[4*i+3] == (0 if i < NX else 1) for i in range(NX*NY))
    return [tuple(flat[i:i+3]) for i in range(0,len(flat),4)]


def rest(x, y):
    return (10*x-160, 0, -10*y)


def stats(p):
    edges = []
    for i, point in enumerate(p):
        if i%NX: edges.append(math.dist(point,p[i-1]))
        if i>=NX: edges.append(math.dist(point,p[i-NX]))
    strain=sorted(abs(d/10-1) for d in edges)
    distance=[math.dist(point,BALL) for point in p]
    return dict(mean_y_cm=sum(row[1] for row in p)/len(p),
                max_y_cm=max(row[1] for row in p),
                max_warp_weft_strain=strain[-1], p95_warp_weft_strain=strain[int(.95*len(strain))],
                contacts=sum(d<44.06 for d in distance), min_sphere_distance_cm=min(distance),
                pinned_error_cm=max(math.dist(p[x],rest(x,0)) for x in range(NX)))


def advance(sail, frames, frame_seconds):
    for i in range(frames):
        assert sail.advance_simulation(frame_seconds), sail.get_editor_property("last_error")
        if (i+1)%8==0: yield


def pressure(sail, value):
    values=dict(sail.get_editor_property("parameters"))
    values["WindStrength"]=float(value)
    sail.set_editor_property("parameters",values)


def texture_check(sail, world, p):
    offset=sail.get_editor_property("displacement_map")
    normal=sail.get_editor_property("normal_map")
    assert (offset.size_x,offset.size_y)==(NX,NY) and (normal.size_x,normal.size_y)==(NX,NY)
    def rgb(target,x,y):
        c=ue.RenderingLibrary.read_render_target_raw_pixel(world,target,x,y,False)
        return (c.r,c.g,c.b)
    def sub(a,b):
        return tuple(v-w for v,w in zip(a,b))
    def cross(a,b):
        return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])
    pixels=((0,0),(16,0),(1,1),(7,8),(8,8),(21,14),(16,23),(32,24))
    worst_offset=worst_normal=0.
    for x,y in pixels:
        expected=sub(p[x+y*NX],rest(x,y))
        actual=rgb(offset,x,y)
        worst_offset=max(worst_offset, math.dist(expected,actual))
        down=sub(p[x+min(y+1,NY-1)*NX],p[x+max(y-1,0)*NX])
        right=sub(p[min(x+1,NX-1)+y*NX],p[max(x-1,0)+y*NX])
        n=cross(down,right)
        n=tuple(v/math.hypot(*n) for v in n)
        actual_n=rgb(normal,x,y)
        worst_normal=max(worst_normal,math.dist(n,actual_n))
    assert worst_offset<.12 and worst_normal<.01,(worst_offset,worst_normal)
    return dict(checked_vertices=len(pixels),max_offset_error_cm=worst_offset,max_normal_error=worst_normal)


def verify(sail,world):
    sail.set_editor_property("run_simulation",False)
    pc=ue.GameplayStatics.get_player_controller(world,0)
    assert pc.set_wind_enabled(False)
    assert sail.reset_pipeline(),sail.get_editor_property("last_error")
    yield from advance(sail,90,STEP)
    calm=stats(points(sail))
    assert abs(calm["mean_y_cm"])<.02 and calm["pinned_error_cm"]<.001,calm

    # Hold the same game input as the player. With base wind switched off any force must come from Gust.
    cmd=ue.SystemLibrary.execute_console_command
    cmd(world,"Input.+key SpaceBar true",pc)
    try:
        for _ in range(5): yield
        metrics=[]
        for _ in range(24):
            yield from advance(sail,10,STEP)
            metrics.append(stats(points(sail)))
        windy=points(sail)
        peak=max(s["max_y_cm"] for s in metrics)
        stretch=max(s["max_warp_weft_strain"] for s in metrics)
        contact=max(s["contacts"] for s in metrics)
        assert peak>60 and contact>=3, (peak,contact)
        assert all(s["pinned_error_cm"]<.001 for s in metrics)
        assert all(s["min_sphere_distance_cm"]>=43.98 for s in metrics)
        assert stretch<.40 and max(s["p95_warp_weft_strain"] for s in metrics)<.16,stretch
        exports=texture_check(sail,world,windy)
    finally:
        cmd(world,"Input.-key SpaceBar",pc)
    for _ in range(5): yield

    # Once the gust is gone, gravity and damping should bring the textile back towards vertical.
    yield from advance(sail,105,4*STEP)
    settled=stats(points(sail))
    assert abs(settled["mean_y_cm"])<5 and settled["contacts"]==0, settled

    assert pc.set_wind_enabled(True)
    pressure(sail,420)
    assert sail.reset_pipeline()
    yield from advance(sail,120,STEP)
    single=points(sail)
    assert stats(single)["mean_y_cm"]>12
    assert sail.reset_pipeline()
    yield from advance(sail,30,4*STEP)
    batched=points(sail)
    error=max(math.dist(a,b) for a,b in zip(single,batched))
    assert error<.025,error
    return dict(world=world.get_path_name(),fixed_steps_hz=60,particles=NX*NY,rail_pins=NX,
                sampled_gust_seconds=4.,gust_peak_deflection_y_cm=round(peak,3),
                worst_sampled_edge_strain=round(stretch,5),
                worst_sampled_p95_edge_strain=round(max(s["p95_warp_weft_strain"] for s in metrics),5),
                maximum_sampled_contact_vertices=contact,
                minimum_sphere_distance_cm=round(min(s["min_sphere_distance_cm"] for s in metrics),4),
                maximum_pinned_error_cm=max(s["pinned_error_cm"] for s in metrics),
                mean_y_after_7_calm_seconds=round(settled["mean_y_cm"],3),
                equal_time_60_vs_15_fps_max_delta_cm=error, material_fields=exports)


def run():
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor=ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP)
    levels.editor_request_begin_play()
    try:
        deadline=time.monotonic()+40
        while time.monotonic()<deadline:
            world=editor.get_game_world()
            if world and levels.is_in_play_in_editor():
                actors=ue.GameplayStatics.get_all_actors_of_class(world,ue.DreamGridSurface)
                cloth=next((a for a in actors if a.get_editor_property("pipeline_file")=="plugin:WindCloth.dcomp"),None)
                if cloth and cloth.get_editor_property("displacement_map"): break
            yield
        else: raise AssertionError("Missing initialized sail in the PIE workshop")
        return (yield from verify(cloth,world))
    finally:
        levels.editor_request_end_play()


run_steps("wind-cloth",run(),timeout=240)
