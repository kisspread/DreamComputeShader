"""Build missing assets on /Engine/Maps/Entry. -BuildRiverBanks can also take -RefreshBankMaterials."""

import math
import random
import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(__file__).resolve().parent))
from BuildMedievalTown import ASSETS, BASE, Mesh, PALETTE, TAU, add, mix, mul, tint  # noqa: E402


FOLDER = BASE + "/RiverBanks"
GRAPH = ue.MaterialEditingLibrary
MP = ue.MaterialProperty
LEAF_RGB = """
float light=.92+.12*sin(Place.x*.046+Place.z*.036)+.13*cos(Place.y*.077);
float age=.5+.5*sin(.066*Place.x-.048*Place.y+.017*Place.z);
return Hue.rgb*light*lerp(float3(.91,1.,.9),float3(1.21,1.05,.89),age);
"""
LEAF_GLOW = "return Hue.rgb*float3(.195,.218,.136);"
# Both the lit face and the wet collar follow the *actual* river stage in UV.y.
# World coordinates are cm. Thin lighter quartz seams cut through the base rock.
GNEISS = """
struct GneissPattern {
    float slice(uint4 xy,uint z,float2 f) {
        uint4 h=xy ^ (z*0xcb1ab31fu);
        h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16;
        float4 j=float4(h>>8)*(1./16777216.);
        return lerp(lerp(j.x,j.y,f.x),lerp(j.z,j.w,f.x),f.y);
    }
    float noise(float3 p) {
        float3 f=frac(p); f=f*f*(3.-2.*f);
        int3 cell=int3(floor(p));
        uint4 x=asuint(cell.x)+uint4(0,1,0,1);
        uint4 y=asuint(cell.y)+uint4(0,0,1,1);
        uint4 xy=x*0x8da6b343u ^ y*0xd8163841u;
        uint z=asuint(cell.z);
        return lerp(slice(xy,z,f.xy),slice(xy,z+1u,f.xy),f.z);
    }
};
GneissPattern mineral;
// Sample a solid at the actual fragment position. Planar projections streak
// across the steep side walls at a tunnel mouth.
float n=mineral.noise(Place*.034);
float footprint=max(length(ddx(Place)),length(ddy(Place)));
float speck=lerp(mineral.noise(Place*.298),.5,smoothstep(1.5,5.,footprint));
float grain=mineral.noise(Place*.119+float3(n*1.04,-n*.9,n*.53));
// A warped, non-periodic stratification field. Veins taper out at fractured edges.
float3 plates=float3(.014*Place.x+.008*Place.y, .016*Place.y-.007*Place.x,
                     .047*Place.z-.017*Place.x+.013*Place.y);
float vein=mineral.noise(plates+float3(n,-n,n*.64)*.91+.19*grain);
float quartz=(1.-smoothstep(.007,.052,abs(vein-.61)))*smoothstep(.33,.76,grain);
float fissure=(1.-smoothstep(.01,.092,abs(vein-.28)))*smoothstep(.25,.69,n);
float h = UV.y;
float wet=1.-smoothstep(2.,17.,h+9.*(grain-.5));
float moss=smoothstep(.46,.74,n*.57+grain*.25+speck*.18)*smoothstep(.03,.78,N.z)*smoothstep(4.,22.,h);
float3 stone=lerp(float3(.105,.119,.118),float3(.328,.259,.196),saturate(UV.x+.18*grain));
stone*=.44+.32*n+.33*grain+.34*speck+.16*vein-.31*fissure;
stone+=float3(.086,.066,.04)*quartz;
float3 lichen=lerp(float3(.046,.067,.022),float3(.195,.218,.057),speck);
float3 bed=lerp(stone,lichen*(.53+.91*grain),moss);
return bed*lerp(float3(1.,1.,1.),float3(.48,.51,.48),wet);
"""


def refresh(mat, foliage):
    changes = (
        [(MP.MP_BASE_COLOR, "Leaf clusters", LEAF_RGB), (MP.MP_EMISSIVE_COLOR, "Thin leaves", LEAF_GLOW)]
        if foliage
        else [(MP.MP_BASE_COLOR, "Quartz and lichen", GNEISS)]
    )
    nodes = []
    for prop, label, code in changes:
        node = GRAPH.get_material_property_input_node(mat, prop)
        if (
            not isinstance(node, ue.MaterialExpressionCustom)
            or node.get_editor_property("description") != label
        ):
            raise RuntimeError(f"Unexpected material graph in {mat.get_path_name()}")
        if node.get_editor_property("code").strip() != code.strip():
            nodes.append((node, code))
    if not nodes:
        return
    for node, code in nodes:
        node.set_editor_property("code", code)
    errors = GRAPH.recompile_material(mat)
    if errors:
        raise RuntimeError(f"Cannot compile {mat.get_path_name()} / {list(errors)}")
    assert ASSETS.save_loaded_asset(mat, False)
    ue.log(f"DREAM_RIVER_MATERIAL_REFRESHED {mat.get_path_name()}")


def make_material(name, foliage=False):
    path = FOLDER + "/" + name
    if ASSETS.does_asset_exist(path):
        mat = ue.load_asset(path)
        if "-refreshbankmaterials" in ue.SystemLibrary.get_command_line().lower():
            refresh(mat, foliage)
        return mat
    mat = ue.AssetToolsHelpers.get_asset_tools().create_asset(
        name, FOLDER, ue.Material, ue.MaterialFactoryNew()
    )
    assert mat
    if foliage:
        mat.set_editor_property("two_sided", True)
        mat.set_editor_property("used_with_instanced_static_meshes", True)

    def node(cls, x, y):
        return GRAPH.create_material_expression(mat, cls, x, y)

    def custom(label, code, output, ports, y):
        fn = node(ue.MaterialExpressionCustom, -300, y)
        pins = []
        for key in ports:
            pin = ue.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        fn.set_editor_properties(dict(description=label, code=code, output_type=output, inputs=pins))
        for key, source in ports.items():
            assert GRAPH.connect_material_expressions(source, "", fn, key)
        return fn

    p = node(ue.MaterialExpressionWorldPosition, -800, 0)
    f1 = ue.CustomMaterialOutputType.CMOT_FLOAT1
    f3 = ue.CustomMaterialOutputType.CMOT_FLOAT3
    if foliage:
        rgb = node(ue.MaterialExpressionVertexColor, -790, -220)
        base = custom("Leaf clusters", LEAF_RGB, f3, dict(Hue=rgb, Place=p), -175)
        glow = custom("Thin leaves", LEAF_GLOW, f3, dict(Hue=rgb), 126)
        assert GRAPH.connect_material_property(glow, "", MP.MP_EMISSIVE_COLOR)
        rough = node(ue.MaterialExpressionConstant, -310, 310)
        rough.set_editor_property("r", 0.89)
    else:
        uv = node(ue.MaterialExpressionTextureCoordinate, -800, 210)
        normal = node(ue.MaterialExpressionPixelNormalWS, -800, -190)
        base = custom("Quartz and lichen", GNEISS, f3, dict(Place=p, UV=uv, N=normal), -100)
        rough = custom("Wet stone", "return lerp(.26,.87,smoothstep(1.,13.,UV.y));", f1, dict(UV=uv), 285)
    assert GRAPH.connect_material_property(base, "", MP.MP_BASE_COLOR)
    assert GRAPH.connect_material_property(rough, "", MP.MP_ROUGHNESS)
    errors = GRAPH.recompile_material(mat)
    if errors:
        raise RuntimeError(f"Cannot compile {name} / {list(errors)}")
    assert ASSETS.save_loaded_asset(mat, False)
    return mat


def save_mesh(m, name, material, *, collision=False):
    path = FOLDER + "/" + name
    if ASSETS.does_asset_exist(path):
        return ue.load_asset(path)
    options = ue.GeometryScriptCreateNewStaticMeshAssetOptions()
    options.set_editor_property("enable_collision", collision)
    if collision:
        options.set_editor_property("collision_mode", ue.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    options.set_editor_property("enable_recompute_tangents", True)
    mesh, outcome = ue.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
        m.dynamic(), path, options
    )
    if not mesh:
        raise RuntimeError(f"Mesh build failed for {path} / {outcome}")
    mesh.set_material(0, material)
    assert ASSETS.save_loaded_asset(mesh, False)
    return mesh


def axis(angle):
    return (math.cos(angle), math.sin(angle), 0.0)


def hull():
    """A conservative cut through the GPU stone's foot, waist, rim and crown.

    The one reusable collision mesh is normalized to a 100 cm nominal radius.
    Runtime instance scale and heading come from the corresponding GPU job.
    """
    m = Mesh()
    ring = [(100 * math.cos(i * TAU / 10), 93 * math.sin(i * TAU / 10)) for i in range(10)]
    m.rings(ring, [(-23, 0.70), (46, 0.89), (106, 0.84), (143, 0.53), (154, 0.24)], (0.2, 0.2, 0.2))
    return m


def shingle():
    """A large asymmetric flat clast with a few shards gathered along its toe."""
    m = Mesh()
    r = random.Random(24017)
    for i in range(10):
        if not i:
            x, y, rad, sides = 0, 0, 10, 8
        else:
            a = i * 2.4
            x, y, rad, sides = 13 * math.cos(a), 9.2 * math.sin(a), r.uniform(1.4, 4.6), 5
        h = rad * r.uniform(0.52, 1.05)
        ring = []
        for j in range(sides):
            b = TAU * j / sides + 0.3
            ring.append((x + rad * math.cos(b) * r.uniform(0.83, 1.1), y + rad * 0.69 * math.sin(b)))
        tone = mix((0.114, 0.125, 0.139), (0.46, 0.364, 0.242), r.random())
        m.rings(ring, [(-h * 0.76, 0.78), (0.03 * h, 1.0), (0.62 * h, 0.65)], tone)
    return m


def blade(m, origin, a, height, reach, thickness, color, curl):
    along = axis(a)
    across = axis(a + TAU / 4)

    def edge(t):
        p = add(origin, mul(along, reach * t**1.64))
        p = add(p, (0, 0, height * (t + curl * math.sin(math.pi * t))))
        d = mul(across, thickness * (0.48 + 0.46 * math.sin(t * 3.6)) * (1.0 - t**4))
        return add(p, d), add(p, mul(d, -1)), p

    a, b, _ = edge(0)
    for j in (1, 2, 3):
        u, v, p = edge(j / 3)
        pts = (a, b, p) if j == 3 else (a, b, v, u)
        m.face(pts, tint(color, (0.51, 0.94, 1.21)[j - 1]), (0, 0, 1))
        a, b = u, v


def rushes():
    m = Mesh()
    r = random.Random(2027)
    for j in range(25):
        angle = j * 2.4
        pos = add(mul(axis(angle), r.uniform(1, 13)), (0, 0, -5.0))
        color = mix((0.046, 0.117, 0.031), (0.42, 0.42, 0.082), r.random() ** 1.6)
        blade(
            m,
            pos,
            angle + r.uniform(-0.8, 0.8),
            r.uniform(20.0, 64.0),
            r.uniform(6.0, 26.0),
            r.uniform(0.8, 2.1),
            color,
            r.uniform(0.05, 0.3),
        )
        if j < 4:
            top = add(pos, (r.uniform(-5.0, 9.0), r.uniform(-6.0, 8.0), r.uniform(60.0, 93.0)))
            m.beam(pos, top, 0.48, 0.31, (0.26, 0.255, 0.061), 4)
            m.beam(top, add(top, (1.0, 0.0, 6.2)), 1.05, 0.76, (0.226, 0.093, 0.023), 5)
    return m


def sedge():
    m = Mesh()
    r = random.Random(138)
    for j in range(18):
        angle = 2.4 * j
        color = mix((0.048, 0.16, 0.025), (0.333, 0.364, 0.091), r.random())
        pos = add(mul(axis(angle), r.uniform(2, 17)), (0, 0, -4.0))
        blade(
            m,
            pos,
            angle,
            r.uniform(10.0, 32.0),
            r.uniform(4.0, 19.0),
            r.uniform(1.0, 2.7),
            color,
            r.uniform(0.08, 0.37),
        )
    return m


def willow():
    m = Mesh()
    r = random.Random(8044)
    for j in range(9):
        angle = 2.4 * j
        root = add(mul(axis(angle), 5), (0, 0, -11.0))
        crown = add(mul(axis(angle), r.uniform(15.0, 47.0)), (0, 0, r.uniform(52.0, 98.0)))
        m.beam(root, crown, 1.4, 0.56, (0.106, 0.075, 0.043), 4)
        for k in range(13):
            base = mix(root, crown, 0.38 + k * 0.05)
            a = angle + k * 2.4
            direction = axis(a)
            pos = add(base, mul(direction, r.uniform(4.0, 10.0)))
            across = mul(axis(a + TAU / 4), r.uniform(3.5, 6.0))
            tip = add(add(base, mul(direction, r.uniform(13.0, 22.0))), (0, 0, r.uniform(-4.0, 12.0)))
            age = r.uniform(0.0, 0.8) * 0.62 + 0.46 * k / 13
            color = mix((0.029, 0.078, 0.028), (0.22, 0.348, 0.071), age)
            top = add(pos, (0, 0, 7.5))
            m.face((base, top, tip, add(pos, across)), color, (0, 0, 1))
            m.face((base, add(pos, mul(across, -1)), tip, top), tint(color, 1.21), (0, 0, 1))
    return m


def build():
    if "-buildriverbanks" not in ue.SystemLibrary.get_command_line().lower():
        raise RuntimeError("Use an isolated editor with -BuildRiverBanks")
    if not ASSETS.does_directory_exist(FOLDER):
        ASSETS.make_directory(FOLDER)
    foliage = make_material("M_RiverLeaf", True)
    rock = make_material("M_WashedGneiss")
    assert foliage and rock and PALETTE
    assets = [
        ("SM_Gravel", shingle, PALETTE),
        ("SM_Rush", rushes, foliage),
        ("SM_Sedge", sedge, foliage),
        ("SM_Willow", willow, foliage),
    ]
    for name, generator, mat in assets:
        mesh = save_mesh(generator(), name, mat)
        assert mesh and mesh.get_material(0) == mat
    assert save_mesh(hull(), "SM_StoneHull", PALETTE, collision=True)
    ue.log("DREAM_RIVER_BANK_ASSETS_OK")


if __name__ == "__main__" or "-buildriverbanks" in ue.SystemLibrary.get_command_line().lower():
    build()
