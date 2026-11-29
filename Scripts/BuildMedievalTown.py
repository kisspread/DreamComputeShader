"""Build the authored modular mesh kit and the editable medieval valley in the UE editor.

Run build() in a fresh editor. To intentionally replace the demo map run build(replace_map=True).
The terrain queries the same actor used by the brushes and the structural solver.
"""
import math
import random

import unreal as ue

BASE = "/DreamComputeShader/Examples/PipelineLab"
FOLDER = BASE + "/MedievalTown"
MAP = BASE + "/L_MedievalTown"
PALETTE = ue.load_asset(BASE + "/M_GardenPalette")
ASSETS = ue.EditorAssetLibrary
ACTORS = ue.get_editor_subsystem(ue.EditorActorSubsystem)
EDITOR = ue.get_editor_subsystem(ue.UnrealEditorSubsystem)
V = ue.Vector
TAU = 2.0 * math.pi

LIME = (.73, .58, .39)
OAK = (.205, .111, .055)
BARK = (.119, .064, .028)
SLATE = (.154, .217, .245)
CLAY = (.588, .205, .102)
IRON = (.063, .074, .071)
MORTAR = (.390, .349, .264)
PEBBLE = (.474, .422, .316)
GLASS = (.095, .194, .193)


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def mul(a, s):
    return tuple(x * s for x in a)


def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0])


def unit(v):
    return mul(v, 1.0 / max(math.sqrt(dot(v, v)), 0.000001))


def tint(c, t):
    return (c[0]*t, c[1]*t, c[2]*t, c[3] if len(c) > 3 else 0)


class Mesh:
    def __init__(self):
        self.vertices, self.normals, self.colors, self.faces = [], [], [], []

    def face(self, pts, color, outward):
        pts = list(pts)
        n = cross(sub(pts[1], pts[0]), sub(pts[2], pts[0]))
        if dot(n, n) < 1e-12:
            return
        if dot(n, outward) < 0:
            pts.reverse()
            n = mul(n, -1)
        first = len(self.vertices)
        self.vertices.extend(pts)
        self.colors.extend([tint(color, 1)] * len(pts))
        self.normals.extend([unit(n)] * len(pts))
        self.faces.extend((first, first+i+1, first+i) for i in range(1, len(pts)-1))

    def box(self, center, size, color):
        x, y, z = center
        a, b, c = mul(size, .5)
        ring = [(x-a,y-b), (x+a,y-b), (x+a,y+b), (x-a,y+b)]
        self.rings(ring, [(z-c,1), (z+c,1)], color)

    def rings(self, xy, profile, color):
        xc, yc = (sum(p[k] for p in xy)/len(xy) for k in (0,1))
        slices = [[(xc+(x-xc)*s, yc+(y-yc)*s, z) for x,y in xy] for z,s in profile]
        self.face(slices[0],color,(0,0,-1))
        self.face(slices[-1],color,(0,0,1))
        for lo, hi in zip(slices, slices[1:]):
            for i in range(len(xy)):
                j = (i+1) % len(xy)
                self.face((lo[i],lo[j],hi[j],hi[i]),color,
                          (lo[i][0]+lo[j][0]-2*xc,lo[i][1]+lo[j][1]-2*yc,0))

    def beam(self, a, b, r0, r1, color, sides=7):
        axis = unit(sub(b, a))
        u = unit(cross(axis, (0,0,1) if abs(axis[2])<.9 else (1,0,0)))
        v = cross(axis, u)
        radial = [add(mul(u, math.cos(TAU*i/sides)), mul(v, math.sin(TAU*i/sides))) for i in range(sides)]
        lo, hi = [add(a,mul(d,r0)) for d in radial], [add(b,mul(d,r1)) for d in radial]
        self.face(lo,color,mul(axis,-1))
        self.face(hi,color,axis)
        for i,d in enumerate(radial):
            j=(i+1)%sides
            self.face((lo[i],lo[j],hi[j],hi[i]),tint(color, .93+.04*(i%4)), d)

    def dynamic(self):
        buf=ue.GeometryScriptSimpleMeshBuffers()
        for name, values in (("vertices",[V(*p) for p in self.vertices]),
                             ("triangles",[ue.IntVector(*t) for t in self.faces]),
                             ("normals",[V(*n) for n in self.normals]),
                             ("vertex_colors",[ue.LinearColor(*c) for c in self.colors]),
                             ("uv0",[ue.Vector2D(p[0]*.01,p[1]*.01) for p in self.vertices])):
            buf.set_editor_property(name, values)
        mesh=ue.DynamicMesh()
        mesh.append_buffers_to_mesh(buf)
        return mesh

    def save(self, name, material=PALETTE, rebuild=False):
        path=FOLDER+"/SM_"+name
        if ASSETS.does_asset_exist(path):
            existing=ue.load_asset(path)
            if rebuild:
                _,outcome=ue.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
                    self.dynamic(),existing,ue.GeometryScriptCopyMeshToAssetOptions(),ue.GeometryScriptMeshWriteLOD())
                if outcome!=ue.GeometryScriptOutcomePins.SUCCESS:
                    raise RuntimeError(f"Mesh update failed for {path}: {outcome}")
                existing.set_material(0,material)
                assert ASSETS.save_loaded_asset(existing,False)
            return existing
        options=ue.GeometryScriptCreateNewStaticMeshAssetOptions()
        options.set_editor_property("enable_collision",False)
        options.set_editor_property("enable_recompute_tangents",True)
        result,outcome=ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(self.dynamic(),path,options)
        if not result:
            raise RuntimeError(f"Mesh build failed for {path}: {outcome}")
        result.set_material(0,material)
        assert ASSETS.save_loaded_asset(result,False)
        return result

    def place(self, name, mat=PALETTE):
        a=ACTORS.spawn_actor_from_class(ue.DynamicMeshActor,V())
        a.set_actor_label(name)
        c=a.get_dynamic_mesh_component()
        c.set_dynamic_mesh(self.dynamic())
        c.set_collision_enabled(ue.CollisionEnabled.NO_COLLISION)
        c.set_material(0,mat)
        return a


def cornered_rect(x, y, width, depth, bevel):
    a,b=width/2,depth/2
    return [(x-a+bevel,y-b),(x+a-bevel,y-b),(x+a,y-b+bevel),(x+a,y+b-bevel),
            (x+a-bevel,y+b),(x-a+bevel,y+b),(x-a,y+b-bevel),(x-a,y-b+bevel)]


def masonry(foundation):
    m=Mesh()
    color=(.381,.379,.332) if foundation else (.487,.443,.348)
    outline=cornered_rect(0,0,100,100,5 if foundation else 8)
    m.rings(outline,[(-50,.93),(-44,1),(38,1),(49,.93)],color)
    r=random.Random(71)
    for i in range(17):
        x,y=r.uniform(-39,39),r.uniform(-39,39)
        size=r.uniform(1.2,5)
        m.face([(x,y,49.04),(x+size,y+.2,49.04),(x+size*.9,y+size*.3,49.04),
                (x-.6,y+size*.35,49.04)],tint(color,r.uniform(.85,1.13)),(0,0,1))
    return m




def walls(timber=False):
    m=Mesh()
    if timber:
        m.rings(cornered_rect(0,0,100,100,2),[(-50,.97),(-47,1),(46,1),(50,.96)],OAK)
        for h,x,w in [(-29,-13,66),(16,8,72),(24,-11,26)]:
            m.face([(x-w/2,-50.04,h),(x+w/2,-50.04,h+.8),(x+w/3,-50.04,h+1.8)],
                   tint(OAK,.70),(0,-1,0))
    else:
        m.box((0,0,0),(100,100,100),LIME)
        # Render residue at the foot of the limewashed facade.
        for y,direction in [(-50.04,-1),(50.04,1)]:
            m.face([(-50,y,-49.98),(50,y,-49.98),(50,y,-45),(26,y,-43),
                    (8,y,-45),(-15,y,-41),(-50,y,-44)],tint(LIME,.84),(0,direction,0))
    return m


def roof(base):
    m=Mesh()
    xlim=48
    for end in (-xlim,xlim):
        m.face([(end,-47,-49),(end,47,-49),(end,0,47)],tint(LIME,1.04),(end,0,0))
        for yy in (-22,0,22):
            high=44-abs(yy)*2
            m.face([(end*1.002,yy-1.1,-49),(end*1.002,yy+1.1,-49),(end*1.002,yy+1.1,high),
                    (end*1.002,yy-1.1,high)],tint(OAK,.86),(end,0,0))
    rng=random.Random(428)
    for s in (-1,1):
        def point(x,dist,offset=0):
            return (x,s*dist,46-1.88*dist+offset)
        m.face([point(-50,0),point(50,0),point(50,50),point(-50,50)],tint(base,.68),(0,s,.5))
        m.face([point(-50,50,-3.5),point(50,50,-3.5),point(50,50),point(-50,50)],OAK,(0,s,0))
        # Offset the joints between courses. Tile lips cast their own short shadows.
        for row in range(7):
            top,bottom=row*50/7,(row+1)*50/7-.10
            offset=.5*(row%2)
            for col in range(-1,13):
                a=max(-50,-50+(col+offset)*100/12)+.09
                b=min(50,-50+(col+1+offset)*100/12)-.09
                if b-a<.4:
                    continue
                tone=tint(base,rng.uniform(.87,1.13))
                h=rng.uniform(.20,.67)
                m.face([point(a,top,.15),point(b,top,.15),point(b,bottom,1.2+h),
                        point(a+.1,bottom,1.2+h)],tone,(0,s,.5))
                m.face([point(a,bottom,.01),point(b,bottom,.01),point(b,bottom,1.2+h),
                        point(a,bottom,1.2+h)],tint(tone,.74),(0,s,0))
    m.beam((-50,0,47),(50,0,47),3,3,tint(base,1.13),7)
    return m


def facade(door):
    m=Mesh()
    def front(x,z,w,h,d,c,y):
        m.box((x,y,z),(w,d,h),c)
    if door:
        outline=[(-43,-50),(43,-50),(43,14),(38,30),(25,40),(0,49),(-25,40),(-38,30),(-43,14)]
        m.face([(x,-19,z) for x,z in outline],BARK,(0,-1,0))
        m.face([(x,30,z) for x,z in outline],BARK,(0,1,0))
        for i,(x,z) in enumerate(outline):
            xx,zz=outline[(i+1)%len(outline)]
            m.face([(x,-19,z),(xx,-19,zz),(xx,30,zz),(x,30,z)],MORTAR,(x+xx,0,z+zz))
        r=random.Random(922)
        for i in range(7):
            x=-28.5+i*9.5
            height=78-abs(x)*.43
            front(x,-47+height/2,8.9,height,3.3,tint(OAK,r.uniform(.84,1.10)),-21)
        for z in (-27,4):
            front(0,z,61,3.4,5,IRON,-25)
            front(-24,z,10,6,7,IRON,-26)
        for s in (-1,1):
            for k in range(4):
                front(s*40,-40+k*15,13,14.3,62,tint(MORTAR,1+.05*(k%2)),0)
        for i in range(8):
            a,b=i*math.pi/8,(i+1)*math.pi/8-.025
            def arc(t,rad,y):
                return (rad*math.cos(t),y,12+rad*.77*math.sin(t))
            pts=[arc(a,35,-34),arc(b,35,-34),arc(b,50,-34),arc(a,50,-34)]
            m.face(pts,tint(MORTAR,1+.05*(i%3)),(0,-1,0))
            m.face([pts[2],pts[3],arc(a,50,30),arc(b,50,30)],MORTAR,(math.cos((a+b)/2),0,math.sin((a+b)/2)))
        front(23,-8,4,6,5,(.519,.350,.145),-29)
    else:
        front(0,0,69,93,63,BARK,12)
        front(0,2,54,72,3,GLASS,-21)
        for i in range(-2,3):
            a=max(-26,i*20-34); b=min(26,i*20+34)
            if b>a:
                for sign in (-1,1):
                    m.beam((a,-24,sign*(a-i*20)+2),(b,-24,sign*(b-i*20)+2),.85,.85,
                           (.410,.439,.334),4)
        for x in (-30,0,30):
            front(x,2,3.6,82,6,OAK,-26)
        for z in (-45,0,43):
            front(0,z,68,3.6,6,OAK,-26)
        for s in (-1,1):
            front(s*41,0,14,81,11,(.216,.304,.234),-15)
            for z in (-30,26):
                front(s*41,z,15,3.4,3,IRON,-22)
        front(0,-48,99,4,99,tint(MORTAR,1.04),0)
    return m

def surfacing(kind):
    m=Mesh()
    if kind=="earth":
        # A continuous cross-section with two depressed ruts. The ragged shoulders taper into the grass.
        bands=[(-1,-36,(.259,.325,.134),.1),(-.925,3,(.334,.312,.134),.1),
               (-.81,35,(.261,.181,.086),.23),(-.61,46,(.289,.193,.083),.3),
               (-.53,42,(.162,.102,.052),.84),(-.45,43,(.187,.123,.063),.71),
               (-.34,48,(.339,.232,.115),.25),(0,50,(.379,.287,.136),.17),
               (.32,48,(.323,.219,.107),.36),(.44,43,(.167,.108,.055),.79),
               (.56,42,(.146,.095,.049),.91),(.64,46,(.296,.202,.092),.32),
               (.81,34,(.276,.194,.086),.27),(.925,3,(.335,.316,.138),.11),(1,-36,(.257,.317,.132),.1)]
        n=len(bands)
        for i in range(17):
            u=i/16
            for j,(b,z,c,wet) in enumerate(bands):
                side=1 if b>0 else -1
                # At both ends the width and wheel positions meet those of the adjacent strip.
                wave=math.sin(math.pi*u)*(1.7*math.sin(13*u+side)+1.15*math.sin(24*u-3*side))
                y=50*b+wave*(.36+2*abs(b)**4)
                m.vertices.append((-51+102*u,y,z))
                m.normals.append(unit((0,side*.70 if abs(b)>.81 else 0,1)))
                m.colors.append((*mul(c,.965+.035*math.cos(TAU*u*2+b*5)),wet))
                k=i*n+j
                if i and j:
                    m.faces.extend([(k-n-1,k-n,k),(k-n-1,k,k-1)])
        for j in (0,n-1):
            for i in range(16):
                p,q=m.vertices[i*n+j],m.vertices[(i+1)*n+j]
                m.face([p,q,(q[0],q[1],-50),(p[0],p[1],-50)],(.260,.195,.121),(0,bands[j][0],0))
        for i,side in [(0,-1),(16,1)]:
            for j in range(n-1):
                p,q=m.vertices[i*n+j],m.vertices[i*n+j+1]
                m.face([p,q,(q[0],q[1],-50),(p[0],p[1],-50)],(.279,.202,.116),(side,0,0))
    elif kind=="wood":
        m.box((0,0,-5),(100,100,90),BARK)
        for i in range(7):
            x=-50+(i+.5)*100/7
            m.box((x,0,43.2),(100/7-.55,100,13.6),tint(OAK,.96+.09*math.sin(i*8)))
            for y in (-43,43):
                m.box((x+3.6,y,49.98),(1.9,2.4,.08),IRON)
    else:
        m.box((0,0,-9),(100,100,82),tint(MORTAR,.79))
        rng=random.Random(72)
        for row in range(7):
            for col in range(-1,6):
                a=max(-50,(-2.5+col+.5*(row%2))*20)
                b=min(50,(-1.5+col+.5*(row%2))*20)
                if b-a<2: continue
                mid=(a+b)/2
                y=-50+(row+.5)*100/7
                ring=cornered_rect(mid,y,b-a-.8,100/7-.79,1.7)
                m.rings(ring,[(30,1),(44,1),(47+rng.uniform(0,3),.9)],tint(PEBBLE,rng.uniform(.77,1.17)))
    return m


def lobed_crown(m,center,radii,rng,color):
    sides=9
    lobe=[]
    heading=rng.uniform(0,TAU)
    for k,(z,width) in enumerate([(-.81,.57),(-.46,.94),(.11,1),(.62,.76),(.92,.30)]):
        row=[]
        for i in range(sides):
            angle=heading+(i+.36*(k%2))*TAU/sides
            rad=width*rng.uniform(.89,1.1)
            row.append(add(center,(radii[0]*rad*math.cos(angle),radii[1]*rad*math.sin(angle),
                                   radii[2]*(z+rng.uniform(-.10,.10)))))
        lobe.append(row)
    m.face(lobe[0],tint(color,.75),(0,0,-1))
    m.face(lobe[-1],tint(color,1.13),(0,0,1))
    for k in range(len(lobe)-1):
        for i in range(sides):
            j=(i+1)%sides
            a,b,c,d=lobe[k][i],lobe[k][j],lobe[k+1][j],lobe[k+1][i]
            tone=tint(color,rng.uniform(.90,1.09)*(.91+.049*k))
            m.face([a,b,c],tone,sub(a,center))
            m.face([a,c,d],tint(tone,1.035),sub(d,center))


def tree():
    m,rng=Mesh(),random.Random(119)
    m.beam((0,0,-50),(-1,1,13),4.6,2.9,BARK)
    for i in range(8):
        angle=i*TAU/8+.2
        c=(math.cos(angle)*28,math.sin(angle)*29,12+rng.uniform(-5,12))
        m.beam((-.7,1,-24+i*.8),mul(c,.64),2.7,1.5,tint(BARK,1.26))
        m.beam(mul(c,.64),c,1.5,.72,tint(BARK,1.16))
        color=mix((.115,.242,.112),(.294,.421,.145),rng.random())
        lobed_crown(m,c,(22,19,19),rng,color)
    lobed_crown(m,(2,0,30),(30,28,20),rng,(.226,.378,.148))
    return m


def sprig(kind):
    m,rng=Mesh(),random.Random(219)
    for i in range(14 if kind=="grass" else 7):
        a=i*2.39996
        r=math.sqrt(rng.random())*30
        x,y=r*math.cos(a),r*math.sin(a)
        height=rng.uniform(25,74)
        off=(math.cos(a), math.sin(a))
        if kind=="grass":
            half=rng.uniform(3,7)
            v=(-off[1]*half,off[0]*half,0)
            p=(x,y,-49)
            bent=(x+off[0]*.20*height,y+off[1]*.20*height,-50+height*.62)
            tip=(x+off[0]*.32*height,y+off[1]*.32*height,-50+height)
            pts=[add(p,v),sub(p,v),sub(bent,mul(v,.51)),tip,add(bent,mul(v,.51))]
            tone=mix((.198,.321,.100),(.426,.485,.186),rng.random())
            for direction in (-1,1):
                m.face(pts,tone,(off[0]*direction,off[1]*direction,direction*.1))
        elif kind=="flowers":
            if i==0: height=100
            top=(x+off[0]*7,y+off[1]*7,height-50)
            m.beam((x,y,-50),top,1.3,.95,(.213,.324,.116),5)
            for j in range(5):
                th=j*TAU/5
                ray=(math.cos(th),math.sin(th),0)
                tan=(-ray[1],ray[0],0)
                petal=[top,add(add(top,mul(ray,7)),mul(tan,-4.2)),add(add(top,mul(ray,11)),(0,0,2)),
                       add(add(top,mul(ray,7)),mul(tan,4.2))]
                m.face(petal,(.866,.756,.489) if i%3 else (.739,.415,.431),(0,0,1))
                m.face(petal,(.458,.403,.198),(0,0,-1))
            m.beam(top,add(top,(0,0,2.5)),2.9,2.4,(.829,.522,.100),7)
        else:
            # Broad, three-lobed ivy leaves fan away from the supporting runner.
            center=(x,y*.57,-25+i*7.5)
            m.beam((0,0,-41),center,1.2,.7,(.203,.261,.095),5)
            normal=unit((off[0],off[1],.65))
            tangent=(-off[1],off[0],0)
            up=unit(cross(normal,tangent))
            scale=23+rng.random()*6
            leaf=[]
            for u,v in [(0,-1.04),(-.63,-.18),(-.96,.22),(-.40,.25),(-.49,.66),
                        (0,.39),(.49,.66),(.40,.25),(.96,.22),(.63,-.18)]:
                leaf.append(add(center,add(mul(tangent,u*scale),mul(up,v*scale))))
            mid=add(center,mul(normal,2.8))
            col=mix((.122,.326,.108),(.385,.524,.153),rng.random())
            for j,p in enumerate(leaf):
                tri=[mid,p,leaf[(j+1)%len(leaf)]]
                m.face(tri,tint(col,1.11 if j<4 else .92),normal)
                m.face(tri,tint(col,.78),mul(normal,-1))
    return m


def lantern():
    m=Mesh()
    m.rings(cornered_rect(0,0,32,32,5),[(-50,1),(-47,1),(-44,.72),(-38,.70)],MORTAR)
    m.beam((0,0,-44),(0,0,19),8.5,6.2,OAK,8)
    for z in (-31,3,13): m.box((0,0,z),(15,15,1.8),IRON)
    m.box((0,0,17),(60,15,5),OAK)
    for x in (-23,23):
        m.beam((0,0,3),(x,0,16),2.3,1.8,IRON,6)
        ring=cornered_rect(x,0,30,28,3)
        m.rings(ring,[(18,.65),(20,1),(22,1)],IRON)
        m.rings(ring,[(22,.82),(35,.94)],(.944,.567,.168,.69))
        for dx,dy in [(-11,-9),(11,-9),(11,9),(-11,9)]:
            m.beam((x+dx,dy,22),(x+1.09*dx,dy*1.09,36),1.15,1.12,IRON,4)
        m.rings(ring,[(35,1),(37,1.2),(42,.46),(44,.12)],IRON)
        m.beam((x,0,43),(x,0,47),1.3,.38,tint(OAK,1.4),6)
    return m


def module_kit(rebuild=()):
    materials={"EarthMesh":surface_material(False),"BrickMesh":surface_material(True),
               "StoneMesh":surface_material(True),"PavingMesh":surface_material(True)}
    return {slot: builder().save(name,materials.get(slot,PALETTE),slot in rebuild) for slot,name,builder in [
        ("PlasterMesh","Limewash",walls),("TimberMesh","OakBeam",lambda:walls(True)),
        ("ClayRoofMesh","PantileRoof",lambda:roof(CLAY)),("SlateRoofMesh","SlateRoof",lambda:roof(SLATE)),
        ("WindowMesh","LeadlightShutters",lambda:facade(False)),("DoorMesh","ArchedOakDoor",lambda:facade(True)),
        ("StoneMesh","FoundationStone",lambda:masonry(True)),("BrickMesh","Fieldstone",lambda:masonry(False)),
        ("PavingMesh","Setts",lambda:surfacing("stone")),("EarthMesh","CartTrack",lambda:surfacing("earth")),
        ("PlankMesh","OakDeck",lambda:surfacing("wood")),("VineLeafMesh","IvySpray",lambda:sprig("ivy")),
        ("TreeMesh","ValleyOak",tree),("GrassMesh","MeadowGrass",lambda:sprig("grass")),
        ("FlowerMesh","MeadowFlowers",lambda:sprig("flowers")),("LampMesh","LanternPost",lantern)]}


def surface_material(stone):
    name="M_WeatheredStone" if stone else "M_CartEarth"
    path=FOLDER+"/"+name
    if ASSETS.does_asset_exist(path):
        return ue.load_asset(path)
    m=ue.AssetToolsHelpers.get_asset_tools().create_asset(name,FOLDER,ue.Material,ue.MaterialFactoryNew())
    m.set_editor_property("used_with_instanced_static_meshes",True)
    e=ue.MaterialEditingLibrary
    def node(cls,x,y):
        return e.create_material_expression(m,cls,x,y)
    attr=node(ue.MaterialExpressionVertexColor,-650,100)
    pos=node(ue.MaterialExpressionWorldPosition,-650,290)
    detail=node(ue.MaterialExpressionCustom,-300,100)
    pins=[]
    for k in ["C","P"]:
        pin=ue.CustomInput()
        pin.set_editor_property("input_name",k)
        pins.append(pin)
    detail.set_editor_property("inputs",pins)
    detail.set_editor_property("output_type",ue.CustomMaterialOutputType.CMOT_FLOAT3)
    detail.set_editor_property("description","Mineral inclusions and moss" if stone else "Silt and wet earth")
    detail.set_editor_property("code","""
        float broad = .5+.5*sin(P.x*.021+P.y*.031+sin(P.z*.012+P.y*.019)*2.2);
        float grain = frac(sin(dot(floor(P*0.25),float3(.217,3.91,5.237)))*2714.039);
        float vein = .5+.5*sin(P.z*.15+P.x*.019+P.y*.013+2.4*sin(P.y*.07+P.x*.054));
        float moss = smoothstep(.59,.90,broad)*smoothstep(.39,.88,vein);
        return C*(.86+.15*broad+.07*grain) * lerp(float3(1,1,1),float3(.69,.76,.49),moss*.63);
    """ if stone else """
        float coarse = .5+.5*sin(P.x*.041+P.y*.063+sin(P.x*.018+P.y*.035)*2.8);
        float soil = .5+.5*sin(P.x*.13-P.y*.084+2*cos(P.x*.057+P.y*.072));
        float grit = frac(sin(dot(floor(P.xy*.30),float2(2.71,6.43)))*3572.15);
        return C*(.78+.23*coarse+.12*soil) + step(.93,grit)*(.027+.023*soil)*float3(1,.90,.68);
    """)
    for source,output,key in [(attr,"","C"),(pos,"","P")]:
        assert e.connect_material_expressions(source,output,detail,key)
    e.connect_material_property(detail,"",ue.MaterialProperty.MP_BASE_COLOR)
    if stone:
        rough=node(ue.MaterialExpressionConstant,-160,320)
        rough.set_editor_property("r",.85)
    else:
        rough=node(ue.MaterialExpressionLinearInterpolate,-160,320)
        rough.set_editor_property("const_a",.97)
        rough.set_editor_property("const_b",.35)
        e.connect_material_expressions(attr,"A",rough,"Alpha")
    e.connect_material_property(rough,"",ue.MaterialProperty.MP_ROUGHNESS)
    e.recompile_material(m)
    assert ASSETS.save_loaded_asset(m,False)
    return m


def river_material():
    path=FOLDER+"/M_River"
    if ASSETS.does_asset_exist(path):
        return ue.load_asset(path)
    m=ue.AssetToolsHelpers.get_asset_tools().create_asset("M_River",FOLDER,ue.Material,ue.MaterialFactoryNew())
    e=ue.MaterialEditingLibrary
    def node(cls,x,y):
        return e.create_material_expression(m,cls,x,y)
    color=node(ue.MaterialExpressionVertexColor,-620,80)
    pos=node(ue.MaterialExpressionWorldPosition,-620,220)
    time=node(ue.MaterialExpressionTime,-620,320)
    waves=node(ue.MaterialExpressionCustom,-260,60)
    pins=[]
    for name in ("Base","P","T"):
        pin=ue.CustomInput()
        pin.set_editor_property("input_name",name)
        pins.append(pin)
    waves.set_editor_property("inputs",pins)
    waves.set_editor_property("output_type",ue.CustomMaterialOutputType.CMOT_FLOAT3)
    waves.set_editor_property("description","Small broken crests in running water")
    waves.set_editor_property("code","""
        float y = P.y + T * 32.0;
        float phase = y*0.085 + 2.8*sin(P.x*.013+y*.004) + 1.5*sin(P.x*.029-y*.009);
        float ridge = smoothstep(.94,.997,cos(phase));
        float breakup = smoothstep(.12,.17,sin(P.x*.023+y*.017)*cos(P.x*.025-y*.009));
        return Base*(.94+.065*sin(phase*.6)) + ridge*breakup*float3(.067,.113,.101);
    """)
    for source,attr,key in [(color,"","Base"),(pos,"","P"),(time,"","T")]:
        assert e.connect_material_expressions(source,attr,waves,key)
    e.connect_material_property(waves,"",ue.MaterialProperty.MP_BASE_COLOR)
    rough=node(ue.MaterialExpressionConstant,-110,310)
    rough.set_editor_property("r",.42)
    e.connect_material_property(rough,"",ue.MaterialProperty.MP_ROUGHNESS)
    e.recompile_material(m)
    assert ASSETS.save_loaded_asset(m,False)
    return m




def landscape(town):
    # The brush solver queries this analytic heightfield. The saved mesh samples it on a 50 cm grid.
    t=Mesh()
    extent,step=4200,50
    coords=list(range(-extent,extent+1,step))
    n=len(coords)
    heights=[[town.terrain_height(ue.Vector2D(x,y)) for x in coords] for y in coords]
    borders=[]
    for row,y in enumerate(coords):
        cx=town.river_center_x(y)
        radius=town.river_width_at(y)
        for col,x in enumerate(coords):
            z=heights[row][col]
            dx=heights[row][min(col+1,n-1)]-heights[row][max(col-1,0)]
            dy=heights[min(row+1,n-1)][col]-heights[max(row-1,0)][col]
            normal=unit((-dx/(step*(1 if col in (0,n-1) else 2)),
                         -dy/(step*(1 if row in (0,n-1) else 2)),1))
            s=.5+.23*math.sin(x*.00128+y*.00046)+.19*math.sin(y*.00188-x*.00136)+.08*math.sin(y*.0062+x*.00367)
            color=mix((.233,.348,.137),(.481,.508,.228),s)
            if town.is_forest(ue.Vector2D(x,y)):
                color=mix(color,(.227,.299,.121),.38)
            bank=max(0.0,min(1.0,(abs(x-cx)-radius)/105))
            color=mix((.430,.394,.276),color,bank*bank*(3-2*bank))
            if z<0:
                color=mix((.230,.286,.230),color,max(0,1+z*.02))
            t.vertices.append((x,y,z))
            t.normals.append(normal)
            t.colors.append(tint(color,1))
            if row and col:
                i=row*n+col
                if (row+col)%2:
                    t.faces.extend([(i-n-1,i,i-n),(i-n-1,i-1,i)])
                else:
                    t.faces.extend([(i-n-1,i-1,i-n),(i-n,i-1,i)])
    t.place("Landscape | meadow, wooded banks and streambed")
    for ix in range(n):
        borders.append((coords[ix],coords[0],heights[0][ix]))
    for iy in range(1,n):
        borders.append((coords[-1],coords[iy],heights[iy][-1]))
    for ix in reversed(range(n-1)):
        borders.append((coords[ix],coords[-1],heights[-1][ix]))
    for iy in reversed(range(1,n-1)):
        borders.append((coords[0],coords[iy],heights[iy][0]))
    skirt=Mesh()
    for i,p in enumerate(borders):
        q=borders[(i+1)%len(borders)]
        outward=(p[0]+q[0],p[1]+q[1],0)
        running=i*step
        boundary=-189+12*math.sin(running*.0025)+6*math.cos(running*.005)
        neighbor=-189+12*math.sin((running+step)*.0025)+6*math.cos((running+step)*.005)
        for top_a,top_b,low_a,low_b,shade in [
            (p[2],q[2],p[2]-26,q[2]-26,(.245,.258,.137)),
            (p[2]-26,q[2]-26,boundary,neighbor,(.379,.292,.200)),
            (boundary,neighbor,-306,-306,(.306,.285,.233))]:
            skirt.face([(p[0],p[1],top_a),(q[0],q[1],top_b),(q[0],q[1],low_b),
                        (p[0],p[1],low_a)],shade,outward)
    skirt.place("Landscape | cut earth and sandstone")
    water=Mesh()
    # The outer ribbons extend under the bank so the waterline remains continuous through bends.
    fractions=[-1.13,-1.0,-.92,-.76,-.45,0,.38,.68,.90,1,1.13]
    for i,y in enumerate(coords):
        cx=town.river_center_x(y)
        radius=town.river_width_at(y)
        for j,fraction in enumerate(fractions):
            x=cx+fraction*radius
            s=min(1,abs(fraction)**2.3)
            color=mix((.075,.295,.291),(.292,.496,.373),s)
            water.vertices.append((x,y,0))
            water.colors.append(tint(color,1))
            water.normals.append((0,0,1))
            if i and j:
                k=i*len(fractions)+j
                water.faces.extend([(k-len(fractions)-1,k,k-len(fractions)),(k-len(fractions)-1,k-1,k)])
    water_actor=water.place("River | waterline and moving currents",river_material())
    water_actor.get_dynamic_mesh_component().set_cast_shadow(False)
    # A low-contrast studio surround makes the playable square and its section edges legible.
    floor=Mesh()
    floor.box((0,0,-370),(120000,120000,122),(.231,.309,.273))
    floor.place("Valley | backdrop")


def lights():
    sun=ACTORS.spawn_actor_from_class(ue.DirectionalLight,V(0,0,3000))
    sun.set_actor_label("Sun | valley afternoon")
    sun.set_actor_rotation(ue.Rotator(pitch=-48,yaw=-55),False)
    sun.light_component.set_editor_property("intensity",4.2)
    sun.light_component.set_editor_property("light_color",ue.Color(255,237,208,255))
    sun.light_component.set_editor_property("light_source_angle",3.0)
    skylight=ACTORS.spawn_actor_from_class(ue.SkyLight,V(0,0,1800))
    skylight.set_actor_label("Sky | soft northern light")
    skylight.light_component.set_editor_property("mobility",ue.ComponentMobility.MOVABLE)
    skylight.light_component.set_editor_property("source_type",ue.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
    skylight.light_component.set_editor_property("cubemap",ue.load_asset("/Engine/MapTemplates/Sky/DaylightAmbientCubemap"))
    skylight.light_component.set_editor_property("intensity",1.22)
    skylight.light_component.recapture_sky()
    fill=ACTORS.spawn_actor_from_class(ue.DirectionalLight,V(0,0,2000))
    fill.set_actor_label("Sky | diffuse blue fill")
    fill.set_actor_rotation(ue.Rotator(pitch=-52,yaw=155),False)
    fill.light_component.set_editor_property("intensity",1.55)
    fill.light_component.set_editor_property("light_color",ue.Color(218,232,250,255))
    fill.light_component.set_editor_property("cast_shadows",False)
    pp=ACTORS.spawn_actor_from_class(ue.PostProcessVolume,V())
    pp.set_actor_label("Valley | exposure")
    pp.set_editor_property("unbound",True)
    settings=pp.get_editor_property("settings")
    for name,val in [("auto_exposure_min_brightness",.24),("auto_exposure_max_brightness",.24),
                     ("auto_exposure_bias",.48),("vignette_intensity",.125),("bloom_intensity",.11),
                     ("ambient_occlusion_intensity",.68)]:
        settings.set_editor_property("override_"+name,True)
        settings.set_editor_property(name,val)
    pp.set_editor_property("settings",settings)


def camera(label, pos, target, fov, primary=False):
    rot=ue.MathLibrary.find_look_at_rotation(V(*pos),V(*target))
    c=ACTORS.spawn_actor_from_class(ue.CameraActor,V(*pos),rot)
    c.set_actor_label(label)
    c.set_actor_location(V(*pos),False,False)
    c.set_actor_rotation(rot,False)
    c.camera_component.set_editor_property("field_of_view",fov)
    if primary:
        c.set_editor_property("auto_activate_for_player",ue.AutoReceiveInput.PLAYER0)
        EDITOR.set_level_viewport_camera_info(V(*pos),rot)
    return c


def build(replace_map=False):
    if ASSETS.does_asset_exist(MAP) and not replace_map:
        raise RuntimeError("Map already exists. Pass replace_map=True to replace the demo.")
    parts=module_kit()
    world=ue.EditorLoadingAndSavingUtils.new_blank_map(False)
    world.get_world_settings().set_editor_property("default_game_mode",ue.DreamTownGameMode.static_class())
    town=ACTORS.spawn_actor_from_class(ue.DreamMedievalTown,V())
    town.set_actor_label("Medieval Town | paint roads, houses and walls")
    town.set_actor_location(V(),False,False)
    town.set_editor_property("mesh_slots",parts)
    town.set_editor_property("local_bounds_extent",V(5800,5800,2200))
    landscape(town)
    lights()
    camera("Valley | Stone Crossing",(2370,-2140,1140),(240,-430,165),52)
    camera("Valley | Hillside Row",(-2760,-2380,1260),(-1700,-160,295),48)
    camera("Valley | Ivy Wall",(-4710,-710,860),(-3440,-180,305),48)
    camera("Valley | Town Overview",(2620,-5680,4030),(-600,-100,220),50,True)
    assert ue.EditorLoadingAndSavingUtils.save_map(world,MAP), MAP
    # Save the intended view in the normal editor viewport, independently of the PIE camera actor.
    return town


if __name__=="__main__":
    build()
