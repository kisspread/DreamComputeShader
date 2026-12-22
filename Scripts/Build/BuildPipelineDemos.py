"""Build the two public .dcomp sample levels, reopen them, and capture their actual GPU instance output.

Existing maps are preserved. Set DREAM_REBUILD_PIPELINE_DEMOS=1 only when intentionally replacing
these generated assets. DREAM_PIPELINE_PREVIEW_ONLY=1 only opens and captures already-saved levels.
"""

import bisect
import math
import os
import sys
from pathlib import Path
import unreal as u

_plugin_dir = Path(u.Paths.convert_relative_path_to_full(u.PluginBlueprintLibrary.get_plugin_base_dir("DreamComputeShader")))
sys.path.insert(0, str(_plugin_dir / "Scripts"))
from DreamEditorRun import run_steps

A = u.EditorAssetLibrary
T = u.AssetToolsHelpers.get_asset_tools()
E = u.MaterialEditingLibrary
ACT = u.get_editor_subsystem(u.EditorActorSubsystem)
LE = u.get_editor_subsystem(u.LevelEditorSubsystem)
SUB = u.get_editor_subsystem(u.UnrealEditorSubsystem)
FOLDER = "/DreamComputeShader/Examples/PipelineLab"
STAIRS = FOLDER + "/L_SplineStairs"
CROWD = FOLDER + "/L_Crowd"
V = u.Vector
CUBE = "/Engine/BasicShapes/Cube"
CYLINDER = "/Engine/BasicShapes/Cylinder"
FORCE = os.environ.get("DREAM_REBUILD_PIPELINE_DEMOS") == "1"


def mat(name, color, rough=0.68, metal=0.0, mode="solid"):
    path = FOLDER + "/" + name
    if A.does_asset_exist(path) and not FORCE:
        return A.load_asset(path)
    m = (
        A.load_asset(path)
        if A.does_asset_exist(path)
        else T.create_asset(name, FOLDER, u.Material, u.MaterialFactoryNew())
    )
    m.set_editor_property("used_with_instanced_static_meshes", True)
    E.delete_all_material_expressions(m)

    def node(cls, x, y):
        return E.create_material_expression(m, cls, x, y)

    tint = node(u.MaterialExpressionConstant3Vector, -590, 60)
    tint.set_editor_property("constant", u.LinearColor(*color, 1))
    world = node(u.MaterialExpressionWorldPosition, -590, 220)
    attr = node(u.MaterialExpressionVertexColor, -590, 380)
    fun = node(u.MaterialExpressionCustom, -250, 80)
    keys = ["Tint", "P", "Col"]
    pins = []
    for key in keys:
        p = u.CustomInput()
        p.set_editor_property("input_name", key)
        pins.append(p)
    fun.set_editor_property("inputs", pins)
    fun.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
    code = "float grain = frac(sin(dot(floor(P.xy*0.12),float2(1.793,3.447)))*2384.13);"
    if mode == "track":
        code += """
float r=length(P.xy);
float lane=abs(frac((r-380.0)/45.0+0.5)-0.5)*45.0;
float trackLine=(1.0-smoothstep(0.55,1.6,lane))*step(350.0,r)*step(r,1000.0);
float border=(1.0-smoothstep(0.0,2.0,abs(r-986.0)))+(1.0-smoothstep(0.0,1.4,abs(r-336.0)));
float ticks=step(.92,cos(atan2(P.y,P.x)*72))*step(968,r)*step(r,981);
return Tint*(.98+.03*grain)+float3(.16,.20,.19)*trackLine+float3(.47,.27,.12)*(saturate(border)+ticks);
"""
    elif mode == "vertex":
        code += "return Col*(.98+.025*grain);"
    else:
        code += "return Tint*(.974+.025*grain+.015*sin(P.x*.003+P.y*.004));"
    fun.set_editor_property("code", code)
    fun.set_editor_property("description", name)
    for source, out, key in [(tint, "", "Tint"), (world, "", "P"), (attr, "", "Col")]:
        if not E.connect_material_expressions(source, out, fun, key):
            raise RuntimeError("Material pin " + key)
    E.connect_material_property(fun, "", u.MaterialProperty.MP_BASE_COLOR)
    for prop, val, y in [
        (u.MaterialProperty.MP_ROUGHNESS, rough, 260),
        (u.MaterialProperty.MP_METALLIC, metal, 340),
    ]:
        scalar = node(u.MaterialExpressionConstant, -220, y)
        scalar.set_editor_property("r", val)
        E.connect_material_property(scalar, "", prop)
    ambient = node(u.MaterialExpressionMultiply, 80, 420)
    E.connect_material_expressions(fun, "", ambient, "A")
    if mode == "vertex":
        lift = node(u.MaterialExpressionAdd, -130, 450)
        E.connect_material_expressions(attr, "A", lift, "A")
        lift.set_editor_property("const_b", 0.23)
        E.connect_material_expressions(lift, "", ambient, "B")
    else:
        ambient.set_editor_property("const_b", 0.16)
    E.connect_material_property(ambient, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    E.recompile_material(m)
    if not A.save_loaded_asset(m, False):
        raise RuntimeError(path)
    return m


def static_asset(name, verts, triangles, normals, colors, material):
    path = FOLDER + "/" + name
    if A.does_asset_exist(path):
        return A.load_asset(path)
    mesh = u.DynamicMesh()
    buf = u.GeometryScriptSimpleMeshBuffers()
    buf.set_editor_property("vertices", [V(*p) for p in verts])
    buf.set_editor_property("triangles", [u.IntVector(*t) for t in triangles])
    buf.set_editor_property("normals", [V(*n) for n in normals])
    buf.set_editor_property("vertex_colors", [u.LinearColor(*c) for c in colors])
    buf.set_editor_property(
        "uv0", [u.Vector2D(p[0] * 0.01, p[1] * 0.01) for p in verts]
    )
    mesh.append_buffers_to_mesh(buf)
    opts = u.GeometryScriptCreateNewStaticMeshAssetOptions()
    opts.set_editor_property("enable_collision", False)
    opts.set_editor_property("enable_recompute_tangents", True)
    asset, outcome = (
        u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
            mesh, path, opts
        )
    )
    if not asset:
        raise RuntimeError("Mesh build failed: " + path + " " + str(outcome))
    asset.set_material(0, material)
    A.save_loaded_asset(asset, False)
    return asset


class Geometry:
    def __init__(self):
        self.p = []
        self.t = []
        self.n = []
        self.c = []

    def face(self, points, color):
        a, b, c = points[:3]
        v = [b[i] - a[i] for i in range(3)]
        w = [c[i] - a[i] for i in range(3)]
        n = (
            v[1] * w[2] - v[2] * w[1],
            v[2] * w[0] - v[0] * w[2],
            v[0] * w[1] - v[1] * w[0],
        )
        length = math.sqrt(sum(x * x for x in n))
        if length < 1e-7:
            return
        normal = tuple(x / length for x in n)
        base = len(self.p)
        self.p.extend(points)
        self.n.extend([normal] * len(points))
        self.c.extend([color] * len(points))
        for j in range(1, len(points) - 1):
            self.t.append((base, base + j + 1, base + j))

    def lathe(self, profile, sides):
        for (z0, r0, col), (z1, r1, _) in zip(profile, profile[1:]):
            for j in range(sides):
                a = j * math.tau / sides
                b = (j + 1) * math.tau / sides
                p = [
                    (r0 * math.cos(a), r0 * math.sin(a), z0),
                    (r0 * math.cos(b), r0 * math.sin(b), z0),
                    (r1 * math.cos(b), r1 * math.sin(b), z1),
                    (r1 * math.cos(a), r1 * math.sin(a), z1),
                ]
                if r0 == 0:
                    p = [p[0], p[2], p[3]]
                if r1 == 0:
                    p = p[:3]
                self.face(p, col)

    def build(self, name, m):
        return static_asset(name, self.p, self.t, self.n, self.c, m)


def props():
    a = mat("M_GardenPalette", (0.28, 0.33, 0.30), mode="vertex")
    bronze = (0.074, 0.090, 0.078, 0)
    brass = (0.38, 0.23, 0.085, 0)
    lantern = (0.95, 0.59, 0.19, 1)
    g = Geometry()
    g.lathe(
        [
            (-49, 0, bronze),
            (-49, 51, bronze),
            (-44, 51, brass),
            (-40, 23, bronze),
            (20, 20, bronze),
            (22, 72, brass),
            (25, 84, bronze),
            (28, 75, lantern),
            (42, 61, lantern),
            (45, 81, brass),
            (48, 83, bronze),
            (52, 0, bronze),
        ],
        8,
    )
    lamp = g.build("SM_Beacon", a)
    g = Geometry()
    foliage = [
        (0.050, 0.118, 0.086, 0),
        (0.076, 0.16, 0.098, 0),
        (0.101, 0.19, 0.112, 0),
        (0.14, 0.21, 0.112, 0),
    ]
    g.lathe(
        [
            (0, 0, bronze),
            (0, 7, (0.17, 0.11, 0.074, 0)),
            (45, 7, foliage[0]),
            (54, 35, foliage[0]),
            (85, 41, foliage[1]),
            (138, 31, foliage[2]),
            (181, 14, foliage[3]),
            (197, 0, foliage[3]),
        ],
        9,
    )
    tree = g.build("SM_ColumnJuniper", a)
    g = Geometry()
    base = [
        (54, 0, 0),
        (-23, 33, 0),
        (-48, 29, 0),
        (-36, 0, 0),
        (-48, -29, 0),
        (-23, -33, 0),
    ]
    upper = (1, 0, 24)
    bot = (-2, 0, -13)
    palette = [
        (0.90, 0.64, 0.30, 0),
        (0.28, 0.38, 0.40, 0),
        (0.79, 0.26, 0.065, 0.35),
        (0.79, 0.26, 0.065, 0.35),
        (0.29, 0.40, 0.40, 0),
        (0.83, 0.79, 0.64, 0),
    ]
    for i, p in enumerate(base):
        j = (i + 1) % len(base)
        g.face([p, base[j], upper], palette[i])
        g.face([base[j], p, bot], (0.10, 0.18, 0.18, 0))
    mover = g.build("SM_OrbitGlider", a)
    return a, lamp, tree, mover


def static(mesh, label, pos, scale=(1, 1, 1), material=None):
    a = ACT.spawn_actor_from_class(u.StaticMeshActor, V(*pos))
    a.set_actor_label(label)
    a.set_actor_location(V(*pos), False, False)
    a.set_actor_scale3d(V(*scale))
    smc = a.static_mesh_component
    smc.set_static_mesh(mesh if not isinstance(mesh, str) else u.load_asset(mesh))
    if material:
        smc.set_material(0, material)
    return a


def prepare_scene(backdrop, floor_z):
    world = u.EditorLoadingAndSavingUtils.new_blank_map(False)
    floor = static(
        CUBE, "Studio backplane", (0, 0, floor_z - 50), (1000, 1000, 1), backdrop
    )
    sun = ACT.spawn_actor_from_class(u.DirectionalLight, V(0, 0, 1500))
    sun.set_actor_rotation(u.Rotator(roll=0, pitch=-52, yaw=59), False)
    sun.light_component.set_editor_property("intensity", 8.0)
    sun.light_component.set_editor_property("light_color", u.Color(255, 240, 216, 255))
    sun.light_component.set_editor_property("light_source_angle", 3.0)
    fill = ACT.spawn_actor_from_class(u.DirectionalLight, V(0, 0, 1200))
    fill.set_actor_label("Studio bounce")
    fill.set_actor_rotation(u.Rotator(roll=0, pitch=-31, yaw=-121), False)
    fill.light_component.set_editor_property("intensity", 2.1)
    fill.light_component.set_editor_property("cast_shadows", False)
    sky = ACT.spawn_actor_from_class(u.SkyLight, V(0, 0, 900))
    sc = sky.light_component
    sc.set_editor_property("mobility", u.ComponentMobility.MOVABLE)
    sc.set_editor_property("source_type", u.SkyLightSourceType.SLS_SPECIFIED_CUBEMAP)
    sc.set_editor_property(
        "cubemap", u.load_asset("/Engine/MapTemplates/Sky/DaylightAmbientCubemap")
    )
    sc.set_editor_property("intensity", 1.0)
    sky.light_component.recapture_sky()
    pp = ACT.spawn_actor_from_class(u.PostProcessVolume, V())
    pp.set_editor_property("unbound", True)
    pp.set_actor_label("Studio Exposure")
    settings = pp.get_editor_property("settings")
    for k, val in [
        ("auto_exposure_min_brightness", 0.18),
        ("auto_exposure_max_brightness", 0.18),
        ("auto_exposure_bias", 0.0),
        ("bloom_intensity", 0.13),
        ("vignette_intensity", 0.13),
        ("ambient_occlusion_intensity", 0.65),
    ]:
        settings.set_editor_property("override_" + k, True)
        settings.set_editor_property(k, val)
    pp.set_editor_property("settings", settings)
    return world


def camera(eye, target, fov):
    rot = u.MathLibrary.find_look_at_rotation(V(*eye), V(*target))
    cam = ACT.spawn_actor_from_class(u.CameraActor, V(*eye), rot)
    cam.set_actor_label("Pipeline Overview")
    cam.set_actor_location(V(*eye), False, False)
    cam.set_actor_rotation(rot, False)
    cam.camera_component.set_editor_property("field_of_view", fov)
    SUB.set_level_viewport_camera_info(V(*eye), rot)
    return cam


def terrain(path, vertex_material):
    length = path.get_spline_length()
    samples = [
        path.get_location_at_distance_along_spline(
            length * i / 400, u.SplineCoordinateSpace.LOCAL
        )
        for i in range(401)
    ]
    xs = [s.x for s in samples]

    def height(x, y):
        j = min(len(xs) - 1, max(1, bisect.bisect_left(xs, x)))
        a, b = samples[j - 1], samples[j]
        t = max(0, min(1, (x - a.x) / max(0.001, b.x - a.x)))
        cy = a.y + (b.y - a.y) * t
        cz = a.z + (b.z - a.z) * t
        edge = min(1, max(0, (abs(y - cy) - 125) / 420))
        return (
            cz
            - 28
            + edge
            * (
                23 * math.sin(x * 0.004 + y * 0.003)
                + 31 * math.cos(y * 0.0043)
                - 0.03 * abs(cy - y)
            )
        )

    g = Geometry()
    nx, ny = 71, 27
    for j in range(ny):
        for i in range(nx):
            x = -2250 + 4500 * i / (nx - 1)
            width = 945 + 85 * math.cos(x * 0.0011) + 45 * math.sin(x * 0.0031)
            y = (2 * j / (ny - 1) - 1) * width - 80 * math.sin(x * 0.0018)
            # Cut the corners of the illustrated landform.
            x += (
                math.copysign(1, -x)
                * max(0, (abs(y) / width - 0.68))
                * 0.9
                * max(0, abs(x) - 1640)
            )
            z = height(x, y)
            g.p.append((x, y, z))
            dx = (height(x + 2, y) - height(x - 2, y)) / 4
            dy = (height(x, y + 2) - height(x, y - 2)) / 4
            norm = math.sqrt(1 + dx * dx + dy * dy)
            g.n.append((-dx / norm, -dy / norm, 1 / norm))
            wave = 0.5 + 0.5 * math.sin(x * 0.005 + y * 0.006) * math.cos(y * 0.003)
            g.c.append(
                (0.15 + 0.095 * wave, 0.205 + 0.09 * wave, 0.123 + 0.057 * wave, 0)
            )
            k = i + j * nx
            if i > 0 and j > 0:
                g.t.extend([(k - nx - 1, k - 1, k), (k - nx - 1, k, k - nx)])
    boundary = (
        list(range(nx))
        + [j * nx + nx - 1 for j in range(1, ny)]
        + list(range(nx * ny - 2, nx * (ny - 1) - 1, -1))
        + [j * nx for j in range(ny - 2, 0, -1)]
    )
    base_z = -150
    for k, ind in enumerate(boundary):
        pa = g.p[ind]
        pb = g.p[boundary[(k + 1) % len(boundary)]]
        for z_a, z_b, col in [
            (1.0, 0.91, (0.29, 0.25, 0.16, 0)),
            (0.91, 0.88, (0.22, 0.18, 0.13, 0)),
            (0.88, 0.52, (0.36, 0.28, 0.205, 0)),
            (0.52, 0.49, (0.27, 0.20, 0.145, 0)),
            (0.49, 0, (0.34, 0.25, 0.19, 0)),
        ]:

            def edge(p, t):
                return (p[0], p[1], base_z + (p[2] - base_z) * t)

            g.face([edge(pa, z_b), edge(pb, z_b), edge(pb, z_a), edge(pa, z_a)], col)
    return g.build("SM_GardenLandform", vertex_material), height


def demo_stairs(vertex, lamp, tree):
    floor_mat = mat("M_CreamBackdrop", (0.46, 0.41, 0.32))
    world = prepare_scene(floor_mat, -165)
    ground = ACT.spawn_actor_from_class(u.DreamPipelineActor, V())
    ground.set_actor_label("Path | slope, steps, railings, lamps")
    ground.set_actor_location(V(), False, False)
    ground.set_editor_property("pipeline_file", "plugin:SplineStairs.dcomp")
    stone = mat("M_PavingClay", (0.39, 0.20, 0.112))
    step = mat("M_Limestone", (0.68, 0.60, 0.43))
    rails = mat("M_PatinatedRail", (0.075, 0.108, 0.097), 0.38, 0.45)
    ground.set_editor_property(
        "mesh_slots", {"Default": u.load_asset(CUBE), "LampMesh": lamp}
    )
    ground.set_editor_property(
        "material_slots",
        {"StoneMesh": stone, "StepMesh": step, "RailMesh": rails, "LampMesh": vertex},
    )
    ground.set_editor_property(
        "parameters",
        {"Spacing": 42.0, "Width": 158.0, "LampEvery": 5.0, "StairGrade": 0.21},
    )
    path = ground.get_editor_property("path")
    xyz = [
        (-2070, -280, 32),
        (-1530, -410, 38),
        (-1190, -330, 50),
        (-850, -80, 185),
        (-500, 145, 333),
        (-100, 270, 338),
        (180, 260, 335),
        (540, 80, 490),
        (815, -130, 628),
        (1150, -190, 725),
        (1500, -100, 730),
        (2000, 260, 738),
    ]
    path.set_spline_points([V(*p) for p in xyz], u.SplineCoordinateSpace.LOCAL, True)
    if not ground.reset_pipeline():
        raise RuntimeError("Stairs: " + ground.get_editor_property("last_error"))
    land, height = terrain(path, vertex)
    static(land, "Terraced garden landform", (0, 0, 0))
    for i, (x, y, h) in enumerate(
        [
            (-1890, 420, 0.90),
            (-1770, 555, 0.68),
            (-1210, -784, 0.82),
            (-1090, -716, 0.62),
            (-1000, -820, 0.79),
            (-560, 680, 1.12),
            (-430, 710, 0.85),
            (-290, 760, 0.64),
            (225, -635, 1.0),
            (345, -745, 0.69),
            (930, 555, 1.0),
            (1065, 650, 0.76),
            (1640, -660, 1.07),
            (1750, -588, 0.72),
        ]
    ):
        static(tree, "Juniper %02d" % i, (x, y, height(x, y) - 2), (h, h, h))
    for _ in range(12):
        yield
    camera((1650, -4700, 3250), (0, 25, 170), 50.0)
    if not u.EditorLoadingAndSavingUtils.save_map(world, STAIRS):
        raise RuntimeError("Could not save stairs")


def demo_crowd(glider):
    floor = mat("M_DeepBackdrop", (0.086, 0.104, 0.116))
    world = prepare_scene(floor, -68)
    track = mat("M_OrbitalTrack", (0.027, 0.052, 0.061), 0.64, 0.18, "track")
    graphite = mat("M_TrackGraphite", (0.036, 0.051, 0.054), 0.49, 0.38)
    sand = mat("M_HubCeramic", (0.39, 0.34, 0.20), 0.53, 0.25)
    static(CYLINDER, "Simulation deck", (0, 0, -19), (20.3, 20.3, 0.34), track)
    static(CYLINDER, "Dark lower rim", (0, 0, -47), (20.45, 20.45, 0.22), graphite)
    static(CYLINDER, "Inner hub drum", (0, 0, 17), (4.80, 4.80, 0.44), graphite)
    static(CYLINDER, "Inner hub inset", (0, 0, 43), (4.35, 4.35, 0.10), sand)
    static(CYLINDER, "Inner hub cap", (0, 0, 51), (3.91, 3.91, 0.08), graphite)
    actor = ACT.spawn_actor_from_class(u.DreamPipelineActor, V())
    actor.set_actor_label("Crowd | persistent GPU agents")
    actor.set_actor_location(V(), False, False)
    actor.set_editor_property("pipeline_file", "plugin:Crowd.dcomp")
    actor.set_editor_property(
        "mesh_slots", {"AgentMesh": glider, "Default": u.load_asset(CUBE)}
    )
    actor.set_editor_property("parameters", {"Speed": 0.48, "Count": 416.0})
    if not actor.reset_pipeline():
        raise RuntimeError("Crowd: " + actor.get_editor_property("last_error"))
    for _ in range(15):
        yield
    camera((1530, -2300, 2540), (0, 0, 0), 46.0)
    if not u.EditorLoadingAndSavingUtils.save_map(world, CROWD):
        raise RuntimeError("Could not save crowd")


def capture(level, filename):
    if not LE.load_level(level):
        raise RuntimeError("Could not open " + level)
    pipeline = next(
        a for a in ACT.get_all_level_actors() if isinstance(a, u.DreamPipelineActor)
    )
    # The overview must show freshly regenerated scene output after package reload.
    if not pipeline.update_inputs(True):
        raise RuntimeError(pipeline.get_editor_property("last_error"))
    cam = next(
        a
        for a in ACT.get_all_level_actors()
        if a.get_actor_label() == "Pipeline Overview"
    )
    world = SUB.get_editor_world()
    rt = u.RenderingLibrary.create_render_target2d(
        world, 1080, 685, u.TextureRenderTargetFormat.RTF_RGBA8
    )
    sc = ACT.spawn_actor_from_class(
        u.SceneCapture2D, cam.get_actor_location(), cam.get_actor_rotation(), True
    )
    sc.set_actor_location(cam.get_actor_location(), False, False)
    sc.set_actor_rotation(cam.get_actor_rotation(), False)
    comp = sc.capture_component2d
    comp.set_editor_property("texture_target", rt)
    comp.set_editor_property(
        "fov_angle", cam.camera_component.get_editor_property("field_of_view")
    )
    comp.set_editor_property("capture_source", u.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
    comp.set_editor_property("always_persist_rendering_state", True)
    for _ in range(45):
        yield
    dest = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "Validation" / filename
    dest.parent.mkdir(parents=True, exist_ok=True)
    u.RenderingLibrary.export_render_target(world, rt, str(dest.parent), dest.name)
    if not dest.exists() or dest.stat().st_size < 1000:
        raise RuntimeError("Missing preview " + str(dest))
    reports = {
        str(c.get_instance_resource_name()): list(c.inspect_last_scene_write())
        for c in pipeline.get_components_by_class(u.DreamInstanceComponent)
    }
    if not reports or any(len(readout) != 6 for readout in reports.values()):
        raise RuntimeError("Unpublished GPUScene output: " + str(reports))
    ACT.destroy_actor(sc)
    return {"map": level, "preview": filename, "outputs": reports}


def main():
    A.make_directory(FOLDER)
    previews_only = os.environ.get("DREAM_PIPELINE_PREVIEW_ONLY") == "1"
    if not previews_only:
        if not FORCE and (A.does_asset_exist(STAIRS) or A.does_asset_exist(CROWD)):
            raise RuntimeError("Existing .dcomp demo level: refusing to overwrite")
        vertex, lamp, tree, glider = props()
        yield from demo_stairs(vertex, lamp, tree)
        yield from demo_crowd(glider)
    stairs = yield from capture(STAIRS, "PipelineStairs.png")
    crowd = yield from capture(CROWD, "PipelineCrowd.png")
    return {"spline": stairs, "crowd": crowd}


run_steps("pipeline-demos", main(), timeout=500)
