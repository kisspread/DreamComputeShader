"""Build the weaver's dye court and its two compute-driven surfaces in the UE editor."""

import math
import random
import sys
from pathlib import Path
import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts" / "Build"))
from BuildMedievalTown import Mesh, BASE, ACTORS, EDITOR, ASSETS, V, TAU, camera, tint

MAP = BASE + "/L_WeaversWeir"
FOLDER = BASE + "/WeaversWeir"
WATER = (-135, 0, 85)
CLOTH = (410, 145, 309)
LE = ue.MaterialEditingLibrary

LIMESTONE = (.50, .48, .36)
SLATE = (.132, .208, .205)
GROUT = (.147, .175, .143)
OAK = (.256, .138, .068)
OAK_LIGHT = (.402, .241, .128)
DARK_WOOD = (.117, .077, .054)
COPPER = (.60, .291, .112)
BRASS = (.85, .572, .194)
IRON = (.076, .116, .118)
BONE = (.84, .734, .522)
MADDER = (.57, .105, .064)
INDIGO = (.060, .192, .277)
BLUE = (.157, .344, .374)
PLASTER = (.579, .506, .342)

WATER_COLOR = """
float2 slope = normalize(NormalTap.xyz + float3(0,0,0.00001)).xy;
float2 bottom = UV + 0.41*slope;
float wave = saturate(NormalTap.w);
float2 tiles = bottom*float2(14.,14.);
float2 seam = abs(frac(tiles)-0.5);
float grout = smoothstep(0.452,0.492,max(seam.x,seam.y));
float deep = smoothstep(0.,0.75,UV.x)*0.45 + 0.3;
float moss = .5+.5*sin(bottom.x*28. + 3.*sin(bottom.y*12.))*sin(bottom.y*14.);
float3 floor = lerp(float3(.024,.134,.117),float3(.059,.272,.212),moss);
floor = lerp(floor, float3(.028,.142,.130),deep)*lerp(1.,.91,grout);
float3 n = normalize(float3(-slope*2.1,1));
float rim = pow(1.-saturate(dot(normalize(View),float3(-n.xy,n.z))),2.);
float3 reflected=reflect(-normalize(View),float3(-n.xy,n.z));
float gleam = pow(saturate(dot(reflected,normalize(float3(-.26,.66,.68)))),24.);
// Skylight and its clerestory bars are projected into the reflected view direction.
// A static water surface remains still. Only the solved normal or the camera moves their reflection.
float2 win=reflected.xz/max(.12,reflected.y);
float lower=.49+.06*win.x;
float lightband=smoothstep(lower-.08,lower+.04,win.y)*(1.-smoothstep(lower+.29,lower+.42,win.y));
lightband*=smoothstep(-.7,-.38,win.x)*(1.-smoothstep(.94,1.28,win.x))*smoothstep(.05,.35,reflected.y);
float bars=smoothstep(.04,.13,abs(frac((win.x+.13)*5.)-.5));
float sash=smoothstep(.007,.034,abs(win.y-lower-.156));
float reflection=lightband*(.58+.42*bars*sash);
float flash = saturate(dot(slope,float2(-.4,.9))*5.1 + wave*.80);
float front = smoothstep(.025,.34,wave) * (1.-.5*smoothstep(.51,.93,wave));
return floor*(1.+clamp(dot(slope,float2(.9,-.4))*3.5,-.62,.6))
       + rim*float3(.10,.20,.22) + gleam*float3(.38,.48,.42)
       + reflection*(.23+rim)*float3(.72,1.03,1.0)
       + flash*float3(.31,.52,.43) + front*float3(.055,.19,.154);
"""

CLOTH_COLOR = """
float2 p = UV;
float edge = min(min(p.x,1.-p.x),min(p.y,1.-p.y));
float3 indigo = float3(.044,.138,.210);
float3 teal = float3(.079,.310,.335);
float3 flax = float3(.86,.75,.48);
float3 madder = float3(.63,.155,.069);
float2 q = frac(p*float2(4.,3.))-.5;
float diamond = abs(q.x)+abs(q.y);
float rib = 1.-smoothstep(.009,.022,abs(diamond-.335));
float inner = 1.-smoothstep(.075,.105,diamond);
float2 rag = floor(p*float2(230.,190.));
float slub = .5+.5*sin(rag.x*7.3 + cos(rag.y)*.31);
float3 body = lerp(indigo,teal,.32+.24*cos(diamond*6.283));
float wovenBand=1.-smoothstep(.018,.026,abs(diamond-.265));
body=lerp(body,teal,wovenBand*.86);
body = lerp(body,flax,rib*.68);
body = lerp(body,madder,inner);
float weft = (1.-smoothstep(.018,.027,abs(frac((p.y-.017)*3.)-.5)))*.73;
body = lerp(body,teal,weft);
float border=1.-smoothstep(.055,.06,edge);
float stripe = 1.-smoothstep(.003,.005,abs(edge-.032));
float stitch = (1.-smoothstep(.009,.013,abs(edge-.005)))*step(.42,frac((p.x+p.y)*86.));
body = lerp(body,madder,border);
body = lerp(body,flax,max(stripe,stitch*.75));
return body*(.95+.08*slub);
"""


def surface_material(name, vertical, rebuild=False):
    path = FOLDER + "/" + name
    mat = ue.load_asset(path) if ASSETS.does_asset_exist(path) else None
    if mat and not rebuild:
        return mat
    if not mat:
        mat = ue.AssetToolsHelpers.get_asset_tools().create_asset(name, FOLDER, ue.Material, ue.MaterialFactoryNew())
    LE.delete_all_material_expressions(mat)

    def node(cls,x,y):
        return LE.create_material_expression(mat,cls,x,y)

    def custom(desc, code, kind, inputs,x,y):
        n=node(ue.MaterialExpressionCustom,x,y)
        pins=[]
        for pin_name,*_ in inputs:
            pin=ue.CustomInput(); pin.set_editor_property("input_name",pin_name); pins.append(pin)
        n.set_editor_property("inputs",pins)
        n.set_editor_property("description",desc)
        n.set_editor_property("code",code)
        n.set_editor_property("output_type",kind)
        for pin_name,source in inputs:
            assert LE.connect_material_expressions(source,"",n,pin_name)
        return n

    def texture(name,y):
        tex=node(ue.MaterialExpressionTextureObjectParameter,-1000,y)
        tex.set_editor_property("parameter_name",name)
        tex.set_editor_property("texture",ue.load_asset("/Engine/EngineResources/Black"))
        return tex

    def transform_local(vector,x,y):
        n=node(ue.MaterialExpressionTransform,x,y)
        n.set_editor_property("transform_source_type",ue.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        n.set_editor_property("transform_type",ue.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        assert LE.connect_material_expressions(vector,"",n,"")
        return n

    f3=ue.CustomMaterialOutputType.CMOT_FLOAT3
    uv=node(ue.MaterialExpressionTextureCoordinate,-1000,0)
    ofs=texture("DisplacementMap",-290)
    normal=texture("NormalMap",210)
    disp=custom("Rest to simulated position (cm)",
        "return Texture2DSampleLevel(T, TSampler, UV, 0).xyz;",f3,[("T",ofs),("UV",uv)],-690,-250)
    assert LE.connect_material_property(transform_local(disp,-390,-270),"",ue.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    sample=custom("Solver normal and wave intensity", "return Texture2DSampleLevel(T,TSampler,UV,0);",
        ue.CustomMaterialOutputType.CMOT_FLOAT4,[("T",normal),("UV",uv)],-690,200)
    fallback="float3(0,-1,0)" if vertical else "float3(0,0,1)"
    n=custom("Local shading normal", f"return dot(T.xyz,T.xyz)>.01 ? normalize(T.xyz) : {fallback};",
        f3,[("T",sample)],-445,210)
    assert LE.connect_material_property(transform_local(n,-185,170),"",ue.MaterialProperty.MP_NORMAL)
    pattern_uv=node(ue.MaterialExpressionTextureCoordinate,-1000,460)
    pattern_uv.set_editor_property("coordinate_index",1)
    args=[("UV",pattern_uv)] if vertical else [("UV",pattern_uv),("NormalTap",sample),("View",node(ue.MaterialExpressionCameraVectorWS,-710,570))]
    col=custom("Indigo damask" if vertical else "Glazed pool floor and reflected light",
        CLOTH_COLOR if vertical else WATER_COLOR,f3,args,-330,420)
    assert LE.connect_material_property(col,"",ue.MaterialProperty.MP_BASE_COLOR)
    if vertical:
        # Transmitted skylight keeps the reverse of the folded, two-sided textile readable.
        through=custom("Diffuse light through the dyed weave",
            "float f=.28+.24*saturate(dot(normalize(N.xyz),normalize(float3(-.45,-.65,.62)))); return Dye*f;",
            f3,[("Dye",col),("N",sample)],-140,570)
        assert LE.connect_material_property(through,"",ue.MaterialProperty.MP_EMISSIVE_COLOR)
    rough=node(ue.MaterialExpressionConstant,-340,710)
    rough.set_editor_property("r",.72 if vertical else .205)
    assert LE.connect_material_property(rough,"",ue.MaterialProperty.MP_ROUGHNESS)
    mat.set_editor_property("tangent_space_normal",False)
    mat.set_editor_property("two_sided",vertical)
    LE.recompile_material(mat)
    assert ASSETS.save_loaded_asset(mat,False)
    return mat


def ballast(m,center,size,color,cut=1.1):
    x,y,z=center; w,d,h=size
    a,b=w*.5,d*.5; c=min(cut,a*.25,b*.25)
    corners=[(x-a+c,y-b),(x+a-c,y-b),(x+a,y-b+c),(x+a,y+b-c),
             (x+a-c,y+b),(x-a+c,y+b),(x-a,y+b-c),(x-a,y-b+c)]
    m.rings(corners,[(z-h*.5,.98),(z-h*.5+min(1,h*.17),1),(z+h*.5-1,1),(z+h*.5,.98)],color)


def cistern():
    m=Mesh()
    x,y,w=WATER
    for side in (-1,1):
        for axis in (0,1):
            count=9; total=691 if axis==0 else 640
            for k in range(count):
                t=-total*.5+(k+.5)*total/count
                cx,cy=(x+t,y+side*332) if axis==0 else (x+side*332,y+t)
                length=total/count-1.35
                dims=(length,28,89) if axis==0 else (28,length,89)
                ballast(m,(cx,cy,45),dims,tint(SLATE,.89+.09*((k+axis)%4)),2)
                cap=(length,34,11) if axis==0 else (34,length,11)
                ballast(m,(cx,cy,91),cap,tint(LIMESTONE,.88+.05*(k%5)),1.8)
    # Both runs stop at the actual solver's open 120 cm throat.
    for side in (-1,1):
        for j in range(5):
            cy=y+side*(60+(j+.5)*52)
            ballast(m,(x,cy,w-13),(21.3,52,61),tint(SLATE,.88+.05*((j+1)%4)))
            ballast(m,(x,cy,w+16),(22.4,52,5.6),tint(LIMESTONE,.88+.05*(j%3)))
        for yy in (side*67,side*242):
            m.box((x,yy,w+19.2),(19.5,3.2,.7),COPPER)
    for k in range(14):
        xx=x-269+k*37
        m.box((xx,-348,78),(19,1.2,4.5),COPPER if k%3==0 else OAK_LIGHT)
    return m


def vat(m,x,y,h,r,color,dye):
    n=18; ring=[(x+r*math.cos(TAU*i/n),y+r*math.sin(TAU*i/n)) for i in range(n)]
    m.rings(ring,[(2,.76),(12,.88),(.53*h,1),(h-.8,.93),(h,.91)],color)
    for f,scale in ((.15,.91),(.52,1.015),(.88,.97)):
        m.rings(ring,[(h*f-1.8,scale),(h*f+1.8,scale)],IRON)
    m.rings(ring,[(h+.3,.895),(h+.8,.895)],dye)
    for i in range(n):
        a=TAU*i/n; b=TAU*(i+1)/n
        m.beam((x+.93*r*math.cos(a),y+.93*r*math.sin(a),h+1),
               (x+.93*r*math.cos(b),y+.93*r*math.sin(b),h+1),2.3,2.3,tint(color,1.28),6)


def bobbin(m,center,r,height,color):
    x,y,z=center
    m.beam((x,y,z),(x,y,z+height),r*.50,r*.50,OAK_LIGHT,10)
    for h in (0,height-2.2):
        m.beam((x,y,z+h),(x,y,z+h+2.1),r,r,OAK,12)
    for i in range(12):
        dh=(height-6)/12
        m.beam((x,y,z+3+dh*i),(x,y,z+3+dh*(i+1)),r*.87,r*.89,tint(color,.87+.1*(i%3)),12)


def sphere(m,origin,radius,color):
    x,y,z=origin
    rings=[]
    for i in range(1,16):
        ph=math.pi*(i/16.-.5)
        rings.append([(x+radius*math.cos(ph)*math.cos(TAU*j/32),y+radius*math.cos(ph)*math.sin(TAU*j/32),
                       z+radius*math.sin(ph)) for j in range(32)])
    for layer,(lo,hi) in enumerate(zip(rings,rings[1:])):
        c=COPPER if layer in (5,7) else color
        for j in range(32):
            k=(j+1)%32
            m.face((lo[j],lo[k],hi[k],hi[j]),tint(c,.96+.045*((j+layer)%3)),(lo[j][0]-x,lo[j][1]-y,lo[j][2]-z))
    m.face(rings[0],color,(0,0,-1));m.face(rings[-1],color,(0,0,1))


def loom():
    m=Mesh(); x,y,z=CLOTH
    for sign in (-1,1):
        p=x+sign*178
        ballast(m,(p,y,10),(35,42,20),LIMESTONE)
        m.box((p,y,z*.5),(13.5,16,z),OAK)
        m.box((p,y,27),(16.4,18.5,10),IRON)
        m.box((p,y,z-23),(15,17.6,7),COPPER)
        m.beam((p,y-54,12),(p,y,83),6.1,4.5,OAK_LIGHT)
        m.beam((p,y+60,11),(p,y,81),6.1,4.5,OAK)
        for yy in (-48,49): m.box((p,y+yy,6),(23,32,12),OAK)
    m.beam((x-190,y,z+1),(x+190,y,z+1),6.8,6.8,DARK_WOOD,12)
    for i in range(9):
        xx=x-156+i*39
        m.beam((xx,y-1.6,z+1),(xx,y-1.6,z+3),7.2,7.2,COPPER,10)
        m.box((xx,y-3,z-2),(4.5,6,10),BRASS)
    # A fired clay former rests on a spindle behind the cloth, at the solver's collision sphere.
    cx,cy,cz=x+48,y+70,z-137
    sphere(m,(cx,cy,cz),42,(.682,.267,.105))
    m.beam((cx,cy,4),(cx,cy,cz-39),6.4,5.4,OAK,10)
    ballast(m,(cx,cy,6),(36,36,12),SLATE)
    return m


def yard():
    m=Mesh(); rng=random.Random(1882)
    m.box((0,0,-27),(3000,2280,45),GROUT)
    for j in range(-6,7):
        y=j*103
        for k in range(-7,8):
            x=k*171+(j%2)*85.5
            if -443<x<169 and -288<y<288: continue
            c=tint(LIMESTONE,.76+.22*rng.random())
            ballast(m,(x,y,-2),(169,101,5),c,2)
    # Rear facade, with three tall arched-window shapes over the dye vats.
    m.box((0,595,245),(3000,33,490),PLASTER)
    m.box((0,562,29),(2960,32,58),SLATE)
    for x in range(-1020,1081,260):
        m.box((x,571,237),(17,28,474),tint(OAK,.86))
    for z in (137,404,473): m.box((0,562,z),(2960,19,15),OAK)
    for x in (-620,-100,680):
        w,h=101,219; sill=150; top=sill+h
        outline=[(x-w,sill),(x+w,sill),(x+w,top-28),(x+70,top),(x+30,top+14),(x-30,top+14),(x-70,top),(x-w,top-28)]
        m.face([(a,555,b) for a,b in outline],(.127,.237,.240),(0,-1,0))
        for i in range(len(outline)):
            a,b=outline[i],outline[(i+1)%len(outline)]
            m.beam((a[0],552,a[1]),(b[0],552,b[1]),5.8,5.8,OAK_LIGHT,7)
        for j in (-1,0,1):
            xx=x+j*43; m.box((xx,551,sill+h*.49),(5.1,6,h*.98),DARK_WOOD)
        for k in range(1,4):
            m.box((x,550,sill+51*k),(2*w,6.2,4.6),DARK_WOOD)
        m.box((x,545,sill-3),(2*w+28,30,7),LIMESTONE)
    m.box((0,536,496),(3000,135,32),DARK_WOOD)
    m.box((1490,210,224),(54,802,448),PLASTER)
    m.box((1490,210,33),(71,802,66),SLATE)
    for x in range(-1070,1080,65):
        m.box((x,508,484),(10,122,19),OAK_LIGHT)
    # Dyeing vessels, a mangle and its hand wheel.
    for x,h,r,dye in [(-535,77,47,INDIGO),(-426,91,48,MADDER),(-304,84,45,BLUE),(210,75,39,(.50,.30,.09))]:
        vat(m,x,442,h,r,OAK_LIGHT,dye)
    for x in (-110,-4):
        m.box((x,408,50),(9,52,99),OAK)
        m.box((x,408,6),(17,61,12),DARK_WOOD)
    for z in (59,77):
        m.beam((-112,407,z),(-2,407,z),8.4,8.4,LIMESTONE,16)
    for y in (391,425): m.box((-57,y,99),(137,8,10),OAK_LIGHT)
    for i in range(16):
        a,b=i*TAU/16,(i+1)*TAU/16
        m.beam((6,408+27*math.cos(a),72+27*math.sin(a)),(6,408+27*math.cos(b),72+27*math.sin(b)),2.5,2.5,IRON,7)
        if i%4==0: m.beam((6,408,72),(6,408+27*math.cos(a),72+27*math.sin(a)),1.5,1.6,COPPER)
    # Dry worktop and yarn cones at the far-right edge.
    for x in (635,775):
        for y in (40,106): m.box((x,y,40),(10,10,79),OAK)
    m.box((705,73,81),(166,86,9),OAK_LIGHT)
    for x,y,r,h,col in [(660,65,11,30,MADDER),(692,76,13.5,38,INDIGO),(731,82,11,27,BONE),(757,61,10,22,BLUE)]:
        bobbin(m,(x,y,86),r,h,col)
    return m


def atmosphere():
    def sun(name,rot,color,power,shadows):
        a=ACTORS.spawn_actor_from_class(ue.DirectionalLight,V(0,0,1500))
        a.set_actor_label(name)
        c=a.light_component
        c.set_editor_property("mobility",ue.ComponentMobility.MOVABLE)
        a.set_actor_rotation(rot,False)
        c.set_editor_property("light_color",ue.Color(*color,255))
        c.set_editor_property("intensity",power)
        c.set_editor_property("cast_shadows",shadows)
        c.set_editor_property("light_source_angle",3)
    sun("Weir | West sun",ue.Rotator(pitch=-53,yaw=42),(255,235,197),4.55,True)
    sun("Weir | Sky fill",ue.Rotator(pitch=-34,yaw=132),(191,223,251),1.48,False)
    sky=ACTORS.spawn_actor_from_class(ue.SkyLight,V(0,0,1200))
    sky.set_actor_label("Weir | Courtyard skylight")
    c=sky.light_component; c.set_editor_property("mobility",ue.ComponentMobility.MOVABLE)
    c.set_editor_property("source_type",ue.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
    c.set_editor_property("cubemap",ue.load_asset("/Engine/MapTemplates/Sky/DaylightAmbientCubemap"))
    c.set_editor_property("intensity",.92); c.recapture_sky()
    pp=ACTORS.spawn_actor_from_class(ue.PostProcessVolume,V())
    pp.set_editor_property("unbound",True)
    pp.set_actor_label("Weir | Daylight exposure")
    st=pp.get_editor_property("settings")
    for k,v in [("auto_exposure_min_brightness",.35),("auto_exposure_max_brightness",.35),
                ("auto_exposure_bias",.28),("vignette_intensity",.12),("bloom_intensity",.1),
                ("ambient_occlusion_intensity",.6)]:
        st.set_editor_property("override_"+k,True);st.set_editor_property(k,v)
    pp.set_editor_property("settings",st)


def materials(rebuild=False):
    ASSETS.make_directory(FOLDER)
    return (surface_material("M_WeirWater",False,rebuild),surface_material("M_IndigoDamask",True,rebuild))


def build(replace=False):
    if ASSETS.does_asset_exist(MAP) and not replace: raise RuntimeError("Use replace=True to regenerate the existing weir.")
    mats=materials()
    world=ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    world.get_world_settings().set_editor_property("default_game_mode",ue.DreamWeirGameMode.static_class())
    cistern().place("Weir | Divided stone cistern")
    loom().place("Weir | Loom and clay former")
    yard().place("Weir | Dyer courtyard")
    atmosphere()
    for vert,pos,grid,label,source,mat in [(False,WATER,(64,64),"Weir | Wash Basin","ShallowBasin",mats[0]),
                                           (True,CLOTH,(33,25),"Weir | Dyed Sail","WindCloth",mats[1])]:
        a=ACTORS.spawn_actor_from_class(ue.DreamGridSurface,V(*pos))
        a.set_actor_label(label)
        a.set_actor_location(V(*pos),False,False)
        a.set_editor_property("grid_size",ue.IntPoint(*grid))
        a.set_editor_property("cell_size",10.)
        a.set_editor_property("vertical",vert)
        a.set_editor_property("surface_material",mat)
        a.set_editor_property("pipeline_file","plugin:"+source+".dcomp")
        assert a.reset_pipeline(),(label,a.get_editor_property("last_error"))
    for name,tag,eye,target,fov,primary in [
        ("Ripple Channel","WeirBasinCamera",(-420,-690,594),(-140,6,82),48,False),
        ("Indigo Loom","WeirLoomCamera",(41,-359,253),(408,153,187),46,False),
        ("Dye Yard","WeirOverview",(-465,-1125,705),(65,54,134),54,True)]:
        cam=camera("Weir | "+name,eye,target,fov,primary)
        cam.set_editor_property("tags",[tag])
    assert ue.EditorLoadingAndSavingUtils.save_map(world,MAP)
