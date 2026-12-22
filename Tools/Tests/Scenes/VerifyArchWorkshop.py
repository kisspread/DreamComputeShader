"""Check GPU topology, normal generation and actual indexed rasterization in the editor and PIE."""
import math
import struct
import sys
import time
from collections import Counter
from pathlib import Path

import unreal as ue

PLUGIN = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(PLUGIN / "Scripts"))
from DreamEditorRun import run_steps
from VerifyArchCapture import capture_depth, is_wall_depth

MAP = "/DreamComputeShader/Examples/PipelineLab/L_ArchWorkshop"
SIZE = 160
V = ue.Vector


def rows(data, count):
    return [tuple(data[i*4:i*4+3]) for i in range(count)]


def geometry(wall):
    nv, ni, segments, opened = list(wall.inspect_integers("Layout"))[:4]
    assert ni == wall.inspect_integers("IndexCount")[0] and ni % 3 == 0
    indices = list(wall.inspect_integers("Indices"))[:ni]
    positions = rows(list(wall.inspect_floats("Positions")), nv)
    normals = rows(list(wall.inspect_floats("Normals")), nv)
    assert min(indices) >= 0 and max(indices) < nv and len(set(indices)) < ni
    assert all(math.isfinite(x) for p in positions for x in p)
    assert all(abs(math.sqrt(sum(x*x for x in normals[i]))-1) < .002 for i in set(indices))
    edges = Counter()
    for k in range(0, ni, 3):
        face=indices[k:k+3]
        a,b,c = (positions[i] for i in face)
        u = tuple(y-x for x,y in zip(a,b))
        v = tuple(y-x for x,y in zip(a,c))
        n = tuple(u[(i+1)%3]*v[(i+2)%3]-u[(i+2)%3]*v[(i+1)%3] for i in range(3))
        assert sum(x*x for x in n) > .01, (k, a,b,c)
        scale=math.sqrt(sum(x*x for x in n))
        assert all(-sum(t*u for t,u in zip(n,normals[i]))/scale > .995 for i in face)
        for i,j in ((0,1),(1,2),(2,0)):
            edges[tuple(sorted((positions[face[i]],positions[face[j]])))]+=1
    assert set(edges.values())=={2}, "The wall must close around the arch, top, ends and underside"
    return positions, normals, indices


def set_params(wall, **kwargs):
    current = {str(k):v for k,v in wall.get_editor_property("parameters").items()}
    wall.set_editor_property("parameters", {**current, **kwargs}, notify_mode=ue.PropertyAccessChangeNotifyMode.NEVER)
    assert wall.update_inputs(False), wall.get_editor_property("last_error")


def depth_at(pixels,x,z,back=False):
    col = int(SIZE*(.5+(x if back else -x)/1280))
    row = int(SIZE*(.5-(z-220)/1280))
    return pixels[row*SIZE+col]


def survey(wall, expected_volume):
    previous=wall.get_editor_property("received_packets")
    assert wall.request_next_events("SurveyResult") and wall.run_custom_event("measure")
    deadline=time.monotonic()+10
    while wall.get_editor_property("received_packets")==previous and time.monotonic()<deadline:
        yield
    packet=wall.get_editor_property("last_packet")
    assert str(packet.channel)=="SurveyResult" and packet.count==1 and packet.stride==16 and not packet.error
    area,volume,faces,_=struct.unpack("<4f",bytes(packet.bytes))
    assert abs(volume-expected_volume)<.02,(volume,expected_volume)
    assert area>0 and faces==wall.inspect_integers("IndexCount")[0]//3
    return round(volume,4)


def verify(wall, world, rig, rt):
    set_params(wall, Opening=1, Radius=130, ArchCenter=0, Segments=24, Bow=0)
    pos, normal, opened = geometry(wall)
    mesh = wall.get_components_by_class(ue.DreamTriangleMeshComponent)[0]
    args = list(mesh.inspect_draw_args())
    assert args == [len(opened),1,0,0,0], args
    solid_volume=11.2*4.65*1.15
    opening_area=2*1.3*1.55+.5*24*1.3**2*math.sin(math.pi/24)
    open_volume=yield from survey(wall,solid_volume-1.15*opening_area)
    for back in (False,True):
        frame = yield from capture_depth(rig,rt,world,wall,back)
        for x,z in [(0,100),(80,130),(0,254)]:
            assert not is_wall_depth(depth_at(frame,x,z,back)), ("hole",back,x,z)
        for x,z in [(-300,100),(300,130),(0,338),(121,255)]:
            assert is_wall_depth(depth_at(frame,x,z,back)), ("stone",back,x,z)
    set_params(wall, Opening=0)
    _,_,closed = geometry(wall)
    assert len(closed)==36 and len(opened)>3*len(closed), (len(closed),len(opened))
    closed_volume=yield from survey(wall,solid_volume)
    sealed=yield from capture_depth(rig,rt,world,wall)
    assert is_wall_depth(depth_at(sealed,0,100))
    set_params(wall, Opening=1, ArchCenter=210, Radius=85)
    shifted=yield from capture_depth(rig,rt,world,wall)
    assert is_wall_depth(depth_at(shifted,0,100)) and not is_wall_depth(depth_at(shifted,210,100)), "moved aperture"
    set_params(wall, ArchCenter=0, Radius=130, Segments=48, Bow=0)
    plain, n0, tessellated=geometry(wall)
    raster0=yield from capture_depth(rig,rt,world,wall)
    assert len(tessellated)>len(opened)
    set_params(wall, Bow=32)
    passes=wall.get_editor_property("last_work")
    assert "BendStone" in passes and "RebuildNormals" in passes and "CutAperture" not in passes, passes
    bent, n1, bent_indices=geometry(wall)
    raster1=yield from capture_depth(rig,rt,world,wall)
    assert bent_indices==tessellated and plain!=bent and n0!=n1
    shifts=[abs(b-a) for a,b in zip(raster0,raster1) if is_wall_depth(a) and is_wall_depth(b)]
    assert shifts and max(shifts)>12, "follow-up GPU deformation did not reach the rendered surface"
    set_params(wall, Opening=1, Radius=130, ArchCenter=0, Segments=24, Bow=0)
    rebuilt=geometry(wall)
    assert rebuilt[2]==opened and len(rebuilt[0])==len(pos)
    position_error=max(math.dist(a,b) for a,b in zip(pos,rebuilt[0]))
    normal_error=max(math.dist(a,b) for a,b in zip(normal,rebuilt[1]))
    assert position_error<.001 and normal_error<.0001,(position_error,normal_error)
    return dict(open_triangles=len(opened)//3, closed_triangles=len(closed)//3, fine_triangles=len(tessellated)//3,
                actual_draw_args=args, front_back_through_hole=True, arch_relocated=True,
                sealed_and_open_volume_m3=[closed_volume,open_volume],
                max_raster_depth_shift_cm=max(shifts), chained_normals_changed=True, repeat_indices_exact=True,
                max_repeat_position_error_cm=position_error,max_repeat_normal_error=normal_error)


def run():
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    ed=ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
    assert levels.load_level(MAP)
    # Add a test camera to the disposable editor scene before PIE duplicates the level.
    source=actors.spawn_actor_from_class(ue.SceneCapture2D,V(0,-1000,220))
    source.set_actor_label("Arch depth oracle")
    levels.editor_request_begin_play()
    try:
        deadline=time.monotonic()+50
        while time.monotonic()<deadline:
            world=ed.get_game_world()
            if world and levels.is_in_play_in_editor():
                walls=ue.GameplayStatics.get_all_actors_of_class(world,ue.DreamPipelineActor)
                wall=next((a for a in walls if a.get_editor_property("pipeline_file")=="plugin:ArchWorkshop.dcomp"),None)
                if wall and wall.get_components_by_class(ue.DreamTriangleMeshComponent): break
            yield
        else: raise AssertionError("No live arch pipeline in PIE")
        assert isinstance(ue.GameplayStatics.get_player_controller(world,0),ue.DreamArchController)
        rig=next(c for c in ue.GameplayStatics.get_all_actors_of_class(world,ue.SceneCapture2D)
                 if c.get_actor_label()=="Arch depth oracle")
        rt=ue.RenderingLibrary.create_render_target2d(world,SIZE,SIZE,ue.TextureRenderTargetFormat.RTF_RGBA32F)
        result=yield from verify(wall,world,rig,rt)
        result["world"]=world.get_path_name()
    finally:
        levels.editor_request_end_play()
    for _ in range(8): yield
    actors.destroy_actor(source)
    return result


run_steps("arch-workshop",run(),timeout=180)
