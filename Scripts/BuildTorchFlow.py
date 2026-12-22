"""Run in UE Editor. Rebuild the lab's own materials, then create the showcase level."""
from pathlib import Path
import unreal as u

BASE = "/DreamComputeShader/Examples/PipelineLab"
ROOT = BASE + "/TorchFlow"
MAP = BASE + "/L_TorchFlow"
SHADERS = Path(__file__).resolve().parent.parent / "DreamSource/Compute" / "TorchFlow"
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
    errors = G.recompile_material(m)
    if errors or not A.save_loaded_asset(m, False):
        raise RuntimeError(f"Cannot compile or save {m.get_name()} {errors}")
    u.log("TORCH_SAVED " + m.get_name())


def mask(m, src, alpha, y):
    select = node(m, u.MaterialExpressionComponentMask, -215, y,
                  r=not alpha, g=not alpha, b=not alpha, a=alpha)
    if not G.connect_material_expressions(src, "", select, ""):
        raise RuntimeError("Cannot split RGBA")
    return select


def card():
    path = ROOT + "/RT_EmptyArray"
    placeholder = A.load_asset(path) if A.does_asset_exist(path) else TOOLS.create_asset(
        "RT_EmptyArray", ROOT, u.TextureRenderTarget2DArray, u.TextureRenderTarget2DArrayFactoryNew())
    props(placeholder, size_x=8, size_y=8, slices=1)
    A.save_loaded_asset(placeholder, False)
    m = material("M_Fluid", blend_mode=u.BlendMode.BLEND_ALPHA_COMPOSITE,
                 shading_model=u.MaterialShadingModel.MSM_UNLIT)
    flow = node(m, u.MaterialExpressionTextureObjectParameter, -930, -310,
                parameter_name="Flow", texture=placeholder, sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    uv = node(m, u.MaterialExpressionTextureCoordinate, -930, -85)
    fade = node(m, u.MaterialExpressionDepthFade, -930, 70, fade_distance_default=3.0)
    inspect = node(m, u.MaterialExpressionScalarParameter, -930, 265,
                   parameter_name="Inspect", default_value=0.0)
    layer = node(m, u.MaterialExpressionScalarParameter, -930, 440, parameter_name="SliceIndex", default_value=0.0)
    out = custom(m, "Incandescence and soot", (SHADERS / "Incandescence.hlsl").read_text(),
                 dict(Flow=flow, UV=uv, SoftContact=fade, Inspect=inspect, SliceIndex=layer), 4)
    connect(mask(m, out, False, -95), P.MP_EMISSIVE_COLOR)
    connect(mask(m, out, True, 95), P.MP_OPACITY)
    save(m)


def prop():
    m = material("M_Forge")
    vc = node(m, u.MaterialExpressionVertexColor, -820, -210)
    connect(vc, P.MP_BASE_COLOR)
    connect(node(m, u.MaterialExpressionConstant, -225, -245, r=0.47), P.MP_ROUGHNESS)
    connect(node(m, u.MaterialExpressionConstant, -225, -360, r=0.35), P.MP_METALLIC)
    glow = custom(m, "Banked embers", "return Coal*float3(7.5,2.5,0.36)+Tint*float3(.21,.16,.132);",
                  dict(Coal=(vc, "A"), Tint=vc))
    connect(glow, P.MP_EMISSIVE_COLOR)
    save(m)


def sparks():
    m = material("M_Sparks", blend_mode=u.BlendMode.BLEND_ADDITIVE,
                 shading_model=u.MaterialShadingModel.MSM_UNLIT)
    vc = node(m, u.MaterialExpressionVertexColor, -830, -230)
    uv = node(m, u.MaterialExpressionTextureCoordinate, -830, 25)
    glint = custom(m, "Pinpoint", """float2 p=UV*2.-1.;
    return float3(24., 6.9, 1.15) * Gain * exp(-5.3*dot(p,p));""", dict(UV=uv, Gain=(vc, "A")))
    connect(glint, P.MP_EMISSIVE_COLOR)
    save(m)


def slate():
    m = material("M_Slate")
    position = node(m, u.MaterialExpressionWorldPosition, -880, 0)
    color = custom(m, "Slate and mortar", (SHADERS / "Slate.hlsl").read_text(), dict(Pos=position))
    connect(color, P.MP_BASE_COLOR)
    connect(node(m, u.MaterialExpressionConstant, -225, -245, r=0.79), P.MP_ROUGHNESS)
    ambient = node(m, u.MaterialExpressionConstant3Vector, -310, 190,
                   constant=u.LinearColor(0.024, 0.019, 0.022, 1.0))
    connect(ambient, P.MP_EMISSIVE_COLOR)
    save(m)
    return m


def level(stone):
    if A.does_asset_exist(MAP):
        if not L.load_level(MAP):
            raise RuntimeError("Cannot load map")
        for actor in E.get_all_level_actors():
            if "TorchFlowLabGenerated" in actor.tags:
                E.destroy_actor(actor)
    elif not L.new_level(MAP):
        raise RuntimeError("Cannot create map")

    def place(cls, name, loc=u.Vector(), rot=u.Rotator()):
        actor = E.spawn_actor_from_class(cls, loc, rot)
        actor.set_actor_label(name)
        return props(actor, tags=[u.Name("TorchFlowLabGenerated")])

    floor = place(u.StaticMeshActor, "Slate floor", u.Vector(0, 0, -76))
    mesh = floor.get_component_by_class(u.StaticMeshComponent)
    mesh.set_static_mesh(u.load_asset("/Engine/BasicShapes/Plane"))
    mesh.set_material(0, stone)
    mesh.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    floor.set_actor_scale3d(u.Vector(900, 900, 1))
    rim = place(u.DirectionalLight, "Cool edge", rot=u.Rotator(pitch=-23, yaw=155))
    light = rim.get_component_by_class(u.DirectionalLightComponent)
    props(light, mobility=u.ComponentMobility.MOVABLE, intensity=0.16, cast_shadows=False)
    light.set_light_color(u.LinearColor(0.47, 0.62, 1.0))
    volume = place(u.PostProcessVolume, "Exposure and halation")
    props(volume, unbound=True)
    grade = volume.get_editor_property("settings")
    props(grade, override_auto_exposure_method=True, auto_exposure_method=u.AutoExposureMethod.AEM_MANUAL,
          override_auto_exposure_apply_physical_camera_exposure=True,
          auto_exposure_apply_physical_camera_exposure=False,
          override_auto_exposure_bias=True, auto_exposure_bias=0.0,
          override_bloom_intensity=True, bloom_intensity=1.58,
          override_bloom_threshold=True, bloom_threshold=0.9,
          override_vignette_intensity=True, vignette_intensity=0.40)
    props(volume, settings=grade)
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    props(world.get_world_settings(), default_game_mode=u.DreamTorchGameMode.static_class())
    place(u.DreamFluidTorch, "DCS | Torch Flow")
    pos = u.Vector(-218, 0, 76)
    rot = u.Rotator(pitch=-19, yaw=0)
    place(u.PlayerStart, "Viewer", pos, rot)
    u.get_editor_subsystem(u.UnrealEditorSubsystem).set_level_viewport_camera_info(u.Vector(-129, 0, 44), rot)
    if not L.save_current_level():
        raise RuntimeError("Cannot save map")


card()
if "-TorchMaterialOnly" not in u.SystemLibrary.get_command_line():
    prop()
    sparks()
    level(slate())
u.log("TORCH_FLOW_ASSETS_READY")
