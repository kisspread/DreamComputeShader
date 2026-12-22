"""Build the River Market's character kit and example map in an Unreal editor.

The map is a copy of L_MedievalTown. Running build() a second time preserves the
saved market. Use build(replace=True) to regenerate its authored additions.
"""
import math
import sys
from pathlib import Path

import unreal as ue

_plugin_dir = Path(ue.Paths.convert_relative_path_to_full(ue.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts" / "Build"))
from BuildMedievalTown import Mesh, PALETTE, BASE, ACTORS, EDITOR, ASSETS, V, TAU, camera, tint

MAP = BASE + "/L_RiverMarket"
SOURCE = BASE + "/L_MedievalTown"
FOLDER = BASE + "/RiverMarket"

WOOL = (.063,.36,.335)
OCHRE = (.855,.47,.106)
LINEN = (.83,.74,.53)
SKIN = (.61,.39,.245)
DARK_SKIN = (.39,.206,.126)
WINE = (.47,.087,.116)
LEATHER = (.153,.081,.039)
OAK = (.35,.183,.075)
BRASS = (.90,.60,.16)
IRON = (.054,.065,.065)


def loft(m, layers, color, sides=8):
    """Elliptical profiles described as (center-x, center-y, z, radius-x, radius-y)."""
    rings = [
        [(x+rx*math.cos(TAU*i/sides), y+ry*math.sin(TAU*i/sides), z) for i in range(sides)]
        for x,y,z,rx,ry in layers
    ]
    m.face(rings[0],color,(0,0,-1))
    m.face(rings[-1],color,(0,0,1))
    for k,(lower,upper) in enumerate(zip(rings,rings[1:])):
        for i in range(sides):
            j=(i+1)%sides
            theta=TAU*(i+.5)/sides
            m.face((lower[i],lower[j],upper[j],upper[i]),tint(color,.95+.03*((i+2*k)%4)),
                   (math.cos(theta), math.sin(theta),0))


def oval(m, x, y, z, rx, ry, rz, color, sides=8):
    loft(m,[(x,y,z-rz,.22*rx,.22*ry),(x,y,z-.42*rz,.92*rx,.92*ry),
            (x,y,z+.32*rz,rx,ry),(x,y,z+rz,.36*rx,.36*ry)],color,sides)


def person(porter):
    m=Mesh()
    skin=DARK_SKIN if porter else SKIN
    fabric=OCHRE if porter else WOOL
    for side in (-1,1):
        dy=side*9
        shift=side*2.8
        m.beam((shift,dy,13),(0,dy,61),5.2,7.5,(.231,.201,.148) if porter else (.24,.163,.131))
        loft(m,[(shift+3.5,dy,.6,11,5.4),(shift+4,dy,4.0,11,5.9),
                (shift,dy,10,7,6.2),(shift,dy,19.7,5.7,5.6)],LEATHER)
        m.beam((shift,dy,16),(shift,dy,19.5),6.5,6.7,tint(LEATHER,1.5))
    if porter:
        loft(m,[(-1,0,53,16,19),(-1,0,72,12.6,16),(0,0,90,12,15),
                (0,0,110,15.5,23),(1,0,124,11,19)],fabric)
        loft(m,[(-1,0,80,13.4,17),(0,0,85,13.6,17)],LEATHER)
        m.box((13,0,82.6),(1.8,6,4),BRASS)
        # Fastened diagonal baldric over the tunic.
        m.beam((11,16,120),(13,-12,82),2.0,1.7,LEATHER,5)
    else:
        loft(m,[(-2,0,22,18.3,24.2),(-1,0,39,17,23),(-1,0,74.5,12.4,15.5),
                (0,0,89,12,15),(1,0,109,15,21),(1,0,119,10.5,17.5)],fabric)
        # The apron follows the front hem and folds around the waist.
        m.face([(15,-12,28),(17,0,26),(15,12,28),(11.8,8.8,80),(11.8,-8.8,80)],LINEN,(1,0,0))
        loft(m,[(0,0,78,13.4,16.2),(0,0,83,13.5,16.3)],LEATHER)
    for side in (-1,1):
        shoulder=(0,side*18.2,116)
        elbow=(2.5,side*23.0,97)
        hand=(10 if porter else 6.3,side*22,85 if porter else 78)
        m.beam(shoulder,elbow,9.2,6.2,fabric,7)
        m.beam(elbow,hand,5.7,4.3,LINEN,7)
        oval(m,hand[0]+.8,hand[1],hand[2]-2,4,3.8,5.2,skin,7)
    m.beam((1,0,116),(3,0,130),7.4,7.4,skin)
    oval(m,3,0,139,10,10,14,skin)
    for y in (-1,1):
        m.box((12.1,4*y,141.3),(1.7,2.3,1.9),(.101,.064,.040))
    m.beam((12,0,137),(15.6,0,136.4),2.6,1.8,skin,5)
    if porter:
        loft(m,[(2,0,144.5,11.1,11),(0,0,149.3,11.9,11.5),
                (-2,0,151.0,8.4,9)],(.107,.060,.032))
        loft(m,[(1,0,147.5,21,19),(1,0,150.0,22.1,20.0),
                (2,0,152.6,12.8,11.2),(0,0,158,11.4,10.6),(-2,0,162.3,6.8,7.0)],(.774,.577,.266),12)
        loft(m,[(1.8,0,152.1,13,11.8),(1.2,0,154.3,12.6,11.7)],WINE,12)
        # A small reinforced porter pack is visible from the overhead camera.
        m.box((-14.2,0,98),(11.8,26.5,27),(.499,.340,.157))
        for z in (89,99,109): m.box((-20.5,0,z),(2,27,2.1),OAK)
        for y in (-10.5,10.5): m.box((-20.4,y,98),(2.5,2.1,27.6),LEATHER)
    else:
        loft(m,[(0,0,111,14.5,21.0),(0,0,119,13.4,17.4),(1.5,0,130,8.7,9.5)],WINE)
        # Hood opening remains clear of the face.
        loft(m,[(-3.2,0,135.5,9.4,12.2),(-2.2,0,146,13.5,13.2),
                (-2.8,0,153,12.8,12),(-6.8,0,157,8.8,8),
                (-13,0,154.5,3.3,3.1)],WINE)
        m.beam((12,-12.7,115),(12,12,91),1.7,1.6,LEATHER,6)
        m.box((0,19.3,84.7),(13.1,7.0,13),(.454,.262,.109))
        m.box((0,23.2,87),(12.4,1.6,5),LEATHER)
    return m


def selection_mesh():
    m=Mesh()
    color=(1,.77,.21,.7)
    for i in range(32):
        if i%8==7: continue
        a,b=TAU*i/32,TAU*(i+1)/32
        def pt(t,r):
            return (r*math.cos(t),r*math.sin(t),3.5)
        m.face([pt(a,39),pt(a,47),pt(b,47),pt(b,39)],color,(0,0,1))
    m.face([(49,-7,3.5),(63,0,3.5),(49,7,3.5)],color,(0,0,1))
    return m


def asset(mesh,name,replace):
    path=FOLDER+"/SM_"+name
    if ASSETS.does_asset_exist(path):
        result=ue.load_asset(path)
        if not replace: return result
        _,ok=ue.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(mesh.dynamic(),result,
            ue.GeometryScriptCopyMeshToAssetOptions(),ue.GeometryScriptMeshWriteLOD())
        assert ok==ue.GeometryScriptOutcomePins.SUCCESS,path
    else:
        options=ue.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.set_editor_property("enable_collision",False)
        options.set_editor_property("enable_recompute_tangents",True)
        result,_=ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh.dynamic(),path,options)
        assert result,path
    result.set_material(0,PALETTE)
    assert ASSETS.save_loaded_asset(result,False)
    return result


def build_kit(replace=False):
    return {slot:asset(model,name,replace) for slot,model,name in [
        ("WorkerMesh",person(False),"Herbalist"),("PorterMesh",person(True),"MillPorter"),
        ("SelectionMesh",selection_mesh(),"SelectionBrass")]}

def market_stall(is_west):
    m=Mesh()
    timber=(.286,.142,.058)
    stripe=WINE if is_west else WOOL
    # Posts and a cantilevered canopy slope toward the street-facing display.
    m.box((0,0,5),(247,153,10),timber)
    for x in (-108,108):
        for y in (-55,59):
            high=202 if y<0 else 239
            m.beam((x,y,-38),(x,y,high+9),5.7,4.7,timber,8)
        m.beam((x,-69,201),(x,77,246),5.5,5.5,LEATHER)
        m.beam((x,-51,157),(x,-15,209),3.6,3.4,OAK)
    m.beam((-113,-69,202),(113,-69,202),4.4,4.4,timber)
    m.beam((-113,75,246),(116,75,246),4.4,4.4,timber)
    for i in range(9):
        x0=-126+i*28
        x1=x0+28
        color=stripe if i%2==0 else LINEN
        profile=[(-76,203),(-22,215),(26,228),(80,247)]
        for (y,z),(yb,zb) in zip(profile,profile[1:]):
            m.face([(x0,y,z),(x1,y,z),(x1,yb,zb),(x0,yb,zb)],color,(0,0,1))
            m.face([(x0,y,z-1),(x0,yb,zb-1),(x1,yb,zb-1),(x1,y,z-1)],tint(color,.77),(0,0,-1))
        m.face([(x0,-76,203),(x1,-76,203),(x1-1,-76,192),(x0+14,-76,184),(x0+1,-76,192)],
               tint(color,.94),(0,-1,0))
    for x in (-90,90):
        for y in (-53,15): m.box((x,y,35),(7,7,63),timber)
    m.box((0,-20,68),(221,83,7.5),tint(OAK,1.15))
    for i in range(10): m.box((-94+i*21,-63,42),(20,2.8,47),tint(timber,.90+.07*(i%3)))
    m.box((0,-66,60),(220,3,7),OAK)
    for x in (-64,-3,59):
        m.box((x,-27,77),(46,44,11),tint(timber,1.27))
        for side in (-1,1): m.box((x,-27+side*22,86),(47,2.4,13),OAK)
        for j in range(3):
            for k in range(3):
                xx=x-13+13*j; yy=-41+k*12+(j%2)*2
                if is_west:
                    oval(m,xx,yy,88,5.6,5.2,5.3,(.725,.163+.035*k,.062),6)
                    m.beam((xx,yy,91),(xx+3,yy,95),.9,.65,(.13,.26,.07),4)
                else:
                    oval(m,xx,yy,91,5.8,6.3,8.7,(.19,.42+.028*k,.12),6)
    # Coopered keg on one side, two produce baskets on the other.
    for x,y,z,base in [(-142,40,0,24),(-153,-19,0,17),(145,32,0,21)]:
        h=base*2.25
        loft(m,[(x,y,z,base*.78,base*.78),(x,y,z+h*.48,base,base),
                (x,y,z+h,base*.76,base*.76)],OAK,10)
        for fraction in (.18,.76):
            loft(m,[(x,y,z+h*fraction,base*.93,base*.93),(x,y,z+h*fraction+3.8,base*.95,base*.95)],IRON,10)
    # High merchant standard stays readable above the bales and crowd.
    m.beam((112,59,224),(112,59,303),2.7,2.2,OAK)
    m.beam((111,59,294),(156,59,294),2.2,2.2,OAK,6)
    for sign in (-1,1):
        y=59+sign*.5
        m.face([(115,y,293),(154,y,293),(154,y,252),(134,y,242),(115,y,254)],stripe,(0,sign,0))
        m.face([(125,y+sign,270),(134,y+sign,284),(144,y+sign,270),(134,y+sign,258)],BRASS,(0,sign,0))
    return m


def stream(town,name):
    values=list(town.inspect_floats(name))
    return [values[i:i+16] for i in range(0,len(values),16) if values[i+3]>.5]


def place_market(town, xy, direction, west, houses, roads, trees):
    # Find a verge clear of grown houses, traffic and canopies. Markets remain anchored
    # to the same market-node coordinates even when source-map vegetation is revised.
    tx,ty=direction
    length=math.hypot(tx,ty); tx,ty=tx/length,ty/length
    def clearance(x,y):
        margins=[]
        for a in houses+roads:
            yaw=a[7]; c,s=math.cos(yaw),math.sin(yaw); dx=x-a[0]; dy=y-a[1]
            px=abs(c*dx+s*dy)-a[4]/2; py=abs(-s*dx+c*dy)-a[5]/2
            margins.append(math.hypot(max(px,0),max(py,0))+min(max(px,py),0))
        for a in trees:
            if a[3]==9: margins.append(math.hypot(x-a[0],y-a[1])-a[4]*.4)
        return min(margins,default=600)
    choices=[]
    for side in (-1,1):
        for across in (235,320,410,500):
            for along in (0,-125,125,-250,250,-375,375):
                dx=tx*along-side*ty*across; dy=ty*along+side*tx*across
                x,y=xy[0]+dx,xy[1]+dy
                if town.is_river(ue.Vector2D(x,y)): continue
                yaw=math.atan2(ty,tx)+(0 if side>0 else math.pi)
                c,s=math.cos(yaw),math.sin(yaw)
                corners=[(x+c*lx-s*ly,y+s*lx+c*ly) for lx in (-165,0,165) for ly in (-82,0,82)]
                free=min(clearance(*p) for p in corners)
                heights=[town.terrain_height(ue.Vector2D(*p)) for p in corners]
                score=min(free,50)*4-abs(along)*.14-across*.15-(max(heights)-min(heights))*.30
                choices.append((score,x,y,math.degrees(yaw),max(heights)))
    _,x,y,yaw,z=max(choices)
    actor=market_stall(west).place("Market | West dye & orchard" if west else "Market | East herb co-op")
    actor.set_actor_location(V(x,y,z),False,False)
    actor.set_actor_rotation(ue.Rotator(yaw=yaw),False)
    return (x,y,z)


def prepare_map(replace):
    levels=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    # Save As keeps the source map and all its brush edits intact.
    if ASSETS.does_asset_exist(MAP) and not replace: raise RuntimeError("L_RiverMarket already exists; use replace=True to regenerate it.")
    assert levels.load_level(SOURCE)
    source=EDITOR.get_editor_world()
    assert ue.EditorLoadingAndSavingUtils.save_map(source,MAP)
    assert levels.load_level(MAP)
    return levels,EDITOR.get_editor_world()


def build(replace=False):
    slots=build_kit()
    levels,world=prepare_map(replace)
    actors=list(ACTORS.get_all_level_actors())
    town=next(a for a in actors if isinstance(a,ue.DreamMedievalTown))
    assert town.install_market_layout(),town.get_editor_property("last_error")
    assert town.reset_pipeline(),town.get_editor_property("last_error")
    for a in actors:
        if isinstance(a,ue.CameraActor):
            a.set_editor_property("auto_activate_for_player",ue.AutoReceiveInput.DISABLED)
        if isinstance(a,ue.DirectionalLight):
            a.light_component.set_mobility(ue.ComponentMobility.MOVABLE)
    world.get_world_settings().set_editor_property("default_game_mode",ue.DreamMarketGameMode.static_class())
    traffic=ACTORS.spawn_actor_from_class(ue.DreamTownTraffic,V())
    traffic.set_actor_label("River Market | GPU villagers")
    traffic.set_actor_location(V(),False,False)
    traffic.set_editor_property("town",town)
    traffic.set_editor_property("pipeline_file","plugin:Villagers.dcomp")
    traffic.set_editor_property("mesh_slots",slots)
    traffic.set_editor_property("local_bounds_extent",V(4800,4800,2200))
    houses=stream(town,"HouseSites"); roads=stream(town,"RoadSites"); trees=stream(town,"PlantSites")
    for site,axis,west in [((-730,-495),(1,-.08),True),((2110,-285),(1,.20),False)]:
        place_market(town,site,axis,west,houses,roads,trees)
    camera("Market | Crossing watch",(1360,-2760,1710),(580,-250,200),48)
    camera("Market | Packhorse lane",(-640,1750,900),(1030,1050,175),54)
    camera("Market | At the quay",(1040,-1050,490),(530,-475,182),49)
    camera("Market | River overview",(1710,-3820,2990),(535,320,155),55,True)
    assert levels.save_current_level()
    return traffic
