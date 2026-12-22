"""Build the stonemason courtyard around the GPU-generated arch. Run build() in Unreal Editor."""
import math
import random
import sys
from pathlib import Path

import unreal as ue

PLUGIN = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(PLUGIN / "Scripts" / "Build"))
from BuildMedievalTown import ACTORS, ASSETS, BASE, Mesh, V, camera, cornered_rect, tint

MAP = BASE + "/L_ArchWorkshop"
FOLDER = BASE + "/ArchWorkshop"
CHALK = (.66,.55,.36)
TERRA = (.51,.235,.119)
PALE = (.75,.64,.43)
GREEN = (.12,.22,.132)
SLATE = (.128,.203,.205)
SEA = (.049,.22,.236)
BRONZE = (.49,.30,.105)
DARK = (.082,.108,.092)
WOOD = (.265,.172,.088)

# An entirely opaque projection onto real triangles. UVs come from the generated positions/normals.
STONE_CODE = """
float3 pos = P.xyz;
float2 p = float2(pos.x+.68*pos.y,pos.z+.11*pos.y);
float row=floor(p.y/30.0);
float x=p.x+42.*fmod(abs(row),2.);
float2 block=floor(float2(x/87.,p.y/30.));
float jitter=frac(sin(dot(block,float2(127.1,311.7)))*4173.5);
float2 tile=frac(float2(x/87.,p.y/30.));
float2 dist=min(tile,1.-tile)*float2(87.,30.);
float edge=min(dist.x,dist.y);
float mortar=smoothstep(.55,2.0,edge);
float grain=sin(pos.x*.19+pos.y*.24)*sin(pos.z*.31+pos.y*.12)+.35*sin(dot(pos,float3(.87,.75,.91)));
float3 base=lerp(float3(.465,.331,.192),float3(.688,.536,.335),jitter)*(.976+.025*grain);
float3 col=lerp(float3(.202,.157,.094),base,mortar);
float dressed=smoothstep(1.9,3.4,edge)*(1.-smoothstep(3.4,5.5,edge));
col+=float3(.045,.037,.024)*dressed;
float arc=length(float2(UV.x,max(UV.y,0.)));
float trim=(UV.y<6.0 ? 1. : 0.)*(1.-smoothstep(1.23,1.25,arc));
float joint=UV.y>=0.?abs(frac(atan2(UV.y,UV.x)*15./3.14159265+.5)-.5)*22.:min(tile.y,1.-tile.y)*30.;
float key=(UV.y>.98 && abs(UV.x)<.115) ? 1.:0.;
float3 cut=lerp(float3(.707,.589,.378),float3(.85,.729,.491),key)*(.969+.031*grain);
return lerp(col,lerp(float3(.226,.177,.114),cut,smoothstep(.2,1.35,joint)),trim);
"""


def arch_stone():
    name="M_CourtyardSandstone"
    path=FOLDER+"/"+name
    if ASSETS.does_asset_exist(path):
        return ue.load_asset(path)
    ASSETS.make_directory(FOLDER)
    mat=ue.AssetToolsHelpers.get_asset_tools().create_asset(name,FOLDER,ue.Material,ue.MaterialFactoryNew())
    graph=ue.MaterialEditingLibrary
    p=graph.create_material_expression(mat,ue.MaterialExpressionWorldPosition,-650,-80)
    uv=graph.create_material_expression(mat,ue.MaterialExpressionTextureCoordinate,-650,130)
    col=graph.create_material_expression(mat,ue.MaterialExpressionCustom,-310,0)
    pins=[]
    for label in ("P","UV"):
        pin=ue.CustomInput()
        pin.set_editor_property("input_name",label)
        pins.append(pin)
    col.set_editor_property("inputs",pins)
    col.set_editor_property("output_type",ue.CustomMaterialOutputType.CMOT_FLOAT3)
    col.set_editor_property("description","Coursed sandstone and radial voussoirs")
    col.set_editor_property("code",STONE_CODE)
    assert graph.connect_material_expressions(p,"",col,"P")
    assert graph.connect_material_expressions(uv,"",col,"UV")
    assert graph.connect_material_property(col,"",ue.MaterialProperty.MP_BASE_COLOR)
    rough=graph.create_material_expression(mat,ue.MaterialExpressionConstant,-270,170)
    rough.set_editor_property("r",.82)
    assert graph.connect_material_property(rough,"",ue.MaterialProperty.MP_ROUGHNESS)
    graph.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat,False)
    return mat


def foliage(mesh,center,axes,color,seed):
    rng=random.Random(seed)
    x,y,z=center
    rings=[]
    for k,(h,r) in enumerate([(-.96,.18),(-.70,.74),(-.20,1.),(.36,.92),(.78,.63),(.99,.12)]):
        ring=[]
        for i in range(9):
            a=(i+.28*(k%2))*math.tau/9
            d=r*rng.uniform(.91,1.06)
            ring.append((x+axes[0]*d*math.cos(a),y+axes[1]*d*math.sin(a),z+axes[2]*(h+rng.uniform(-.035,.035))))
        rings.append(ring)
    for k in range(5):
        for i in range(9):
            a,b=rings[k][i],rings[k][(i+1)%9]
            c,d=rings[k+1][(i+1)%9],rings[k+1][i]
            n=(a[0]-x,a[1]-y,a[2]-z)
            mesh.face((a,b,c),tint(color,rng.uniform(.88,1.06)),n)
            mesh.face((a,c,d),tint(color,rng.uniform(.94,1.13)),n)
    mesh.face(rings[-1],tint(color,1.05),(0,0,1))


def cypress(mesh,x,y,h,seed):
    mesh.beam((x,y,0),(x,y,h*.44),6.4,4.5,WOOD,8)
    foliage(mesh,(x,y,h*.60),(h*.108,h*.094,h*.43),GREEN,seed)
    foliage(mesh,(x+7,y-5,h*.75),(h*.068,h*.073,h*.25),(.145,.257,.145),seed+13)


def paving(mesh):
    rng=random.Random(149)
    mesh.box((0,0,-16),(3320,3140,30),(.30,.280,.216))
    for j in range(-8,9):
        for i in range(-9,9):
            x=(i+.5*(j%2))*162
            y=j*138
            # A light band marks the route through the arch on both sides.
            color=PALE if abs(x)<180 else (.509,.472,.358)
            mesh.box((x,y,-3.6),(160,136,7.2),tint(color,rng.uniform(.93,1.04)))
    for x in (-213,213):
        mesh.box((x,0,.5),(5.2,2000,1.2),(.377,.317,.208))


def marker(mesh):
    # The brass survey ring in the garden is visible only through the opening from the front.
    x,y=0,465
    mesh.rings(cornered_rect(x,y,94,71,10),[(1,.92),(8,1),(16,.82)],PALE)
    mesh.box((x,y,48),(26,24,68),SLATE)
    mesh.box((x,y,81),(44,40,6),BRONZE)
    mesh.beam((x,y,80),(x,y,100),3.3,3.3,BRONZE)
    for k in range(28):
        a,b=k*math.tau/28,(k+1)*math.tau/28
        mesh.beam((x+38*math.cos(a),y,136+38*math.sin(a)),(x+38*math.cos(b),y,136+38*math.sin(b)),2.6,2.6,BRONZE,6)
    mesh.beam((x-30,y-1,110),(x+30,y-1,161),1.75,1.75,PALE)
    mesh.beam((x-4,y-7,135),(x+5,y+8,137),4,3.4,BRONZE)


def courtyard():
    m=Mesh()
    paving(m)
    # End piers and the copper caps frame the independently generated wall.
    for side in (-1,1):
        x=side*586
        m.rings(cornered_rect(x,0,68,152,7),[(0,.99),(18,1.08),(28,1),(440,.94),(452,1.10),(467,1.08)],SLATE)
        m.rings(cornered_rect(x,0,76,158,7),[(467,1),(475,.97),(479,.88)],BRONZE)
        for z in (37,53,226,429): m.box((x,-73,z),(55,3.8,3.2),tint(BRONZE,.84))
    # Terracotta garden parapet and trellis create a depth reference behind the arch.
    for x,y,w,d in ((0,865,1850,52),(-908,406,48,870),(908,406,48,870)):
        m.box((x,y,60),(w,d,120),TERRA)
        m.box((x,y,122),(w+6,d+6,9),CHALK)
    for x in (-753,-448,430,737):
        m.rings(cornered_rect(x,684,118,118,15),[(0,.86),(14,1),(62,.89),(70,1)],SLATE)
        cypress(m,x,684,312+(x%71),x+846)
    for x,y,h in ((-825,-54,314),(823,140,335),(-718,380,302),(722,437,314)):
        cypress(m,x,y,h,x+921)
    # Painted screen: the clean blue patch makes open/closed center-pixel tests unambiguous.
    for x in (-252,252):
        m.box((x,759,148),(17,20,290),WOOD)
        m.box((x,754,290),(25,31,10),BRONZE)
    m.box((0,757,218),(505,7,123),SEA)
    m.box((0,751,277),(506,4,4),BRONZE)
    m.box((0,751,162),(506,4,4),(.24,.43,.41))
    for x in (-178,-94,94,178): m.box((x,751,218),(2.8,3,105),(.082,.27,.27))
    marker(m)
    # Distant silhouettes give the open sky a horizon when looking through either side.
    for orientation in (-1,1):
        for band in range(2):
            y=orientation*(1660+370*band)
            top=[]
            for i in range(19):
                x=-3400+i*380
                z=239+130*band+98*math.sin(.0018*x+orientation)+45*math.sin(.0037*x+band)
                top.append((x,y,z))
            for a,b in zip(top,top[1:]):
                m.face(((a[0],y,-35),(b[0],y,-35),b,a),
                       (.254,.40,.37) if band==0 else (.388,.515,.523),(0,-orientation,0))
    for x,y,h in ((-404,-931,268),(369,-881,213),(-653,-794,319)):
        cypress(m,x,y,h,x+748)
    # A mason's low work bench, two offcuts, mallet and square.
    x,y=-512,-214
    for dx in (-63,63):
        for dy in (-22,22): m.box((x+dx,y+dy,31),(9,10,62),WOOD)
    m.box((x,y,65),(150,63,8),tint(WOOD,1.30))
    for dx,dy,size in ((-29,7,(40,23,15)),(31,3,(29,28,18))):
        m.box((x+dx,y+dy,69+size[2]*.5),size,CHALK)
    m.beam((x-59,y-20,73),(x-23,y-16,73),2.0,2.4,WOOD)
    m.box((x-58,y-20,75),(8,12,8),BRONZE)
    return m


def daylight():
    # A single inward-facing sky enclosure avoids a black void around the outdoor courtyard.
    sky_mesh=Mesh()
    for y in (-3200,3200):
        sky_mesh.face(((-4600,y,-280),(4600,y,-280),(4600,y,4200),(-4600,y,4200)),
                      (.54,.72,.84),(0,-y,0))
    for x in (-4600,4600):
        sky_mesh.face(((x,-3300,-280),(x,3300,-280),(x,3300,4200),(x,-3300,4200)),
                      (.53,.70,.84),(-x,0,0))
    sky_mesh.place("Arch | Painted cyclorama").get_dynamic_mesh_component().set_cast_shadow(False)
    for name,rot,col,power,shadow in [
        ("Arch | afternoon sunlight",ue.Rotator(pitch=-38,yaw=88),(255,234,206),4.8,True),
        ("Arch | north light",ue.Rotator(pitch=-32,yaw=-103),(247,230,205),3.4,False),
    ]:
        actor=ACTORS.spawn_actor_from_class(ue.DirectionalLight,V(0,0,1130))
        actor.set_actor_label(name)
        c=actor.light_component
        c.set_mobility(ue.ComponentMobility.MOVABLE)
        actor.set_actor_rotation(rot,False)
        c.set_editor_property("intensity",power)
        c.set_editor_property("light_color",ue.Color(*col,255))
        c.set_editor_property("cast_shadows",shadow)
        c.set_editor_property("light_source_angle",3.5)
    sky=ACTORS.spawn_actor_from_class(ue.SkyLight,V(0,0,1130))
    c=sky.light_component
    c.set_mobility(ue.ComponentMobility.MOVABLE)
    c.set_editor_property("source_type",ue.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
    c.set_editor_property("cubemap",ue.load_asset("/Engine/MapTemplates/Sky/DaylightAmbientCubemap"))
    c.set_editor_property("intensity",1.3);c.recapture_sky()
    pp=ACTORS.spawn_actor_from_class(ue.PostProcessVolume,V())
    pp.set_editor_property("unbound",True)
    s=pp.get_editor_property("settings")
    for key,value in (("auto_exposure_min_brightness",.45),("auto_exposure_max_brightness",.45),("auto_exposure_bias",.3),("vignette_intensity",.13)):
        s.set_editor_property("override_"+key,True)
        s.set_editor_property(key,value)
    pp.set_editor_property("settings",s)


def build(replace=False):
    if ASSETS.does_asset_exist(MAP) and not replace:
        raise RuntimeError("Pass replace=True to replace the existing arch workshop")
    material=arch_stone()
    world=ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    world.get_world_settings().set_editor_property("default_game_mode",ue.DreamArchGameMode.static_class())
    courtyard().place("Arch | Surveyors court")
    daylight()
    wall=ACTORS.spawn_actor_from_class(ue.DreamPipelineActor,V())
    wall.set_actor_label("Arch | Living masonry")
    wall.set_editor_property("run_simulation",False)
    wall.set_editor_property("pipeline_file","plugin:ArchWorkshop.dcomp")
    wall.set_editor_property("local_bounds_extent",V(640,130,500))
    wall.set_editor_property("material_slots",{"Stone":material})
    assert wall.reset_pipeline(),wall.get_editor_property("last_error")
    for label,tag,eye,target,fov,primary in [
        ("Front court","ArchFront",(242,-1331,374),(0,17,192),60,True),
        ("Inner reveal","ArchReveal",(-386,-757,272),(38,25,174),57,False),
        ("Garden side","ArchBack",(-240,615,210),(22,0,158),67,False),
    ]:
        cam=camera("Arch | "+label,eye,target,fov,primary)
        cam.set_editor_property("tags",[tag])
    assert ue.EditorLoadingAndSavingUtils.save_map(world,MAP), MAP
    return wall
