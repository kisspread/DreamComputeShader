"""Exercise editable water meshes with real editor geometry and real GPU state in a disposable UE instance."""
import math
from pathlib import Path
import sys
import uuid

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

W, H, DX = 192, 128, 20
MAP = "/DreamComputeShader/Examples/PipelineLab/L_StonewaterReach"


def state(sim):
    return list(sim.inspect_floats("Water")), list(sim.inspect_floats("Memory"))


def source(actors, sim, mesh, translation=(0.,0.,0.), yaw=0.):
    actor=actors.spawn_actor_from_class(ue.StaticMeshActor,sim.get_actor_location(),ue.Rotator(),True)
    comp=actor.static_mesh_component
    comp.set_mobility(ue.ComponentMobility.MOVABLE)
    assert comp.set_static_mesh(mesh)
    local=ue.Transform(location=ue.Vector(*translation),rotation=ue.Rotator(yaw=yaw))
    actor.set_actor_transform(ue.MathLibrary.compose_transforms(local,sim.get_actor_transform()),False,False)
    return actor


def main():
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    assert levels.load_level(MAP)
    yield
    sim=next(a for a in actors.get_all_level_actors() if isinstance(a,ue.DreamWatershed))
    sim.set_editor_property("run_simulation",False)
    assert sim.restart_reach(False)
    assert sim.capture_checkpoint()
    original,original_memory=state(sim)
    bed=list(sim.inspect_floats("Bed"))
    wet=[i for i in range(W*H) if original[4*i]>1.]
    assert len(wet)>30
    path="/Game/__DreamValidation/SM_WaterRoundtrip_"+uuid.uuid4().hex
    spawned=[]
    try:
        mesh=ue.ReachWaterMeshLibrary.bake_water_mesh(sim,path)
        assert mesh and ue.EditorAssetLibrary.does_asset_exist(path),sim.get_editor_property("river_message")
        triangles=mesh.get_num_triangles(0)
        assert 0<triangles<2*(W-1)*(H-1)
        yield
        low=source(actors,sim,mesh)
        spawned.append(low)
        def apply(*sources):
            assert ue.ReachWaterMeshLibrary.apply_water_meshes(sim,[a.static_mesh_component for a in sources]),sim.get_editor_property("river_message")
            return state(sim)
        restored,memory=apply(low)
        max_h=max(abs(restored[4*i]-original[4*i]) for i in wet)
        max_v=max(abs(restored[4*i+k]/restored[4*i]-original[4*i+k]/original[4*i]) for i in wet for k in (1,2))
        max_f=max(abs(restored[4*i+3]-original[4*i+3]) for i in wet)
        max_w=max(abs(memory[4*i]-original_memory[4*i]) for i in wet)
        assert max_h<.02 and max_v<1.62 and max_f<.0021 and max_w<.0035,(max_h,max_v,max_f,max_w)
        assert max(original[4*i+3] for i in wet)>.07 and max(abs(original[4*i+1]/original[4*i]) for i in wet)>10
        assert max(abs(value) for lane in [1,2,3] for value in memory[lane::4])==0

        high=source(actors,sim,mesh,(0,0,35))
        spawned.append(high)
        overlay,_=apply(high,low)
        reverse,_=apply(low,high)
        assert overlay==reverse
        assert max(abs(overlay[4*i]-original[4*i]-35) for i in wet)<.025

        # Rotate each wet position 180 degrees about the river origin and lift the whole edited mesh.
        turned=source(actors,sim,mesh,(0,0,1250),180)
        spawned.append(turned)
        rotated,_=apply(turned)
        for i in wet:
            j=W*H-1-i
            expected=bed[i]+original[4*i]+1250-bed[j]
            if expected<1.:continue
            assert abs(rotated[4*j]-expected)<.04,(i,j,expected,rotated[4*j])
            for lane in (1,2):
                assert abs(rotated[4*j+lane]/rotated[4*j]+original[4*i+lane]/original[4*i])<1.63

        # A plain mesh provides geometry only. A small raised plane must replace all the old water outside it.
        i=min(range(W*H),key=lambda k:bed[k])
        x,y=((i%W)-(W-1)*.5)*DX,((i//W)-(H-1)*.5)*DX
        plane=source(actors,sim,ue.load_asset("/Engine/BasicShapes/Plane"),(x,y,bed[i]+60.))
        spawned.append(plane)
        fresh,bank=apply(plane)
        n=sum(depth>0 for depth in fresh[::4])
        assert 0<n<=36,(i,n)
        assert abs(fresh[4*i]-60)<.01
        assert all(fresh[4*k+1]==fresh[4*k+2]==fresh[4*k+3]==0. for k in range(W*H))
        assert all(bank[4*k]==0 for k in range(W*H) if not fresh[4*k])

        # Importing edited geometry must leave the user's precise checkpoint available.
        assert sim.restore_checkpoint() and state(sim)==(original,original_memory)
        return dict(baked_triangles=triangles,original_interior_samples=len(wet),max_roundtrip_height_cm=max_h,
                    max_flow_error_cm_s=max_v,max_foam_error=max_f,max_wetness_error=max_w,
                    overlap_uses_highest=True,rotated_flow_verified=True,ordinary_mesh_wet_cells=n,
                    mesh_import_preserved_exact_checkpoint=True)
    finally:
        for a in spawned:actors.destroy_actor(a)
        levels.load_level("/Engine/Maps/Entry")
        if ue.EditorAssetLibrary.does_asset_exist(path):
            assert ue.EditorAssetLibrary.delete_asset(path)


run_steps("reach-water-mesh",main(),timeout=180)
