"""Run in UE Editor. Rebuild the lab's own materials, then create the showcase level."""
from pathlib import Path
import unreal as u

BASE = "/DreamComputeShader/Examples/PipelineLab"
ROOT = BASE + "/Cistern"
MAP = BASE + "/L_Cistern"
SHADERS = Path(__file__).resolve().parent.parent / "DreamSource/Compute" / "Cistern"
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
    u.log("CISTERN_SAVED " + m.get_name())


def mask(m, src, alpha, y):
    select = node(m, u.MaterialExpressionComponentMask, -215, y,
                  r=not alpha, g=not alpha, b=not alpha, a=alpha)
    if not G.connect_material_expressions(src, "", select, ""):
        raise RuntimeError("Cannot split RGBA")
    return select


def target():
    path = ROOT + "/RT_Shallow"
    if A.does_asset_exist(path):
        return A.load_asset(path)
    rt = TOOLS.create_asset("RT_Shallow", ROOT, u.TextureRenderTarget2D, u.TextureRenderTargetFactoryNew())
    props(rt, size_x=8, size_y=8, render_target_format=u.TextureRenderTargetFormat.RTF_RGBA16F,
          clear_color=u.LinearColor(0, 0, 0, 0))
    A.save_loaded_asset(rt, False)
    return rt


def scalar(m, name, y):
    return node(m,u.MaterialExpressionScalarParameter,-920,y,parameter_name=name,default_value=0.0)


def tinted(m):
    return node(m,u.MaterialExpressionVertexColor,-1000,-130)


def translucent(name):
    return material(name,blend_mode=u.BlendMode.BLEND_ALPHA_COMPOSITE,
                    shading_model=u.MaterialShadingModel.MSM_UNLIT)


def finish(m, out):
    connect(mask(m,out,False,-110),P.MP_EMISSIVE_COLOR)
    connect(mask(m,out,True,125),P.MP_OPACITY)
    save(m)


def plant():
    m=material("M_Plant")
    vc=tinted(m)
    n=node(m,u.MaterialExpressionVertexNormalWS,-960,80)
    e=node(m,u.MaterialExpressionCameraVectorWS,-960,190)
    connect(vc,P.MP_BASE_COLOR)
    connect(vc,P.MP_METALLIC,"A")
    connect(node(m,u.MaterialExpressionConstant,-320,-320,r=.38),P.MP_ROUGHNESS)
    # Analytic shop lights supply a soft reflection on the deliberately lightweight stage.
    glossy=custom(m,"Warehouse light strips","""
float3 N=normalize(Norm),V=normalize(Eye);
float3 R=reflect(-V,N);
float zenith=saturate(.52+.48*R.z);
float band=pow(1.-abs(sin(R.x*3.6-.5)),5)*smoothstep(-.5,.45,R.z);
float rim=pow(1.-saturate(abs(dot(N,V))),4);
float3 light=lerp(float3(.08,.09,.095),float3(.43,.54,.68),zenith);
return Base*(.25+.18*N.z)+lerp(.035.xxx,Base,Metal)*((.34+.8*Metal)*light+.85*band+.4*rim);""",
                  dict(Norm=n,Eye=e,Base=vc,Metal=(vc,"A")))
    connect(glossy,P.MP_EMISSIVE_COLOR)
    save(m)


def glass():
    m=translucent("M_Glass")
    n=node(m,u.MaterialExpressionVertexNormalWS,-960,80)
    e=node(m,u.MaterialExpressionCameraVectorWS,-960,190)
    p=node(m,u.MaterialExpressionWorldPosition,-980,-180)
    uv=node(m,u.MaterialExpressionTextureCoordinate,-920,325)
    out=custom(m,"Laminated glass","""
float3 N=normalize(Norm),V=normalize(Eye),R=reflect(-V,N);
float fres=pow(1.-saturate(abs(dot(N,V))),4);
float stripe=abs(frac(dot(Pos,float3(.007,.012,.005))+R.x*.7)-.5);
float light=.08*(1-smoothstep(.05,.14,stripe))+.28*(1-smoothstep(.003,.008,stripe));
float2 margins=min(UV,1.-UV);
float seam=1.-smoothstep(.002,.009,min(margins.x,margins.y));
float a=saturate(.036+.42*fres+.08*seam);
return float4(float3(.24,.61,.68)*a+float3(.77,.88,1.)*(.47*light+.085*seam+.08*fres),a);""",
               dict(Norm=n,Eye=e,Pos=p,UV=uv),4)
    finish(m,out)


def liquid():
    m=translucent("M_Liquid")
    n=node(m,u.MaterialExpressionVertexNormalWS,-960,80)
    e=node(m,u.MaterialExpressionCameraVectorWS,-960,190)
    p=node(m,u.MaterialExpressionWorldPosition,-980,-180)
    uv=node(m,u.MaterialExpressionTextureCoordinate,-920,325)
    hit=node(m,u.MaterialExpressionVectorParameter,-1100,685,parameter_name="Hit",default_value=u.LinearColor(.5,.5,0,0))
    out=custom(m,"Water and spray",(SHADERS/"LiquidLook.hlsl").read_text(),
        dict(Pos=p,Eye=e,Norm=n,UV=uv,Clock=scalar(m,"Clock",425),Kind=scalar(m,"Kind",565),Hit=hit),4)
    finish(m,out)


def flood():
    m=translucent("M_Flood")
    rt=target()
    def texture(name,y):
        return node(m,u.MaterialExpressionTextureObjectParameter,-1150,y,parameter_name=name,
            texture=rt,sampler_type=u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    h=texture("HeightMap",-570)
    n=texture("NormalMap",-350)
    uv=node(m,u.MaterialExpressionTextureCoordinate,-1150,-80)
    e=node(m,u.MaterialExpressionCameraVectorWS,-960,190)
    p=node(m,u.MaterialExpressionWorldPosition,-980,280)
    displace=custom(m,"Free surface","return float3(0,0,Texture2DSampleLevel(H,HSampler,UV,0).r);",
                    dict(H=h,UV=uv))
    connect(displace,P.MP_WORLD_POSITION_OFFSET)
    out=custom(m,"Foam, wetting and refraction tint",(SHADERS/"FloodLook.hlsl").read_text(),
        dict(HeightMap=h,NormalMap=n,UV=uv,Pos=p,Eye=e,Clock=scalar(m,"Clock",490)),4)
    finish(m,out)


def concrete():
    m=material("M_ShopFloor")
    pos=node(m,u.MaterialExpressionWorldPosition,-980,-50)
    albedo=custom(m,"Cast panels",(SHADERS/"Concrete.hlsl").read_text(),dict(Pos=pos))
    connect(albedo,P.MP_BASE_COLOR)
    ambient=custom(m,"Sky fill","return Tint * float3(.23,.26,.32);",dict(Tint=albedo))
    connect(ambient,P.MP_EMISSIVE_COLOR)
    connect(node(m,u.MaterialExpressionConstant,-220,240,r=.72),P.MP_ROUGHNESS)
    save(m)
    return m


def level(mat):
    if A.does_asset_exist(MAP):
        if not L.load_level(MAP):
            raise RuntimeError("Cannot load the Cistern level")
        for actor in E.get_all_level_actors():
            if "CisternGenerated" in actor.tags:
                E.destroy_actor(actor)
    elif not L.new_level(MAP):
        raise RuntimeError("Cannot create the Cistern level")

    def place(cls,name,loc=u.Vector(),rot=u.Rotator()):
        actor=E.spawn_actor_from_class(cls,loc,rot)
        actor.set_actor_label(name)
        return props(actor,tags=[u.Name("CisternGenerated")])

    floor=place(u.StaticMeshActor,"Concrete service deck")
    mesh=floor.get_component_by_class(u.StaticMeshComponent)
    mesh.set_static_mesh(u.load_asset("/Engine/BasicShapes/Plane"))
    mesh.set_material(0,mat)
    mesh.set_collision_enabled(u.CollisionEnabled.NO_COLLISION)
    floor.set_actor_scale3d(u.Vector(640,640,1))
    key=place(u.DirectionalLight,"Late morning",rot=u.Rotator(pitch=-53,yaw=-141))
    light=key.get_component_by_class(u.DirectionalLightComponent)
    props(light,mobility=u.ComponentMobility.MOVABLE,intensity=3.5,cast_shadows=True,
          light_source_angle=3.4)
    light.set_light_color(u.LinearColor(1.0,.91,.78))
    fill=place(u.DirectionalLight,"Roof bounce",rot=u.Rotator(pitch=-28,yaw=43))
    rim=fill.get_component_by_class(u.DirectionalLightComponent)
    props(rim,mobility=u.ComponentMobility.MOVABLE,intensity=.68,cast_shadows=False)
    rim.set_light_color(u.LinearColor(.6,.8,1.))
    volume=place(u.PostProcessVolume,"Fixed exposure")
    props(volume,unbound=True)
    grade=volume.get_editor_property("settings")
    props(grade,override_auto_exposure_method=True,auto_exposure_method=u.AutoExposureMethod.AEM_MANUAL,
          override_auto_exposure_apply_physical_camera_exposure=True,auto_exposure_apply_physical_camera_exposure=False,
          override_auto_exposure_bias=True,auto_exposure_bias=0.,
          override_bloom_intensity=True,bloom_intensity=.15,
          override_vignette_intensity=True,vignette_intensity=.28)
    props(volume,settings=grade)
    world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    props(world.get_world_settings(),default_game_mode=u.DreamCisternGameMode.static_class())
    place(u.DreamCisternLab,"Cistern | Hydraulic test deck")
    rot=u.Rotator(pitch=-26,yaw=-116)
    place(u.PlayerStart,"Inspection camera",u.Vector(301,685,448),rot)
    u.get_editor_subsystem(u.UnrealEditorSubsystem).set_level_viewport_camera_info(u.Vector(160,416,284),rot)
    if not L.save_current_level():
        raise RuntimeError("Cistern map save failed")


liquid()
flood()
if "-CisternMaterialsOnly" not in u.SystemLibrary.get_command_line():
    plant()
    glass()
    level(concrete())
u.log("CISTERN_MAP_READY")
