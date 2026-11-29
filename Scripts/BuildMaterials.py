"""Build the live ground and standalone baked materials in the Unreal Editor."""
import unreal as ue

library = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
folder = "/DreamComputeShader/Materials"


def connect(source, output, destination, pin):
    if not library.connect_material_expressions(source, output, destination, pin):
        raise RuntimeError(f"Failed to connect {output} to {pin}")


def use(node, output, prop, material):
    if not library.connect_material_property(node, output, prop):
        raise RuntimeError(f"Failed to bind material property {prop}")


def build(name, live):
    path = folder + "/" + name
    material = assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, folder, ue.Material, ue.MaterialFactoryNew())
    if not material:
        raise RuntimeError("Cannot create " + path)
    library.delete_all_material_expressions(material)

    def expr(cls, x, y):
        return library.create_material_expression(material, cls, x, y)

    def custom(description, code, output_type, inputs, x, y):
        node = expr(ue.MaterialExpressionCustom, x, y)
        node.set_editor_property("description", description)
        node.set_editor_property("code", code)
        node.set_editor_property("output_type", output_type)
        pins = []
        for key, _, _ in inputs:
            pin = ue.CustomInput()
            pin.set_editor_property("input_name", key)
            pins.append(pin)
        node.set_editor_property("inputs", pins)
        for key, source, output in inputs:
            connect(source, output, node, key)
        return node

    vector = ue.CustomMaterialOutputType.CMOT_FLOAT3
    scalar = ue.CustomMaterialOutputType.CMOT_FLOAT1
    world_pos = expr(ue.MaterialExpressionWorldPosition, -850, 100)
    if live:
        uv = expr(ue.MaterialExpressionTextureCoordinate, -1100, -100)
        surface = expr(ue.MaterialExpressionTextureObjectParameter, -1100, -370)
        surface.set_editor_property("parameter_name", "DreamSurface")
        surface.set_editor_property("texture", assets.load_asset("/Engine/EngineResources/Black"))
        inputs = [("Surface", surface, ""), ("UV", uv, "")]
        offset = custom("Surface height (cm)", "return float3(0, 0, Texture2DSampleLevel(Surface, SurfaceSampler, UV, 0).r);", vector, inputs, -700, -430)
        transform = expr(ue.MaterialExpressionTransform, -350, -430)
        transform.set_editor_property("transform_source_type", ue.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        transform.set_editor_property("transform_type", ue.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        connect(offset, "", transform, "")
        use(transform, "", ue.MaterialProperty.MP_WORLD_POSITION_OFFSET, material)
        road = custom("Road weight", "return Texture2DSampleLevel(Surface, SurfaceSampler, UV, 0).g;", scalar, inputs, -680, -80)
        road_channel = ""
        material.set_editor_property("tangent_space_normal", False)
        normal = custom("Displaced surface normal", "float3 n = normalize(cross(ddy(P), ddx(P))); return n.z < 0 ? -n : n;", vector, [("P", world_pos, "")], -300, 400)
        use(normal, "", ue.MaterialProperty.MP_NORMAL, material)
    else:
        road = expr(ue.MaterialExpressionVertexColor, -700, -80)
        road_channel = "R"
    albedo = custom("Meadow and packed earth", """
float broad = sin(P.x * 0.004 + sin(P.y * 0.003)) * cos(P.y * 0.006);
float grain = frac(sin(dot(floor(P.xy * 0.17), float2(12.9898, 78.233))) * 43758.5453);
float3 grass = lerp(float3(0.075, 0.16, 0.052), float3(0.19, 0.27, 0.097), saturate(0.52 + 0.31 * broad + 0.17 * grain));
float3 dirt = lerp(float3(0.21, 0.11, 0.057), float3(0.36, 0.22, 0.117), 0.28 + 0.40 * grain);
return lerp(grass, dirt, smoothstep(0.03, 0.95, Weight));""", vector, [("P", world_pos, ""), ("Weight", road, road_channel)], -280, -50)
    use(albedo, "", ue.MaterialProperty.MP_BASE_COLOR, material)
    rough = expr(ue.MaterialExpressionConstant, -250, 220)
    rough.set_editor_property("r", 0.88)
    use(rough, "", ue.MaterialProperty.MP_ROUGHNESS, material)
    material.set_editor_property("two_sided", True)
    library.recompile_material(material)
    if not assets.save_loaded_asset(material, False):
        raise RuntimeError("Save failed: " + path)
    return material


assets.make_directory(folder)
build("M_DreamGround", True)
baked = build("M_DreamGroundBaked", False)
baked_path = "/DreamComputeShader/Examples/M_DreamGroundBaked"
if not assets.does_asset_exist(baked_path):
    standalone = assets.duplicate_asset(folder + "/M_DreamGroundBaked", baked_path)
    if not standalone or not assets.save_loaded_asset(standalone, False):
        raise RuntimeError("Failed to create standalone baked material")
ue.log("DREAM_MATERIALS_OK")
