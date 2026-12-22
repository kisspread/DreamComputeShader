"""Run in UE Editor. Rebuild the lab's own materials, then create the showcase level."""
from pathlib import Path
import unreal as u

BASE = "/DreamComputeShader/Examples/PipelineLab"
ROOT = BASE + "/Tide"
MAP = BASE + "/L_Tide"
SHADERS = Path(__file__).resolve().parent.parent / "DreamSource/Compute" / "Tide"
G = u.MaterialEditingLibrary
A = u.EditorAssetLibrary
P = u.MaterialProperty
L = u.get_editor_subsystem(u.LevelEditorSubsystem)
E = u.get_editor_subsystem(u.EditorActorSubsystem)
TOOLS = u.AssetToolsHelpers.get_asset_tools()
A.make_directory(ROOT)


def props(obj, **kwargs):
    for key, val in kwargs.items():
        obj.set_editor_property(key, val)
    return obj


def material(name, **args):
    path = ROOT + "/" + name
    m = A.load_asset(path) if A.does_asset_exist(path) else TOOLS.create_asset(
        name, ROOT, u.Material, u.MaterialFactoryNew())
    G.delete_all_material_expressions(m)
    return props(m, two_sided=True, **args)


def node(m, cls, x, y, **args):
    return props(G.create_material_expression(m, cls, x, y), **args)


def custom(m, title, source, inputs, size=3):
    names = [props(u.CustomInput(), input_name=k) for k in inputs]
    out = node(m, u.MaterialExpressionCustom, -495, -55, description=title, inputs=names,
               code=source, output_type=getattr(u.CustomMaterialOutputType, "CMOT_FLOAT" + str(size)))
    for name, item in inputs.items():
        src, pin = item if isinstance(item, tuple) else (item, "")
        if not G.connect_material_expressions(src, pin, out, name):
            raise RuntimeError("Missing input " + name)
    return out


def connect(src, prop, pin=""):
    if not G.connect_material_property(src, pin, prop):
        raise RuntimeError("Could not wire " + str(prop))


def save(m):
    G.layout_material_expressions(m)
    errors = G.recompile_material(m)
    if errors or not A.save_loaded_asset(m, False):
        raise RuntimeError(f"Cannot compile or save {m.get_name()} {errors}")
    u.log("TIDE_SAVED " + m.get_name())


def mask(m, src, alpha, y):
    select = node(m, u.MaterialExpressionComponentMask, -215, y,
                  r=not alpha, g=not alpha, b=not alpha, a=alpha)
    if not G.connect_material_expressions(src, "", select, ""):
        raise RuntimeError("Cannot split RGBA")
    return select


def target():
    path = ROOT + "/RT_Tide"
    if A.does_asset_exist(path):
        return A.load_asset(path)
    rt = TOOLS.create_asset("RT_Tide", ROOT, u.TextureRenderTarget2D, u.TextureRenderTargetFactoryNew())
    props(rt, size_x=8, size_y=8, render_target_format=u.TextureRenderTargetFormat.RTF_RGBA16F,
          clear_color=u.LinearColor(0, 0, 0, 0))
    A.save_loaded_asset(rt, False)
    return rt


def optics():
    m=material("M_Tide",blend_mode=u.BlendMode.BLEND_OPAQUE,shading_model=u.MaterialShadingModel.MSM_UNLIT)
    args={}
    rt=target()
    for k in ("Liquid","Flux"):
        args[k]=node(m,u.MaterialExpressionTextureObjectParameter,-1024,len(args)*128,
                     parameter_name=k,texture=rt,sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    args["Eye"]=node(m,u.MaterialExpressionCameraVectorWS,-1024,300)
    args["Cam"]=node(m,u.MaterialExpressionCameraPositionWS,-1024,450)
    for k in ("Clock","Tilt","White","Caustic","Boat"):
        args[k]=node(m,u.MaterialExpressionScalarParameter,-1024,len(args)*128,parameter_name=k,
                     default_value=float(k in ("White","Caustic")))
    source=(SHADERS/"Lens.hlsl").read_text(encoding="utf-8")
    connect(custom(m,"Tide | FLIP volume",source,args),P.MP_EMISSIVE_COLOR)
    save(m)


def level():
    if A.does_asset_exist(MAP):
        if not L.load_level(MAP):
            raise RuntimeError("Cannot load Tide")
        for actor in E.get_all_level_actors():
            if "TideGenerated" in actor.tags:
                E.destroy_actor(actor)
    elif not L.new_level(MAP):
        raise RuntimeError("Cannot create Tide")
    def place(cls,name,loc=u.Vector(),rot=u.Rotator()):
        actor=E.spawn_actor_from_class(cls,loc,rot)
        actor.set_actor_label(name)
        return props(actor,tags=[u.Name("TideGenerated")])
    volume=place(u.PostProcessVolume,"Exposure")
    props(volume,unbound=True)
    grade=volume.get_editor_property("settings")
    props(grade,override_auto_exposure_method=True,auto_exposure_method=u.AutoExposureMethod.AEM_MANUAL,
          override_auto_exposure_apply_physical_camera_exposure=True,auto_exposure_apply_physical_camera_exposure=False,
          override_auto_exposure_bias=True,auto_exposure_bias=0.,override_bloom_intensity=True,bloom_intensity=.18)
    props(volume,settings=grade)
    editor=u.get_editor_subsystem(u.UnrealEditorSubsystem)
    props(editor.get_editor_world().get_world_settings(),default_game_mode=u.DreamTideMode.static_class())
    place(u.DreamTide,"Tide | FLIP water tank")
    rot=u.Rotator(pitch=-23,yaw=0)
    place(u.PlayerStart,"Lens",u.Vector(-1288,0,547),rot)
    editor.set_level_viewport_camera_info(u.Vector(-840,0,357),rot)
    if not L.save_current_level():
        raise RuntimeError("Cannot save Tide")

optics()
if "-TideMaterialsOnly" not in u.SystemLibrary.get_command_line():
    level()
u.log("TIDE_MAP_READY")
