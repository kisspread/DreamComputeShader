"""Build a captured, forked alpine stream and the Stonewater Reach shallow-water demo."""
import math
import random
import sys
from pathlib import Path

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts" / "Build"))
from BuildMedievalTown import Mesh, BASE, ACTORS, EDITOR, ASSETS, V, TAU, PALETTE, unit, tint, mix, camera
from BuildWeaversWeir import ballast

FOLDER = BASE + "/StonewaterReach"
MAP = BASE + "/L_StonewaterReach"
LE = ue.MaterialEditingLibrary
SOURCE_A = (-1570., -270.)
SOURCE_B = (-760., 750.)
MAIN = [(-1940,-220),(-1570,-270),(-1150,-330),(-800,-300),(-490,-220),(-210,-110),
        (45,36),(300,-20),(530,-48),(810,-220),(1030,-150),(1250,-90),(1520,-120),(1960,-350)]
FEEDER = [(-900,850),(-760,750),(-525,595),(-265,365),(-85,210),(45,36)]
SPILL = [(-75,102),(125,223),(360,390),(530,457),(760,378),(940,230),(1100,-82)]

def clamp(v,lo=0.,hi=1.):
    return max(lo,min(hi,v))

def smooth(t):
    t=clamp(t)
    return t*t*(3-2*t)

def ramp(a,b,x):
    return smooth((x-a)/(b-a))

def curve(path,x):
    if x<=path[0][0]: return path[0][1]
    for (a,u),(b,v) in zip(path,path[1:]):
        if x<=b:
            s=(x-a)/(b-a)
            return u+(v-u)*s
    return path[-1][1]

def floor_level(x):
    return (390.-.045*(x+1570)-68*ramp(-1220,-1150,x)-80*ramp(-895,-825,x)
            -73*ramp(-590,-520,x)-43*ramp(-380,-300,x)-24*ramp(890,990,x))

def bank(d,w):
    # Fine gravel in the wetted channel, a flat fringe, then an undercut face and a vegetated terrace.
    q=abs(d)/w
    return 4.3*min(q,1)**2 + 31*ramp(.55,1.14,q) + 108*ramp(1.08,1.49,q) + 92*ramp(1.4,2.6,q) + max(q-2.3,0)*48.

def ell(x,y,cx,cy,rx,ry):
    return math.exp(-((x-cx)/rx)**2-((y-cy)/ry)**2)

def terrain_height(x,y):
    base=floor_level(x)
    pool=ell(x,y,1280,-91,510,640)
    main_y=curve(MAIN,x)
    width=126.+14*math.sin(x*.0041)+110*pool-21*ell(x,y,300,-20,200,350)
    a=base + bank(y-main_y,width)-23*pool + max(-1705.-x,0.)*1.16
    fy=curve(FEEDER,x)
    branch=base+48*ramp(45,-760,x)+bank(y-fy,82.+11*math.sin(x*.008)) + max(-796.-x,0.)*.93+max(x-45,0.)*1.4
    sy=curve(SPILL,x)
    bypass=base+24+bank(y-sy,74.+42*ell(x,y,530,450,270,240))+max(-65.-x,0.)*1.65+max(x-1100,0.)*1.8
    high=(320-.050*x+.094*abs(y)+110*math.sin(.00165*x+.0011*y)+43*math.cos(.0017*y-.001*x)
          +105*ell(x,y,-1390,780,900,430))
    height=min(a,branch,bypass,high)
    detail=(3.3*math.sin(x*.018+y*.012)+1.7*math.cos(.022*y-.011*x)
            +1.0*math.sin(x*.038-y*.025))
    wet=min(abs(y-main_y)/width,abs(y-fy)/100+max(-760-x,0)/80+max(x-50,0)/80,
            abs(y-sy)/110+max(-65-x,0)/80+max(x-1100,0)/80)
    height+=detail*(.5+2.8*ramp(.65,1.7,wet))
    # Rock in the captured mesh deflects flow and breaks up the waterfall lips.
    for cx,cy,rx,ry,h in [(-1190,-301,67,46,38),(-982,-335,74,42,62),(-858,-250,80,41,48),
            (-558,-241,53,34,43),(-572,-355,82,35,53),(-237,-70,48,26,20),(-356,327,61,23,38),
            (745,-102,157,64,55),(1325,-165,75,27,31),(1480,-48,107,46,24)]:
        height+=h*ell(x,y,cx,cy,rx,ry)
    return height

def make_material(name, water, rebuild, *, guided=False):
    path=FOLDER+"/"+name
    m=ue.load_asset(path) if ASSETS.does_asset_exist(path) else None
    if m and not rebuild: return m
    if not m:
        m=ue.AssetToolsHelpers.get_asset_tools().create_asset(name,FOLDER,ue.Material,ue.MaterialFactoryNew())
    LE.delete_all_material_expressions(m)
    def node(cls,x,y): return LE.create_material_expression(m,cls,x,y)
    def custom(desc,code,kind,inputs,x,y):
        n=node(ue.MaterialExpressionCustom,x,y)
        pins=[]
        for key,_,_ in inputs:
            pin=ue.CustomInput();pin.set_editor_property("input_name",key);pins.append(pin)
        n.set_editor_property("inputs",pins);n.set_editor_property("description",desc)
        n.set_editor_property("code",code);n.set_editor_property("output_type",kind)
        for key,s,output in inputs: assert LE.connect_material_expressions(s,output,n,key)
        return n
    def tex(param,y):
        n=node(ue.MaterialExpressionTextureObjectParameter,-1050,y)
        n.set_editor_property("parameter_name",param)
        n.set_editor_property("texture",ue.load_asset("/Engine/EngineResources/Black"))
        return n
    f1,f2,f3,f4=(getattr(ue.CustomMaterialOutputType,"CMOT_FLOAT"+suffix) for suffix in ("1","2","3","4"))
    pos=node(ue.MaterialExpressionWorldPosition,-1100,550)
    texcoord=node(ue.MaterialExpressionTextureCoordinate,-1050,-130)
    # Mesh UV0 uses metres. Match the solver's texel centres at the outer grid vertices.
    if not water:
        texcoord=custom("Survey coordinates","return (Place.xy + float2(1920.,1280.))/float2(3840.,2560.);",f2,[("Place",pos,"")],-850,470)
    def sample(param,y):
        return custom(param+" field","return Texture2DSampleLevel(T,TSampler,UV,0);",f4,[("T",tex(param,y),""),("UV",texcoord,"")],-575,y)
    flow=sample("FlowWet",140)
    if water:
        m.set_editor_property("blend_mode",ue.BlendMode.BLEND_TRANSLUCENT)
        m.set_editor_property("translucency_lighting_mode",ue.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        m.set_editor_property("two_sided",True)
        m.set_editor_property("tangent_space_normal",False)
        dis=sample("DisplacementMap",-595)
        if guided:
            section=node(ue.MaterialExpressionTextureCoordinate,-1050,-815)
            section.set_editor_property("coordinate_index",1)
            disp=custom("Fixed banks and junctions","return P.xyz*saturate(Section.x);",
                        f3,[("P",dis,""),("Section",section,"")],-290,-600)
            flow=custom("Depth of the clipped river bed","return float4(F.rgb,max(0.,Section.y));",
                        f4,[("F",flow,""),("Section",section,"")],-415,140)
        else:
            disp=custom("Captured surface height","return P.xyz;",f3,[("P",dis,"")],-290,-600)
        trans=node(ue.MaterialExpressionTransform,-60,-600)
        trans.set_editor_property("transform_source_type",ue.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        trans.set_editor_property("transform_type",ue.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        assert LE.connect_material_expressions(disp,"",trans,"")
        assert LE.connect_material_property(trans,"",ue.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        nt=sample("NormalMap",-320)
        time=node(ue.MaterialExpressionTime,-595,650)
        if guided:
            nt=custom("Short ripples carried by the solved current",GUIDED_NOISE+GUIDED_RIPPLES,f4,
                [("Flow",flow,""),("Surface",nt,""),("Place",pos,""),("Clock",time,"")],-399,-320)
            nt=custom("Rest at shared banks","return lerp(float4(0,0,1,.05),T,smoothstep(0.,1.,Section.x));",f4,
                [("T",nt,""),("Section",section,"")],-304,-320)
        n=custom("Signed flow surface normal","return dot(T.xyz,T.xyz)>.05 ? normalize(T.xyz) : float3(0,0,1);",f3,[("T",nt,"")],-235,-330)
        assert LE.connect_material_property(n,"",ue.MaterialProperty.MP_NORMAL)
        cam=node(ue.MaterialExpressionCameraVectorWS,-595,350)
        optical=custom("River optics: depth, flow direction and advected foam",
            (GUIDED_NOISE if guided else REACH_NOISE) + WATER_OPTICS,f4,
            [("Flow",flow,""),("Surface",nt,""),("Place",pos,""),("View",cam,""),("Clock",time,"")],-260,50)
        if guided:
            optical=custom("Shared junction optics",
                "return lerp(float4(.025,.112,.119,.56*smoothstep(0.,9.,Section.y)),C,smoothstep(0.,1.,Section.x));",
                f4,[("C",optical,""),("Section",section,"")],-117,50)
        col=custom("River colour","return C.rgb;",f3,[("C",optical,"")],10,50)
        alpha=custom("Dry shore and submerged gravel","return C.a;",f1,[("C",optical,"")],10,160)
        assert LE.connect_material_property(alpha,"",ue.MaterialProperty.MP_OPACITY)
        rough=custom("Smooth pools, broken water","return lerp(.21,.62,saturate(N.w));",f1,[("N",nt,"")],10,280)
        il=custom("Sky scattering","return C.rgb*.32;" if guided else "return C.rgb*.25;",f3,[("C",optical,"")],10,380)
        assert LE.connect_material_property(il,"",ue.MaterialProperty.MP_EMISSIVE_COLOR)
    else:
        col=custom("Sediment, bedrock bands and recently wetted banks",BED_COLOUR,f3,
            [("Soil",node(ue.MaterialExpressionVertexColor,-520,-220),""),("Place",pos,""),("Flow",flow,"")],-180,-110)
        rough=custom("Wet rock sheen","return lerp(.9,.27,saturate(Flow.b));",f1,[("Flow",flow,"")],-130,140)
    assert LE.connect_material_property(col,"",ue.MaterialProperty.MP_BASE_COLOR)
    assert LE.connect_material_property(rough,"",ue.MaterialProperty.MP_ROUGHNESS)
    errors=LE.recompile_material(m)
    if errors:
        raise RuntimeError(f"{name} failed to compile: {list(errors)}")
    assert ASSETS.save_loaded_asset(m,False)
    return m

REACH_NOISE="""
struct RillNoise {
    float noise(float2 p) {
        float2 i=floor(p),f=frac(p); f=f*f*(3.-2.*f);
        float4 j=frac(sin(dot(i,float2(127.1,311.7))+float4(0,127.1,311.7,438.8))*43758.5453);
        return lerp(lerp(j.x,j.y,f.x),lerp(j.z,j.w,f.x),f.y);
    }
    float lace(float2 p) {
        float broad=noise(p*.035);
        float pools=noise(p*.081+float2(broad*1.8,-broad*.9));
        return .55*broad+.33*pools+.12*noise(p*.17+float2(.8,broad*.6));
    }
};
"""
# A long map river may be many kilometres from the origin. A corner shared
# by adjacent cells must use exactly the same inputs, even at large offsets.
# Keep the published Stonewater Reach material and demo independent.
GUIDED_NOISE="""
struct RillNoise {
    float noise(float2 p) {
        int2 cell=int2(floor(p));
        float2 f=frac(p);
        f=f*f*f*(f*(f*6.-15.)+10.);
        uint4 x=asuint(cell.x)+uint4(0,1,0,1);
        uint4 y=asuint(cell.y)+uint4(0,0,1,1);
        uint4 h=x*0x8da6b343u ^ y*0xd8163841u;
        h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16;
        float4 j=float4(h>>8)*(1./16777216.);
        return lerp(lerp(j.x,j.y,f.x),lerp(j.z,j.w,f.x),f.y);
    }
    float lace(float2 p) {
        // Rotate successive octaves and curl the fine threads around eddies.
        float2 q=float2(.8*p.x-.6*p.y,.6*p.x+.8*p.y);
        float broad=noise(q*.021);
        float pools=noise(p*.055+float2(broad*2.7,-broad*1.6));
        float tendrils=noise(q*.128+float2(pools*1.3,broad*2.1));
        return .41*broad+.34*pools+.25*tendrils-.115;
    }
    float2 ripple(float2 p, float fine) {
        float2 q=float2(.8*p.x-.6*p.y,.6*p.x+.8*p.y);
        float2 mid=float2(noise(q*.036),noise(q*.061+7.4))-.5;
        float2 r=p*.132+mid.yx*1.24;
        return .60*mid+fine*.32*(float2(noise(r),noise(r.yx+13.))-.5);
    }
};
"""
GUIDED_RIPPLES="""
// The original 20 cm grid becomes anisotropic in a long, narrow reach.
// Work in world cm for capillary detail and fade it below pixel size.
RillNoise field;
float2 p=Place.xy;
float t=frac(Clock*.67);
float2 drift=Flow.xy*.94;
float footprint=max(length(ddx(p)),length(ddy(p)));
float fine=1.-smoothstep(1.4,6.,footprint);
float2 r=lerp(field.ripple(p-drift*(t-.5),fine),
              field.ripple(p-drift*(frac(t+.5)-.5),fine),abs(2.*t-1.));
float energy=smoothstep(2.,145.,length(Flow.xy))*smoothstep(0.,18.,Flow.a);
float3 normal=normalize(float3(Surface.xy+r*energy*(1.-smoothstep(7.,23.,footprint)),max(.01,Surface.z)));
float froth=saturate(Surface.w*(.66+energy*.42)+energy*max(0.,length(r)-.18)*.64);
return float4(normal,froth);
"""
WATER_OPTICS="""
RillNoise field;
float depth = max(0.,Flow.a);
clip(depth-.85);
float3 n=normalize(Surface.xyz+float3(0,0,.00001));
float2 velocity=Flow.xy;
float speed=length(velocity);
float fall=saturate((1.-n.z)*2.3);
float foam=saturate(Surface.w);
float2 p=Place.xy;
// Two phased noise samples advect with the measured water velocity. A still pool stays still.
float time=frac(Clock*.58), timeB=frac(time+.5);
float2 draw=velocity*.43;
float lace=lerp(field.lace(p-draw*time),field.lace(p-draw*timeB),abs(2.*time-1.));
float run=smoothstep(36.,174.,speed);
float rapids=saturate((foam*.86+fall*run*.51)*smoothstep(.22,.74,lace)*smoothstep(1.,5.,depth));
float3 reflected=reflect(-normalize(View),n);
float sky=saturate(reflected.z*.72+.33);
float glint=pow(saturate(dot(reflected,normalize(float3(-.42,.58,.70)))),13.);
float rim=pow(1.-abs(dot(normalize(View),n)),2.8);
float3 col=lerp(float3(.031,.156,.129),float3(.011,.082,.083),smoothstep(2.,48.,depth));
col+=sky*float3(.034,.071,.075)+rim*float3(.11,.14,.15)+glint*float3(.14,.17,.17);
col=lerp(col,float3(.85,.91,.82),rapids);
float alpha=smoothstep(.85,4.,depth)*saturate(.25+.45*smoothstep(2.,41.,depth)+rim*.13+rapids*.48);
return float4(col,alpha);
"""
BED_COLOUR="""
float2 p=Place.xy;
float lamina=.5+.5*sin(.078*Place.z+.011*p.x+.015*p.y+.55*sin(.014*p.y));
float grain=frac(sin(dot(floor(p*1.14),float2(127.1,311.7)))*43758.5453);
float vein=smoothstep(.925,.992,lamina)*smoothstep(-.48,.52,sin(p.x*.0105+p.y*.023));
float silt=.5+.5*cos(dot(p,float2(.045,.067))+.65*sin(p.x*.018))*sin(p.y*.043+cos(p.x*.036));
float3 c=Soil.rgb*(.84+.12*lamina+.062*grain+.11*silt)+vein*float3(.068,.062,.050)+float3(.024,.015,.005);
float wet=saturate(Flow.b);
return lerp(c,c*float3(.43,.52,.53),wet);
"""

def terrain_material(rebuild=False): return make_material("M_StratifiedBanks",False,rebuild)
def water_material(rebuild=False): return make_material("M_ReachWater",True,rebuild)
def guided_water_material(rebuild=False): return make_material("M_GuidedReachWater",True,rebuild,guided=True)

def bed(rebuild=False):
    path=FOLDER+"/SM_ReachBed"
    if ASSETS.does_asset_exist(path) and not rebuild: return ue.load_asset(path)
    m=Mesh()
    nx,ny=194,130
    heights=[]
    for j in range(ny):
        y=-1290+20*j
        heights.append([terrain_height(-1930+20*i,y) for i in range(nx)])
    for j,row in enumerate(heights):
        y=-1290+j*20
        for i,z in enumerate(row):
            x=i*20-1930
            dx=(row[min(i+1,nx-1)]-row[max(i-1,0)])/(20. if i in (0,nx-1) else 40.)
            dy=(heights[min(j+1,ny-1)][i]-heights[max(j-1,0)][i])/(20. if j in (0,ny-1) else 40.)
            slope=math.hypot(dx,dy)
            patch=.5+.25*math.sin(.013*x+.005*y)+.17*math.cos(.019*y-.008*x)+.08*math.sin(.034*x+.043*y)
            cover=clamp((z-floor_level(x)-52)/125)*(1-ramp(.34,.97,slope))
            stone=mix((.224,.238,.235),(.437,.429,.344),patch)
            gravel=mix((.22,.26,.231),(.489,.399,.248),patch)
            rockiness=ramp(.16,.87,slope)
            core=mix(gravel,stone,rockiness)
            moss=mix((.158,.253,.170),(.387,.409,.238),patch)
            m.vertices.append((x,y,z));m.normals.append(unit((-dx,-dy,1)))
            m.colors.append(tint(mix(core,moss,cover),.957+.07*patch))
            if i and j:
                k=j*nx+i
                if (i+j)&1: m.faces.extend(((k-nx-1,k,k-nx),(k-nx-1,k-1,k)))
                else: m.faces.extend(((k-nx-1,k-1,k-nx),(k-nx,k-1,k)))
    opts=ue.GeometryScriptCreateNewStaticMeshAssetOptions()
    opts.set_editor_property("enable_collision",True)
    opts.set_editor_property("enable_recompute_tangents",True)
    opts.set_editor_property("collision_mode",ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    if ASSETS.does_asset_exist(path):
        mesh=ue.load_asset(path)
        _,result=ue.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(m.dynamic(),mesh,ue.GeometryScriptCopyMeshToAssetOptions(),ue.GeometryScriptMeshWriteLOD())
        assert result==ue.GeometryScriptOutcomePins.SUCCESS
    else:
        mesh,result=ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(m.dynamic(),path,opts)
        assert mesh
    mesh.set_material(0,terrain_material())
    assert ASSETS.save_loaded_asset(mesh,False)
    return mesh

SLATE=(.174,.202,.210)
SHALE=(.316,.318,.277)
LEDGE=(.474,.438,.339)
FERN=(.225,.347,.214)
WARM=(.473,.314,.180)
TIMBER=(.261,.152,.079)
BEAM=(.143,.115,.086)
IRON=(.107,.133,.133)
BRASS=(.725,.481,.197)

def survey_asset(m,name,mat=PALETTE,rebuild=False):
    path=FOLDER+"/SM_"+name
    if ASSETS.does_asset_exist(path):
        asset=ue.load_asset(path)
        if rebuild:
            _,outcome=ue.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(m.dynamic(),asset,ue.GeometryScriptCopyMeshToAssetOptions(),ue.GeometryScriptMeshWriteLOD())
            assert outcome==ue.GeometryScriptOutcomePins.SUCCESS
    else:
        options=ue.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.set_editor_property("enable_collision",True)
        options.set_editor_property("collision_mode",ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        options.set_editor_property("enable_recompute_tangents",True)
        asset,outcome=ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(m.dynamic(),path,options)
        assert outcome==ue.GeometryScriptOutcomePins.SUCCESS and asset
    asset.set_material(0,mat)
    assert ASSETS.save_loaded_asset(asset,False)
    return asset

def outcrop(m,x,y,z,rx,ry,h,angle,seed,color,conform=False,buried_root=0.):
    # Four asymmetric strata produce chipped sides and an exposed bedding plane.
    rng=random.Random(seed); n=9
    shape=[]
    for j in range(n):
        a=2*math.pi*j/n+rng.uniform(-.12,.12)
        r=rng.uniform(.83,1.13)
        px,py=rx*r*math.cos(a),ry*r*math.sin(a)
        shape.append((px*math.cos(angle)-py*math.sin(angle),px*math.sin(angle)+py*math.cos(angle),rng.random()))
    lo=None
    for level,(f,r) in enumerate(((0,.81),(.23,1),(.58,.94),(.63,.95),(.88,.77),(1,.53))):
        row=[]
        for dx,dy,v in shape:
            px=x+dx*r+rx*f*.09; py=y+dy*r-ry*f*.1
            pz=z+h*f*(.86+v*.14)+f*dy*.13
            if conform:
                delta=terrain_height(px,py)-terrain_height(x,y)
                pz+=(1.-.56*f)*delta
            row.append((px,py,pz))
        if lo:
            for j in range(n):
                k=(j+1)%n
                outward=(shape[j][0]+shape[k][0],shape[j][1]+shape[k][1],0)
                col=tint(color,(1.18 if level==3 else .89+.3*shape[j][2]))
                m.face((lo[j],lo[k],row[k],row[j]),col,outward)
        else:
            floor=[(px,py,pz-buried_root) for px,py,pz in row]
            m.face(floor,color,(0,0,-1))
            if buried_root:
                for j in range(n):
                    k=(j+1)%n
                    m.face((floor[j],floor[k],row[k],row[j]),tint(color,.83+.21*shape[j][2]),
                           (shape[j][0]+shape[k][0],shape[j][1]+shape[k][1],0))
        lo=row
    m.face(lo,tint(color,1.11),(0,0,1))

def rock_asset(rebuild=False):
    m=Mesh()
    # The submerged column stays within the existing footprint, continuing the outcrop into its steep bank.
    outcrop(m,0,0,-4,53,37,67,-.17,38,SHALE,buried_root=230.)
    return survey_asset(m,"SchistBlock",terrain_material(),rebuild)

def pine(m,x,y,z,h,seed,autumn=False):
    rng=random.Random(seed)
    radius=h*rng.uniform(.155,.215)
    wood=tint(TIMBER,rng.uniform(.70,.96))
    m.beam((x,y,z-3),(x+5,y+4,z+.93*h),h*.036,h*.009,wood,7)
    low=(.169,.228,.141) if not autumn else (.459,.293,.104)
    high=(.222,.323,.203) if not autumn else (.759,.486,.148)
    for tier in range(5):
        base=.17+tier*.14
        w=radius*(1-tier*.157)
        n=10
        start=rng.random()*TAU
        top=(x+4+tier,y+4,z+h*(base+.32-tier*.008))
        outline=[]
        for j in range(n):
            t=start+j*TAU/n
            r=w*rng.uniform(.84,1.1)*(1. if j%2 else .86)
            outline.append((x+math.cos(t)*r+tier,y+math.sin(t)*r,z+h*(base+rng.uniform(-.064,.033))))
        for j,p in enumerate(outline):
            q=outline[(j+1)%n]
            m.face((p,q,top),tint(mix(low,high,.19+tier*.13),rng.uniform(.85,1.11)),(p[0]-x,p[1]-y,h*.15))
        m.face(outline,tint(low,.78),(0,0,-1))

def vegetation():
    m=Mesh();r=random.Random(54829)
    for i in range(250):
        x=r.uniform(-1860,1860);y=r.uniform(-1210,1210)
        z=terrain_height(x,y)
        away=min(abs(y-curve(MAIN,x))/155,
                 abs(y-curve(FEEDER,x))/100+max(-800-x,0)/75+max(x-50,0)/75,
                 abs(y-curve(SPILL,x))/110+max(-70-x,0)/70+max(x-1110,0)/70)
        # Low foreground banks remain open for the camera and the floodplain.
        if away<1.60 or z-floor_level(x)<124 or (x>740 and abs(y+50)<530): continue
        if abs(y)<730 and r.random()<.45: continue
        if y<-440 and abs(x)<1700 and r.random()<.81: continue
        if (x-340)**2+(y+235)**2<260**2: continue
        slope=math.hypot(terrain_height(x+10,y)-terrain_height(x-10,y),terrain_height(x,y+10)-terrain_height(x,y-10))/20
        if slope>1.02: continue
        pine(m,x,y,z-18,r.uniform(105,283),i,r.random()<.245)
    for i in range(640):
        x=r.uniform(-1900,1890);y=r.uniform(-1250,1250)
        z=terrain_height(x,y)
        above=z-floor_level(x)
        if not (38<above<148): continue
        h=r.uniform(9,32)
        for k in range(r.randrange(3,7)):
            ang=r.uniform(0,TAU)
            vx,vy=math.cos(ang),math.sin(ang)
            qx,qy=x+vx*r.uniform(2,11),y+vy*r.uniform(2,11)
            m.face(((qx-2*vy,qy+2*vx,z-2),(qx+3*vy,qy-3*vx,z-2),(qx+vx*h*.4,qy+vy*h*.4,z+h)),
                   tint(FERN,r.uniform(.7,1.4)),(vx,vy,.25))
            if k==1 and i%4==0:
                m.beam((qx,qy,z),(qx+3*vx,qy+3*vy,z+h+5),.8,.55,(.388,.364,.195),4)
                m.beam((qx+3*vx,qy+3*vy,z+h),(qx+4*vx,qy+4*vy,z+h+8),1.8,1.2,TIMBER,5)
    return m

def banks():
    m=Mesh();r=random.Random(318)
    for i in range(490):
        x=r.uniform(-1900,1880); y=r.uniform(-1240,1240)
        z=terrain_height(x,y)
        rise=z-floor_level(x)
        if rise<32: continue
        if i%4==0 and rise>140: continue
        if abs(x-300)<135 and abs(y)<340: continue
        size=r.uniform(4,12) if i%4 else r.uniform(26,70)
        q=r.uniform(.48,.82)
        outcrop(m,x,y,z-size*.37,size,size*q,size*r.uniform(.55,1.12),r.uniform(-.55,.55),i,tint(SHALE,r.uniform(.78,1.41)),True)
    # Bedrock shelves articulate the upstream falls well above the wet channel.
    for i,(x,side) in enumerate([(-1301,-1),(-1088,1),(-798,-1),(-611,1),(-317,-1)]):
        y=curve(MAIN,x)+side*r.uniform(193,258)
        z=terrain_height(x,y)
        outcrop(m,x,y,z-24,r.uniform(65,101),r.uniform(26,40),r.uniform(43,68),r.uniform(-.48,.42),i+390,SLATE,True)
    return m

def gate_asset(rebuild=False):
    m=Mesh()
    for j in range(10):
        h=20.5;z=-96+j*20
        m.box((0,0,z),(24,364,h),tint(TIMBER,.83+.10*(j%3)))
    for x in (-14.,14.):
        for y in (-122.,0.,122.):
            m.box((x,y,-1),(4.3,9.5,213),IRON)
        for y in range(-160,178,40):
            for z in (-64,72):
                m.box((x*1.18,y,z),(4.5,5.,5.),BRASS)
    return survey_asset(m,"TimberSluice",PALETTE,rebuild)

def ctl_station():
    m=Mesh();x=300.;z=241.
    for sy in (-1,1):
        y=sy*201.-10
        for j in range(5):
            ballast(m,(x,y,69+j*28),(107,50,28),tint(LEDGE,.86+.065*(j%4)),8)
        m.box((x,y,331),(23,23,378),BEAM)
        m.box((x,y,519),(36,30,12),TIMBER)
        m.box((x+48,y,228),(18,19,159),TIMBER)
        m.beam((x+48,y,168),(x+48,y+sy*68,178),6,6,TIMBER,5)
        m.beam((x,y,448),(x,y-sy*55,502),6.5,6.5,TIMBER,5)
    for j in range(24):
        m.box((x+51,-212+j*18,241),(86,17.5,8),tint(TIMBER,.88+.08*(j%4)))
    for by in (-211,-75,60,199):
        m.box((x+91,by,266),(7,8,57),TIMBER)
    m.box((x+91,-6,292),(7,425,7),TIMBER)
    m.box((x+91,-6,271),(5,425,4.5),TIMBER)
    m.box((x,-9,506),(23,443,23),TIMBER)
    m.beam((x-8,-208,320),(x-8,207,320),6,6,IRON,12)
    for yy in (-188,-110,108,185):
        m.beam((x-9,yy,310),(x-9,yy,332),9.6,9.6,BRASS,10)
    for j in range(18):
        a=j*TAU/18; b=(j+1)*TAU/18
        m.beam((x+26*math.cos(a),-222,320+26*math.sin(a)),(x+26*math.cos(b),-222,320+26*math.sin(b)),2.9,2.9,BRASS,7)
        if j%3==0:
            m.beam((x,-222,320),(x+26*math.cos(a),-222,320+26*math.sin(a)),2.2,2.2,IRON,6)
    return m

def source_arch(m,x,y):
    z=terrain_height(x,y)
    for side in (-1,1):
        for j in range(3):
            ballast(m,(x-48,y+side*54,z+12+j*22),(64,22,22),tint(LEDGE,1.06-.08*j),4)
    ballast(m,(x-48,y,z+75),(70,135,22),LEDGE,5.5)
    for i in range(6):
        m.box((x-81,y-43+i*17,z+37),(5,3,65),IRON)

def landscape_frame():
    m=Mesh()
    for x,y in (SOURCE_A,SOURCE_B): source_arch(m,x,y)
    # A slatted measuring stick and copper bands mark actual changes in water level.
    for x,y in [(146,92),(679,279),(1321,-343)]:
        z=terrain_height(x,y)
        m.beam((x,y,z-8),(x,y,z+126),4.5,4.5,TIMBER,6)
        for j in range(6):
            m.box((x,y-4.8,z+11+j*20),(9.9,2.5,3.),BRASS)
    # Extend the banks beyond the simulation rectangle under the four camera frusta.
    perimeter=[]
    for ix in range(194): perimeter.append((-1930+ix*20,-1290))
    for iy in range(1,130): perimeter.append((1930,-1290+20*iy))
    for ix in reversed(range(193)): perimeter.append((-1930+ix*20,1290))
    for iy in reversed(range(1,129)): perimeter.append((-1930,-1290+20*iy))
    for i,(x,y) in enumerate(perimeter):
        xx,yy=perimeter[(i+1)%len(perimeter)]
        a,b=terrain_height(x,y),terrain_height(xx,yy)
        r=.91+.06*math.sin(x*.005+y*.009)
        m.face(((x,y,a),(xx,yy,b),(xx,yy,b-48),(x,y,a-48)),tint(SHALE,r),(x+xx,y+yy,0))
        m.face(((x,y,a-48),(xx,yy,b-48),(xx,yy,-396),(x,y,-396)),tint(SLATE,r),(x+xx,y+yy,0))
    m.box((0,0,-467),(88000,88000,142),(.165,.213,.211))
    return m

def spawn_static(name,mesh,position,tag,scale=None,yaw=0):
    a=ACTORS.spawn_actor_from_class(ue.StaticMeshActor,V(*position),ue.Rotator(yaw=yaw))
    a.set_actor_label(name);a.set_actor_location(V(*position),False,False)
    a.set_actor_rotation(ue.Rotator(yaw=yaw),False)
    a.set_editor_property("tags",[tag])
    comp=a.static_mesh_component
    comp.set_mobility(ue.ComponentMobility.MOVABLE if tag=="WatershedGate" else ue.ComponentMobility.STATIC)
    assert comp.set_static_mesh(mesh)
    comp.set_collision_profile_name("BlockAll")
    comp.set_collision_enabled(ue.CollisionEnabled.QUERY_ONLY)
    if scale: a.set_actor_scale3d(V(*scale))
    return a

def atmosphere():
    def sun(label,rot,intensity,col,shadow):
        a=ACTORS.spawn_actor_from_class(ue.DirectionalLight,V(0,0,2000))
        a.set_actor_label(label)
        comp=a.light_component
        comp.set_editor_property("mobility",ue.ComponentMobility.MOVABLE)
        a.set_actor_rotation(rot,False)
        comp.set_editor_property("light_color",ue.Color(*col,255))
        comp.set_editor_property("intensity",intensity)
        comp.set_editor_property("light_source_angle",2.9)
        comp.set_editor_property("cast_shadows",shadow)
    sun("Reach | late afternoon",ue.Rotator(pitch=-47,yaw=64),4.3,(255,235,203),True)
    sun("Reach | open-sky fill",ue.Rotator(pitch=-37,yaw=-120),1.85,(211,233,255),False)
    sky=ACTORS.spawn_actor_from_class(ue.SkyLight,V(0,0,1800))
    sky.set_actor_label("Reach | valley skylight")
    c=sky.light_component
    c.set_editor_property("mobility",ue.ComponentMobility.MOVABLE)
    c.set_editor_property("source_type",ue.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
    c.set_editor_property("cubemap",ue.load_asset("/Engine/MapTemplates/Sky/DaylightAmbientCubemap"))
    c.set_editor_property("intensity",1.70);c.recapture_sky()
    p=ACTORS.spawn_actor_from_class(ue.PostProcessVolume,V(0,0,1800))
    p.set_actor_label("Reach | daylight")
    p.set_editor_property("unbound",True)
    st=p.get_editor_property("settings")
    st.set_editor_property("override_auto_exposure_min_brightness",True);st.set_editor_property("auto_exposure_min_brightness",1.)
    st.set_editor_property("override_auto_exposure_max_brightness",True);st.set_editor_property("auto_exposure_max_brightness",1.)
    p.set_editor_property("settings",st)

def build(replace=False):
    if ASSETS.does_asset_exist(MAP) and not replace: raise RuntimeError("Pass replace=True to regenerate this map.")
    water=water_material()
    terrain=bed()
    gate=gate_asset()
    rock=rock_asset()
    world=ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    world.get_world_settings().set_editor_property("default_game_mode",ue.DreamWatershedGameMode.static_class())
    spawn_static("Reach | surveyed bedrock",terrain,(0,0,0),"WatershedBed")
    spawn_static("Reach | timber sluice",gate,(300.,-10.,131.),"WatershedGate")
    for i,(x,y,sx,sy,sz,angle) in enumerate([(-1157,-358,.84,.94,.71,26),(-843,-332,.72,.70,.71,-21),
                                    (-532,-180,1.05,.87,.90,15),(670,-134,1.64,.81,.66,-15),(1190,22,.92,1.3,.62,34)]):
        spawn_static("Reach | surveyed outcrop "+str(i+1),rock,(x,y,terrain_height(x,y)-9),"WatershedBed",(sx,sy,sz),angle)
    vegetation().place("Reach | black spruce, tamaracks and sedges")
    banks().place("Reach | gravel bars and schist benches")
    landscape_frame().place("Reach | spring casings and survey stakes")
    ctl_station().place("Reach | sluice gantry and water gauges")
    atmosphere()
    river=ACTORS.spawn_actor_from_class(ue.DreamWatershed,V())
    river.set_actor_label("Reach | Shallow-water catchment")
    river.set_actor_location(V(),False,False)
    river.set_editor_property("cell_size",20.)
    river.set_editor_property("displacement_bounds",1200)
    river.set_editor_property("surface_material",water)
    river.set_editor_property("terrain_material",terrain_material())
    river.set_editor_property("grid_size",ue.IntPoint(192,128))
    river.set_editor_property("pipeline_file","plugin:Watershed.dcomp")
    for label,tag,eye,target,fov,primary in [
        ("Rock cascade","ReachCascade",(-275,-1550,853),(-880,-240,226),44,False),
        ("Sluice and saddle","ReachGate",(1350,-1280,882),(299,17,146),47,False),
        ("Alluvial pool","ReachFloodplain",(1760,-1195,667),(987,23,12),48,False),
        ("Forks of Stonewater","ReachOverview",(2690,-3720,2890),(-120,-15,125),53,True)]:
        cam=camera("Reach | "+label,eye,target,fov,primary)
        cam.set_editor_property("tags",[tag])
    assert river.reset_pipeline(),river.get_editor_property("last_error")
    # Build the opening scene from the solver itself so the camera starts on an established river.
    river.set_editor_property("run_simulation",False)
    for batch in range(270):
        assert river.advance_simulation(8./60.),river.get_editor_property("last_error")
        if batch%12==11: assert len(river.inspect_integers("TileCount"))==1
    assert river.bake_initial_water(),river.get_editor_property("river_message")
    river.set_editor_property("run_simulation",True)
    assert ue.EditorLoadingAndSavingUtils.save_map(world,MAP)
    return river
