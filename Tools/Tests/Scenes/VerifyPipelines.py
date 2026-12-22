"""Integration verification on a disposable D3D12 editor. Run with Unreal Bridge exec-file."""
import hashlib
import math
import os
import struct
import sys
import uuid
from pathlib import Path
import unreal as ue

ROOT = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
checks = {}
OUTPUTS = ["Slabs", "Steps", "RailL", "RailR", "RailPostL", "RailPostR", "Lamps", "OppositeLamps"]
LINE = ue.SplineCoordinateSpace.LOCAL


def require(condition, key, value=True):
    if not condition:
        raise AssertionError(key + ": " + str(value))
    checks[key] = value


def world():
    return ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()


def new_actor(file, label):
    actor = actors.spawn_actor_from_class(ue.DreamPipelineActor, ue.Vector())
    actor.set_actor_label(label)
    actor.set_editor_property("run_simulation", False)
    actor.set_editor_property("pipeline_file", file)
    return actor


def set_path(actor, points):
    spline = actor.get_editor_property("path")
    spline.set_spline_points([ue.Vector(*p) for p in points], LINE, False)
    for i in range(len(points)):
        spline.set_spline_point_type(i, ue.SplinePointType.LINEAR, False)
    spline.update_spline()


def run(actor, reset=False, full=False):
    ok = actor.reset_pipeline() if reset else actor.update_inputs(full)
    if not ok:
        raise RuntimeError(actor.get_editor_property("last_error"))


def read(actor):
    data = {name: list(actor.inspect_floats(name)) for name in OUTPUTS}
    for name in ("Kinds", "Ranks"):
        data[name] = list(actor.inspect_integers(name))
    return data


def compare_full(actor, points, label):
    reference = new_actor("plugin:SplineStairs.dcomp", "Reference")
    try:
        set_path(reference, points)
        reference.set_editor_property("parameters", dict(actor.get_editor_property("parameters")))
        run(reference, reset=True)
        actual, expected = read(actor), read(reference)
        for key, values in actual.items():
            if values != expected[key]:
                mismatch = next((i for i,(a,b) in enumerate(zip(values,expected[key])) if a != b), None)
                raise AssertionError(f"{label}/{key}: first mismatch {mismatch}")
        checks[label] = True
        return actual
    finally:
        actors.destroy_actor(reference)


def active(data, field):
    return [i for i,w in enumerate(data[field][3::12]) if w > 0]


def dll_hash():
    dll = _plugin_dir / "Binaries" / "Win64" / "UnrealEditor-DreamComputeShader.dll"
    return hashlib.sha256(dll.read_bytes()).hexdigest()


def main():
    before_dll = dll_hash()
    token = uuid.uuid4().hex[:10]
    qa_map = "/Game/Dream/PipelineCheck_" + token
    map_file = ROOT / "Content" / (qa_map.removeprefix("/Game/") + ".umap")
    if map_file.exists() or ue.EditorAssetLibrary.does_asset_exist(qa_map):
        raise FileExistsError(f"Pipeline test map already exists: {qa_map}")
    source = ROOT / "Saved" / "Validation" / ("CustomPipeline_" + token + ".dcomp")
    raw = source.with_suffix(".hlsl")
    crowd_edit = source.with_name("ExtraOutput_" + token + ".dcomp")
    try:
        ue.EditorLoadingAndSavingUtils.new_blank_map(False)
        points = [(0,0,0),(410,0,0),(825,0,225),(1250,0,455),(1650,0,455),(2060,0,680),(2490,0,910),(2910,0,910)]
        stair = new_actor("plugin:SplineStairs.dcomp", "Spline Test")
        set_path(stair, points)
        run(stair, reset=True)
        initial = read(stair)
        require(len(initial["Slabs"]) == 2048*12 and len(active(initial,"Slabs"))>0 and len(active(initial,"Steps"))>0, "stone_and_stairs", [len(active(initial,"Slabs")),len(active(initial,"Steps"))])
        require(active(initial,"RailL")==active(initial,"Steps") and active(initial,"RailR")==active(initial,"Steps"),"two_rails_per_step")
        require(bool(active(initial,"RailPostL")) and active(initial,"RailPostL")==active(initial,"RailPostR"),"handrail_supports")
        require(active(initial,"Lamps")==active(initial,"Steps")[4::5],"every_fifth_step",len(active(initial,"Lamps")))
        lamps = active(initial, "Lamps")
        require(active(initial, "OppositeLamps") == lamps, "paired_lamp_slots")
        centers = stair.inspect_floats("Samples")
        for slot in lamps:
            a = initial["Lamps"][12*slot:12*slot+3]
            b = initial["OppositeLamps"][12*slot:12*slot+3]
            point = centers[4*slot:4*slot+3]
            assert math.dist([(a[0]+b[0])/2, (a[1]+b[1])/2, (a[2]+b[2])/2-68], point) < 0.002
            assert abs(math.dist(a,b) - (140+2*13)) < 0.002 and abs(a[2]-b[2]) < 0.002
        checks["symmetric_lamp_pairs"] = len(lamps)
        rail=initial["RailL"]
        first, second=active(initial,"RailL")[:2]
        def end(slot, sign):
            v=rail[slot*12:slot*12+12]
            x,y,z,w=v[4:8]
            axis=(1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w))
            return tuple(v[k]+axis[k]*v[8]*50*sign for k in range(3))
        gap=math.dist(end(first,1),end(second,-1))
        require(gap<0.1,"rail_joint_cm",gap)

        spline=stair.get_editor_property("path")
        points[2]=(825,8,225)
        spline.set_location_at_spline_point(2,ue.Vector(*points[2]),LINE,True)
        run(stair)
        work=stair.get_editor_property("last_work")
        changed=compare_full(stair,points,"small_move_vs_clean_rebuild")
        first=stair.inspect_integers("WorkStart")[0]; size=stair.inspect_integers("LampJobs")[0]
        require(0 < size < len(changed["Kinds"]),"lamp_gpu_local_range",[first,first+size])
        require("Paving: [" in work and "Paving: [0,2048)" not in work,"local_dispatch",work)
        require(changed["Steps"][12*300:]==initial["Steps"][12*300:],"far_instances_stable")
        require(active(changed,"Lamps")==active(initial,"Lamps"),"phase_stable_small_edit")
        # The same spline segment IDs remain in place. Lengthening only one steep segment
        # crosses a spacing boundary and adds exactly one stair ahead of unchanged geometry.
        points[1]=(340,0,0)
        spline.set_location_at_spline_point(1,ue.Vector(*points[1]),LINE,True)
        run(stair)
        rephased=compare_full(stair,points,"one_more_step_vs_clean_rebuild")
        require(len(active(rephased,"Steps"))==len(active(changed,"Steps"))+1,"exactly_one_additional_step")
        require(rephased["Steps"][12*256:]==changed["Steps"][12*256:] and rephased["Lamps"][12*256:]!=changed["Lamps"][12*256:],"same_far_geometry_new_lamp_phase")
        first=stair.inspect_integers("WorkStart")[0]; size=stair.inspect_integers("LampJobs")[0]
        require(first+size>256,"lamp_gpu_suffix_range",[first, first+size])
        # Insert a short steep piece at the start and verify stale rows are cleared.
        points.insert(1,(10,0,10))
        set_path(stair,points)
        run(stair)
        inserted=compare_full(stair,points,"insertion_vs_clean_rebuild")
        require(active(inserted,"Lamps")==active(inserted,"Steps")[4::5],"downstream_lamp_phase")
        require(inserted["Kinds"][0]==2 and initial["Kinds"][0]==1,"slope_threshold_crossing")

        old_stairs=inserted["Steps"]
        stair.set_editor_property("parameters",{"LampEvery":3.0})
        run(stair)
        work=stair.get_editor_property("last_work")
        lit=compare_full(stair,points,"lamp_interval_vs_clean_rebuild")
        require("LightPlacement" in work and "Paving" not in work and "Handrails" not in work and old_stairs==lit["Steps"],"lamp_branch_only",work)
        require(active(lit,"Lamps")==active(lit,"Steps")[2::3],"every_third_step")
        require(active(lit,"OppositeLamps")==active(lit,"Lamps"),"both_sides_change_interval")
        stair.set_editor_property("parameters", {"LampEvery": 0.0})
        run(stair)
        unlit = read(stair)
        require(not active(unlit, "Lamps") and not active(unlit, "OppositeLamps"), "disable_both_lamp_sides")
        stair.set_editor_property("parameters", {"LampEvery": 3.0})
        run(stair)
        prior=list(points)
        with ue.ScopedEditorTransaction("DCS spline verification"):
            spline.modify()
            points[2]=(420,90,40)
            spline.set_location_at_spline_point(2,ue.Vector(*points[2]),LINE,True)
        run(stair)
        ue.SystemLibrary.execute_console_command(world(),"TRANSACTION UNDO")
        yield
        run(stair)
        compare_full(stair,prior,"undo_spline_vs_clean_rebuild")
        if not ue.EditorLoadingAndSavingUtils.save_map(world(),qa_map):
            raise RuntimeError("Fixture map save failed")
        levels.load_level("/Engine/Maps/Entry")
        levels.load_level(qa_map)
        stair=next(a for a in actors.get_all_level_actors() if isinstance(a,ue.DreamPipelineActor) and a.get_actor_label()=="Spline Test")
        run(stair,reset=True)
        compare_full(stair,prior,"reopened_spline_vs_clean_rebuild")
        # Submit multiple revisions in one game-thread turn. No readback fences between them.
        points=list(prior)
        spline=stair.get_editor_property("path")
        for y in (28,58,92):
            points[3]=(825,y,225)
            spline.set_location_at_spline_point(3,ue.Vector(*points[3]),LINE,True)
            run(stair)
        compare_full(stair,points,"consecutive_edits_latest_revision")
        short=points[:4]
        set_path(stair,short)
        stair.set_editor_property("parameters",{"LampEvery":2.0})
        run(stair)
        reduced=compare_full(stair,short,"truncate_and_change_lamp_interval")
        require(all(i<192 for name in OUTPUTS for i in active(reduced,name)),"retired_rows_cleared")
        crowd=new_actor("plugin:Crowd.dcomp","Crowd Test")
        run(crowd,reset=True)
        crowd.step_simulation(0.125)
        x0=crowd.inspect_floats("Agents")[0]
        crowd.step_simulation(0.125)
        x1=crowd.inspect_floats("Agents")[0]
        require(abs(x1-x0-0.075)<0.0001,"persistent_simulation",x1)
        require(crowd.inspect_integers("Live")[0]==256,"crowd_gpu_count")
        library = _plugin_dir / "DreamSource/Compute"
        text = (library / "Crowd.dcomp").read_text(encoding="utf-8").replace('file("SeedCrowd.hlsl")','file("' + os.path.relpath(library / "SeedCrowd.hlsl", crowd_edit.parent).replace(os.sep, "/") + '")')
        crowd_edit.write_text(text[:text.rfind("}")] + "output PreviewCopy=instances(PreviewMesh,Instances,Live);\n}",encoding="utf-8")
        crowd.set_editor_property("pipeline_file",str(crowd_edit))
        require(crowd.reload_pipeline(),"new_scene_output_without_cpp")
        require(len(crowd.get_components_by_class(ue.DreamInstanceComponent))==2 and crowd.inspect_floats("Agents")[0]==x1,"reroute_preserves_live_state")
        crowd.set_editor_property("parameters",{"Count":10000.0})
        run(crowd)
        require(crowd.step_simulation(0.125) and crowd.inspect_integers("Live")[0]==10000 and crowd.inspect_floats("Instances")[9999*12+3]==1,"ten_thousand_gpu_entities")
        require(crowd.get_editor_property("received_packets")==0,"no_implicit_cpu_event_delivery")
        require(crowd.request_next_events("Laps") and crowd.step_simulation(12.0),"request_lap_events")
        import time
        deadline=time.monotonic()+12
        while crowd.get_editor_property("received_packets")==0:
            if time.monotonic()>deadline: raise TimeoutError("No asynchronous Lap event packet")
            yield
        packet=crowd.get_editor_property("last_packet")
        payload=bytes(packet.get_editor_property("bytes"))
        count=packet.get_editor_property("count")
        ids=[agent for agent,angle in struct.iter_unpack("<If",payload) if math.isfinite(angle)]
        require(not packet.get_editor_property("error") and count==16 and len(ids)==16 and len(set(ids))==16 and max(ids)<10000 and packet.get_editor_property("available_count")==128,"bounded_async_gameplay_event",{"delivered":count,"stride":packet.get_editor_property("stride"),"available":128})
        # New pipeline and external raw HLSL after freeze; same host and renderer.
        raw.write_text("RWStructuredBuffer<uint> Out;\n[numthreads(1,1,1)] void Start(uint3 id:SV_DispatchThreadID){Out[0]=13;}\n",encoding="utf-8")
        def program(threads, extra=""):
            return """pipeline Experiment {
                state Values:buffer<uint>(capacity=65); state N:counter(of=Values);
                hlslfun FromFile { source=file("%s"); entry=Start; threads=(1,1,1); write Out:counter; }
                hlslfun Add {threads=(%d,1,1);readwrite V:buffer<uint>; hlsl=%sV[Index]+=2;%s;}
                on init {pass Set {run=FromFile;over=one;Out=N;}}
                on tick {pass Apply {run=Add;over=elements(N);V=Values;}}
                %s
            }"""%(raw.name,threads,'"""','"""',extra)
        source.write_text(program(64),encoding="utf-8")
        exp=new_actor(str(source),"Hot Pipeline")
        run(exp,reset=True); exp.step_simulation(0.1)
        require(list(exp.inspect_integers("Values"))==[2]*13+[0]*52,"raw_file_reflection")
        extra='temp Scratch:buffer<uint>(capacity=65); hlslfun Copy {threads=(32,1,1);read Src:buffer<uint>;write Dst:buffer<uint>;hlsl="""Dst[Index]=Src[Index];""";} on tick { pass A {run=Copy;over=elements(N);Src=Values;Dst=Scratch;} pass B {run=Copy;over=elements(N);Src=Scratch;Dst=Values;} }'
        source.write_text(program(32,extra),encoding="utf-8")
        require(exp.reload_pipeline(),"add_transient_and_passes_frozen_dll")
        exp.step_simulation(0.1)
        require(list(exp.inspect_integers("Values"))==[4]*13+[0]*52,"preserve_state_on_recompile")
        source.write_text(program(32,extra).replace("V[Index]+=2;", "V[Index]+=broken_symbol;"),encoding="utf-8")
        require(not exp.reload_pipeline() and "broken_symbol" in exp.get_editor_property("last_error"),"source_diagnostic")
        exp.step_simulation(0.1)
        require(exp.inspect_integers("Values")[0]==6,"last_good_after_error")
        source.write_text(program(32).replace("capacity=65","capacity=66"),encoding="utf-8")
        require(not exp.reload_pipeline(),"incompatible_state_explicit_reset")
        require(exp.reset_pipeline() and len(exp.inspect_integers("Values"))==66,"explicit_reset")
        # File edits alone must change the executing program. Keep the size and timestamp
        # unchanged to exercise the content hash and the actor's ordinary editor tick.
        stamp=source.stat()
        source.write_text(source.read_text(encoding="utf-8").replace("V[Index]+=2;", "V[Index]+=9;"),encoding="utf-8")
        os.utime(source,ns=(stamp.st_atime_ns,stamp.st_mtime_ns))
        prev=0
        # A background editor suppresses realtime viewport ticks while this setting is enabled.
        # Temporarily give the offscreen test the same actor ticks as a foreground realtime viewport.
        perf = ue.get_default_object(ue.load_class(None, "/Script/UnrealEd.EditorPerformanceSettings"))
        throttle = "bThrottleCPUWhenNotForeground"
        saved_throttle = perf.get_editor_property(throttle)
        silent = ue.PropertyAccessChangeNotifyMode.NEVER
        perf.set_editor_property(throttle, False, notify_mode=silent)
        try:
            deadline=time.monotonic()+8
            while time.monotonic()<deadline:
                yield
                exp.step_simulation(0.01)
                current=exp.inspect_integers("Values")[0]
                if current-prev==9: break
                prev=current
            else: raise AssertionError("Source watcher did not adopt same-size same-stamp DSL edit")
        finally:
            perf.set_editor_property(throttle, saved_throttle, notify_mode=silent)
        checks["automatic_dcs_reload_without_apply"]=True
        require(dll_hash()==before_dll,"frozen_plugin_sha256",before_dll)
        return checks
    finally:
        if not levels.load_level("/Engine/Maps/Entry"):
            raise RuntimeError("Could not unload the temporary pipeline map")
        if ue.EditorAssetLibrary.does_asset_exist(qa_map):
            ue.EditorAssetLibrary.delete_asset(qa_map)
        map_file.unlink(missing_ok=True)
        source.unlink(missing_ok=True)
        raw.unlink(missing_ok=True)
        crowd_edit.unlink(missing_ok=True)


run_steps("pipelines",main(),timeout=360)
