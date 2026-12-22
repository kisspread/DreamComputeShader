"""Run in UE Editor. Rebuild the lab's own materials, then create the showcase level."""
from pathlib import Path
import unreal as u

BASE = "/DreamComputeShader/Examples/PipelineLab"
ROOT = BASE + "/FireRing"
MAP = BASE + "/L_FireRing"
SHADERS = Path(__file__).resolve().parent.parent / "DreamSource/Compute" / "FireRing"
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
    u.log("FIRE_RING_SAVED " + m.get_name())


def mask(m, src, alpha, y):
    select = node(m, u.MaterialExpressionComponentMask, -215, y,
                  r=not alpha, g=not alpha, b=not alpha, a=alpha)
    if not G.connect_material_expressions(src, "", select, ""):
        raise RuntimeError("Cannot split RGBA")
    return select


def target():
    path = ROOT + "/RT_Gas"
    if A.does_asset_exist(path):
        return A.load_asset(path)
    rt = TOOLS.create_asset("RT_Gas", ROOT, u.TextureRenderTarget2D, u.TextureRenderTargetFactoryNew())
    props(rt, size_x=8, size_y=8, render_target_format=u.TextureRenderTargetFormat.RTF_RGBA16F,
          clear_color=u.LinearColor(0, 0, 0, 0))
    A.save_loaded_asset(rt, False)
    return rt


def sheet(name, diagnostic):
    m = material(name, blend_mode=u.BlendMode.BLEND_ALPHA_COMPOSITE,
                 shading_model=u.MaterialShadingModel.MSM_UNLIT, disable_depth_test=diagnostic)
    tex_name = "Cut" if diagnostic else "Flow"
    tex = node(m, u.MaterialExpressionTextureObjectParameter, -950, -300, parameter_name=tex_name,
               texture=target(), sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    uv = node(m, u.MaterialExpressionTextureCoordinate, -950, -80)
    if diagnostic:
        code = """float d=Texture2DSampleLevel(Cut, CutSampler, UV, 0).x;
float lineWidth=max(fwidth(d),.35);
float rim=1.-smoothstep(.48,.48+lineWidth,abs(d));
float inner=1.-smoothstep(-lineWidth,lineWidth,d);
return float4(rim*2.0+inner*float3(.047,.038,.032),max(rim,inner*.81));"""
        out = custom(m, "Actual torus cross-section", code, dict(Cut=tex, UV=uv), 4)
    else:
        fade = node(m, u.MaterialExpressionDepthFade, -950, 70, fade_distance_default=4.0)
        inspect = node(m, u.MaterialExpressionScalarParameter, -950, 260, parameter_name="Inspect", default_value=0.0)
        out = custom(m, "Embers and soot", (SHADERS / "Flame.hlsl").read_text(),
                     dict(Flow=tex, UV=uv, SoftContact=fade, Inspect=inspect), 4)
    connect(mask(m, out, False, -95), P.MP_EMISSIVE_COLOR)
    connect(mask(m, out, True, 95), P.MP_OPACITY)
    save(m)


def metal(name, ring):
    m = material(name)
    vc = node(m, u.MaterialExpressionVertexColor, -820, -210)
    tint = custom(m, "Patina", "return C*0.045;" if ring else "return C*0.78;", dict(C=vc))
    connect(tint, P.MP_BASE_COLOR)
    connect(node(m,u.MaterialExpressionConstant,-400,-510,r=.08 if ring else .28), P.MP_SPECULAR)
    connect(node(m, u.MaterialExpressionConstant, -225, -245, r=0.42 if ring else 0.57), P.MP_ROUGHNESS)
    connect(node(m, u.MaterialExpressionConstant, -225, -360, r=0.11 if ring else 0.29), P.MP_METALLIC)
    n = node(m, u.MaterialExpressionVertexNormalWS, -820, 85)
    if ring:
        code = """float3 N = normalize(Norm);
float sky = pow(saturate(dot(N,normalize(float3(-.27,.36,.91)))),2.5);
float bounce = pow(saturate(-N.z),3.);
return Tint*(float3(.057,.048,.046)+float3(.15,.18,.24)*sky + float3(.26,.12,.033)*bounce);"""
    else:
        code = """return Tint*float3(.19,.15,.13)*(1.+.25*Norm.z) + Coal*float3(6.,1.5,.14);"""
    glow = custom(m, "Metal reflections", code, dict(Coal=(vc,"A"), Tint=vc, Norm=n))
    connect(glow, P.MP_EMISSIVE_COLOR)
    save(m)


def floor_material():
    m = material("M_Cobble", tangent_space_normal=False)
    pos = node(m, u.MaterialExpressionWorldPosition, -950, 60)
    rock = custom(m,"Fractured cobbles",(SHADERS/"Cobble.hlsl").read_text(),dict(Pos=pos),4)
    connect(mask(m,rock,False,-160), P.MP_BASE_COLOR)
    code = """float2 dx=ddx(P.xy), dy=ddy(P.xy);
float3 axis=cross(float3(dx,ddx(S.w)),float3(dy,ddy(S.w)));
axis*=axis.z<0?-1:1;
return normalize(axis+float3(0,0,.001));"""
    normal = custom(m,"Height gradient",code,dict(S=rock, P=pos))
    connect(normal, P.MP_NORMAL)
    connect(node(m,u.MaterialExpressionConstant,-200,-300,r=0.76),P.MP_ROUGHNESS)
    connect(node(m,u.MaterialExpressionConstant,-210,-430,r=0.055),P.MP_SPECULAR)
    connect(node(m,u.MaterialExpressionConstant3Vector,-205,240,
                 constant=u.LinearColor(.019,.015,.017,1)),P.MP_EMISSIVE_COLOR)
    save(m)
    return m


def level(stone):
    if A.does_asset_exist(MAP):
        if not L.load_level(MAP):
            raise RuntimeError("Cannot load map")
        for actor in E.get_all_level_actors():
            if "FireRingGenerated" in actor.tags:
                E.destroy_actor(actor)
    elif not L.new_level(MAP):
        raise RuntimeError("Cannot create map")

    def place(cls, name, loc=u.Vector(), rot=u.Rotator()):
        actor = E.spawn_actor_from_class(cls, loc, rot)
        actor.set_actor_label(name)
        return props(actor, tags=[u.Name("FireRingGenerated")])

    floor = place(u.StaticMeshActor, "Courtyard", u.Vector(0, 0, -86))
    mesh = floor.get_component_by_class(u.StaticMeshComponent)
    mesh.set_static_mesh(u.load_asset("/Engine/BasicShapes/Plane"))
    mesh.set_material(0, stone)
    mesh.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    floor.set_actor_scale3d(u.Vector(900, 900, 1))
    sky = material("M_Night", shading_model=u.MaterialShadingModel.MSM_UNLIT)
    connect(node(sky, u.MaterialExpressionConstant3Vector, -340, 50,
                 constant=u.LinearColor(.019,.015,.017,1)), P.MP_EMISSIVE_COLOR)
    save(sky)
    dome = place(u.StaticMeshActor, "Dusk")
    sphere = dome.get_component_by_class(u.StaticMeshComponent)
    sphere.set_static_mesh(u.load_asset("/Engine/BasicShapes/Sphere"))
    sphere.set_material(0, sky)
    sphere.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    props(sphere, cast_shadow=False)
    dome.set_actor_scale3d(u.Vector(240,240,240))
    rim = place(u.DirectionalLight, "Cool edge", rot=u.Rotator(pitch=-23, yaw=155))
    light = rim.get_component_by_class(u.DirectionalLightComponent)
    props(light, mobility=u.ComponentMobility.MOVABLE, intensity=0.21, cast_shadows=False)
    light.set_light_color(u.LinearColor(0.47, 0.62, 1.0))
    volume = place(u.PostProcessVolume, "Exposure and halation")
    props(volume, unbound=True)
    grade = volume.get_editor_property("settings")
    props(grade, override_auto_exposure_method=True, auto_exposure_method=u.AutoExposureMethod.AEM_MANUAL,
          override_auto_exposure_apply_physical_camera_exposure=True,
          auto_exposure_apply_physical_camera_exposure=False,
          override_auto_exposure_bias=True, auto_exposure_bias=0.0,
          override_bloom_intensity=True, bloom_intensity=1.50,
          override_bloom_threshold=True, bloom_threshold=0.9,
          override_vignette_intensity=True, vignette_intensity=0.40)
    props(volume, settings=grade)
    world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    props(world.get_world_settings(), default_game_mode=u.DreamFireRingGameMode.static_class())
    place(u.DreamFireRing, "DCS | Fire Ring")
    pos = u.Vector(-458, 0, 130)
    rot = u.Rotator(pitch=-13, yaw=0)
    place(u.PlayerStart, "Viewer", pos, rot)
    u.get_editor_subsystem(u.UnrealEditorSubsystem).set_level_viewport_camera_info(u.Vector(-310, 0, 96), rot)
    if not L.save_current_level():
        raise RuntimeError("Cannot save map")


sheet("M_RingFlame",False)
sheet("M_Cut",True)
metal("M_Drum",False)
metal("M_Ring",True)
floor = floor_material()
if "-RingMaterialsOnly" not in u.SystemLibrary.get_command_line():
    level(floor)
u.log("FIRE_RING_ASSETS_READY")
