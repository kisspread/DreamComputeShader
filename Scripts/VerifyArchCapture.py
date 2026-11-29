"""Raster oracle shared by the indexed mesh fixture and the playable arch."""
import unreal as ue

def is_wall_depth(depth):
    return 1 < depth < 1800


def capture_depth(rig,rt,world,wall,back=False):
    eye=ue.Vector(0,1000 if back else -1000,220)
    rig.set_actor_location(eye,False,False)
    rig.set_actor_rotation(ue.MathLibrary.find_look_at_rotation(eye,ue.Vector(0,0,220)),False)
    comp=rig.capture_component2d
    comp.set_editor_property("capture_every_frame",False)
    comp.set_editor_property("capture_on_movement",False)
    comp.set_editor_property("texture_target",rt)
    comp.set_editor_property("capture_source",ue.SceneCaptureSource.SCS_SCENE_DEPTH)
    comp.set_editor_property("projection_type",ue.CameraProjectionMode.ORTHOGRAPHIC)
    comp.set_editor_property("ortho_width",1280.)
    comp.set_editor_property("primitive_render_mode",ue.SceneCapturePrimitiveRenderMode.PRM_USE_SHOW_ONLY_LIST)
    comp.clear_show_only_components()
    comp.show_only_actor_components(wall)
    for _ in range(3):
        yield
    comp.capture_scene()
    for _ in range(2):
        yield
    n=rt.size_x
    pixels=ue.RenderingLibrary.read_render_target_raw_pixel_area(world,rt,0,0,n,n,False)
    assert len(pixels)==n*n
    return [p.r for p in pixels]
