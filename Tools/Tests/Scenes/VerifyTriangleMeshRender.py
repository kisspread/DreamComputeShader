"""Render a two-triangle indexed square and change only its GPU counts and indices."""
import sys
import tempfile
from pathlib import Path
import unreal as ue

scripts=Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader"))) / "Scripts"
sys.path.insert(0,str(scripts))
from DreamEditorRun import run_steps
from VerifyArchCapture import capture_depth, is_wall_depth

PROGRAM = '''pipeline Square {
    state P:buffer<float4>(capacity=4);
    state N:buffer<float4>(capacity=4);
    state I:buffer<uint>(capacity=7);
    state Used:counter(of=I);
    param Count:uint=6; param Invalid:uint=0; param Slope:float=0;
    hlslfun Shape { threads=(4,1,1); write V:buffer<float4>;
        hlsl="""float2 uv=float2(Index==1 || Index==2,Index>=2);
            V[Index]=float4(320*(uv.x-.5),0,60+320*uv.y,uv.x);"""; }
    hlslfun Shade {threads=(4,1,1); write Norm:buffer<float4>; param X:float;
        hlsl="""Norm[Index]=float4(X,-sqrt(1-X*X),0,Index>=2);"""; }
    hlslfun Order {threads=(1,1,1); write Ind:buffer<uint>; param Bad:uint;
        hlsl="""Ind[0]=0; Ind[1]=2; Ind[2]=1; Ind[3]=0; Ind[4]=(Bad!=0?1000000u:3u); Ind[5]=2; Ind[6]=3;"""; }
    hlslfun Limit {threads=(1,1,1); write C:counter; param Want:uint; hlsl="""C[0]=Want;"""; }
    on init { pass Init {run=Shape; over=elements(P); V=P;} }
    on changed(Slope) { pass Reorient {run=Shade;over=elements(N);Norm=N;X=Slope;} }
    on changed(Invalid) { pass Indices {run=Order;over=one;Ind=I;Bad=Invalid;} }
    on changed(Count) { pass Size {run=Limit;over=one;C=Used;Want=Count;} }
    output SquareMesh=triangle_mesh(Stone,P,N,I,Used);
}'''


def run():
    world=ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    with tempfile.TemporaryDirectory(dir=ue.Paths.project_saved_dir()) as scratch:
        path=Path(scratch).resolve() / "Square.dcomp"
        path.write_text(PROGRAM,encoding="utf8")
        wall=actors.spawn_actor_from_class(ue.DreamPipelineActor,ue.Vector(),transient=True)
        rig=actors.spawn_actor_from_class(ue.SceneCapture2D,ue.Vector(0,-1000,220),transient=True)
        try:
            wall.set_editor_property("pipeline_file",str(path))
            wall.set_editor_property("run_simulation",False)
            assert wall.reset_pipeline(),wall.get_editor_property("last_error")
            mesh=wall.get_components_by_class(ue.DreamTriangleMeshComponent)[0]
            rt=ue.RenderingLibrary.create_render_target2d(world,160,160,ue.TextureRenderTargetFormat.RTF_RGBA32F)
            areas={}
            for label,count,bad,expected in [("full",6,0,6),("partial",5,0,3),("zero",0,0,0),
                                              ("past_end",100,0,6),("bad_triangle",6,1,6),("restored",6,0,6)]:
                wall.set_editor_property("parameters",{"Count":float(count),"Invalid":float(bad)},
                                         notify_mode=ue.PropertyAccessChangeNotifyMode.NEVER)
                assert wall.update_inputs(),wall.get_editor_property("last_error")
                frame=yield from capture_depth(rig,rt,world,wall)
                areas[label]=sum(is_wall_depth(v) for v in frame)
                args=list(mesh.inspect_draw_args())
                assert args[0]==expected and args[2:]==[0,0,0],(label,args)
            assert areas["full"]>800,areas
            assert areas["zero"]==0 and areas["restored"]==areas["past_end"]==areas["full"],areas
            for name in ["partial","bad_triangle"]:
                assert .44 < areas[name]/areas["full"] < .56,areas
            def normal_pixel():
                comp=rig.capture_component2d
                comp.set_editor_property("capture_source",ue.SceneCaptureSource.SCS_NORMAL)
                for _ in range(3): yield
                comp.capture_scene()
                for _ in range(2): yield
                pixel=ue.RenderingLibrary.read_render_target_raw_pixel(world,rt,82,80,False)
                return (pixel.r,pixel.g,pixel.b)

            before=yield from normal_pixel()
            wall.set_editor_property("parameters",{"Slope":.6},notify_mode=ue.PropertyAccessChangeNotifyMode.NEVER)
            assert wall.update_inputs()
            after=yield from normal_pixel()
            assert max(abs(a-b) for a,b in zip(before,after))>.18,(before,after)
            wall.set_actor_location(ue.Vector(160,0,0),False,False)
            moved=yield from capture_depth(rig,rt,world,wall)
            xs=[i%160 for i,z in enumerate(moved) if is_wall_depth(z)]
            assert xs and abs(abs(sum(xs)/len(xs)-79.5)-20)<1.25,(min(xs),max(xs))
            return {"actual_visible_pixels":areas, "rendered_normals":[before,after], "local_to_world_shift_px":20}
        finally:
            actors.destroy_actor(wall)
            actors.destroy_actor(rig)


run_steps("triangle-mesh-render",run(),timeout=120)
