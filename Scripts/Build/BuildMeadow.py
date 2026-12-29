"""The local-vertex-factory material used by the Meadow.dcomp triangle stream.

Run only in an isolated Entry editor with -BuildMeadow -ExecutePythonScript=...
Add -RefreshMeadow to explicitly update a previously generated, tagged graph.
All geometry, including the flowers, comes from the compute pipeline.
"""

import unreal as ue

ROOT = "/DreamComputeShader/Examples/PipelineLab/Meadow"
NAME = "M_HighlandMeadow"
SIGNATURE = "DreamCompute.Meadow.1"
GRAPH = ue.MaterialEditingLibrary
ASSETS = ue.EditorAssetLibrary
PROP = ue.MaterialProperty

# X holds the plant part plus a fractional variation. Y is height up the
# plant from the buried root, with the same value on either blade edge.
# 0 blade, 1 stem, 2 fern, 3..5 petal, 6 disc, 7 stone, 8 seed, 9 mown,
# 10 distant rosette. The far tips blend back towards the actual sod colour.
PIGMENT = """
float kind=floor(UV.x);
float dry=saturate((frac(UV.x)-.1)*1.25);
float t=saturate(UV.y);
float sun=smoothstep(.01,.84,t);
bool stone=kind>6.5&&kind<7.5;
float farBlade=kind>9.5?1.:0.;
float season=saturate(Autumn);
float rain=saturate(Rain);
float snow=saturate(Snow);
float3 green=lerp(float3(.044,.088,.019),float3(.135,.185,.048),dry);
float3 straw=lerp(float3(.124,.145,.039),float3(.266,.195,.064),dry);
float3 c=lerp(green,straw,smoothstep(.57,.98,dry));
c=lerp(c,straw*float3(1.06,.84,.82),season*.94);
float3 shoot=lerp(float3(.63,.65,.59),float3(1.29,1.24,1.05),sun);
c*=lerp(shoot,float3(.92,.96,.91)+.16*sun,farBlade);
float root=smoothstep(.0,.48,t);
float speck=.5+.5*sin(.43*Place.x-.31*Place.y+.73*Place.z);
if(kind>.5&&kind<1.5)c*=float3(.86,.94,.95);
if(kind>1.5&&kind<2.5)
{
    c=lerp(float3(.027,.066,.014),float3(.099,.163,.028),.17+.64*dry+.19*sun);
    c=lerp(c,float3(.16,.087,.024),season*.84);
    c*=.66+.52*sun;
}
if(kind>2.5&&kind<6.5)
{
    if(kind<3.5)c=lerp(float3(.51,.49,.39),float3(.72,.69,.595),dry);
    else if(kind<4.5)c=lerp(float3(.525,.18,.014),float3(.75,.473,.043),dry);
    else if(kind<5.5)c=lerp(float3(.105,.095,.383),float3(.416,.233,.541),dry);
    else c=float3(.405,.164,.013);
    c*=.95+.071*speck;
}
if(stone)
{
    float vein=sin(dot(Place,float3(.74,-.31,1.23))+3.*speck);
    c=lerp(float3(.058,.060,.053),float3(.221,.191,.149),dry);
    c*=lerp(.57,1.04,root)*(.9+.11*speck+.11*smoothstep(.81,1.,vein));
}
if(kind>7.5&&kind<8.5)
{
    float ripe=saturate(.76*dry+.17*speck+.37*season);
    c=lerp(float3(.147,.16,.037),float3(.39,.286,.115),ripe);
}
float frost=smoothstep(.27,.87,t+.07*(speck-.5))*snow;
float3 wetColour=lerp(c,c*float3(.69,.73,.76),rain);
float3 albedo=lerp(wetColour,float3(.66,.68,.71),frost*.88);
if(!stone && snow>.001)
{
    // A snowpack hides the dark collar. Unequal lengths of weathered straw
    // emerge through it, with a little windblown frost along exposed tips.
    float pack=smoothstep(.13,.96,snow);
    float grain=frac(21.753*frac(dry*39.41));
    float snowline=.18+.28*grain+.09*(speck-.5);
    float buried=1.-smoothstep(snowline,snowline+.47,t);
    float dust=.16+.33*speck+.21*grain;
    float3 cane=lerp(float3(.204,.173,.107),float3(.402,.314,.183),.27+.73*dry);
    float3 winter=lerp(wetColour,cane,pack);
    frost=saturate(snow*lerp(dust,.995,buried));
    albedo=lerp(winter,float3(.69,.766,.815)*(.975+.05*speck),frost);
}
Backlight=stone?float3(0.,0.,0.):albedo*float3(.62,.71,.43)*(.66+.34*sun)*(1.-frost);
SurfaceRough=lerp(stone?.83:.72,.47,rain*(.46+.54*sun));
SurfaceRough=lerp(SurfaceRough,.71,frost);
Occlusion=lerp(stone?.56:.75,.99,max(frost,lerp(root,1.,farBlade)));
return saturate(albedo);
"""

# Both wind and footsteps use the existing vertex shader. No DCS redispatch
# for either effect. The CPU only supplies a short, fading trail polyline.
WIND = """
if(UV.x>=7.&&UV.x<8.)return float3(0.,0.,0.);
float2 p=Place.xy*.00335;
float wave=.60*sin(T*.92+p.x*.61+p.y*.48)+.29*sin(T*1.79-p.y*.85+p.x);
float flutter=sin(4.9*T+Place.x*.066+Place.y*.024+Place.z*.017);
float v=saturate(UV.y);
float amp=clamp(Wind,0.,2.)*v*v*(1.-.78*saturate(Snow));
if(UV.x>=9.&&UV.x<10.)amp*=.18;
if(UV.x>=10.)amp*=.6;
float bow=2.77*wave+1.24+.32*flutter;
float3 gust=amp*float3(bow,.47*bow+.18*flutter,-.037*bow*bow);
[branch] if(TrailRadius<=0. || v<=0. || UV.x>=10. ||
            any(Place.xy<TrailBox.xy) || any(Place.xy>TrailBox.zw))
    return gust;

// Only the few vertices inside the expanded bounds reach this loop.
// Interpolation between footsteps avoids distinct stamped circles.
float4 ends[5]={Trail1,Trail2,Trail3,Trail4,Trail5};
float4 a=Trail0;
float weight=0.;
float height=0.;
float2 direction=float2(0.,0.);
[unroll] for(int k=0;k<5;++k)
{
    float4 b=ends[k];
    float2 segment=a.xy-b.xy;
    float sq=dot(segment,segment);
    float u=sq<.01?1.:saturate(dot(Place.xy-b.xy,segment)/max(sq,.01));
    float4 foot=lerp(b,a,u);
    float3 d=Place-foot.xyz;
    float q=dot(d.xy,d.xy)/max(1.,TrailRadius*TrailRadius);
    float pressure=(1.-smoothstep(.025,1.,q))*(1.-smoothstep(64.,113.,d.z));
    pressure*=smoothstep(-8.,4.,d.z)*foot.w;
    if(pressure>weight)
    {
        weight=pressure;
        height=clamp(d.z+1.,0.,34.);
        float2 push=d.xy+TrailRadius*(.18*segment*rsqrt(max(sq,1.))+float2(.037,.016));
        direction=push*rsqrt(max(.01,dot(push,push)));
    }
    a=b;
}
float bend=weight*smoothstep(0.,.87,v)*(1.-.42*saturate(Snow));
return gust*(1.-.75*bend)+height*bend*float3(.84*direction,-.70);
"""


def make():
    flags = ue.SystemLibrary.get_command_line().lower()
    if not all(k in flags for k in ("-buildmeadow", "-executepythonscript=", "-unattended")):
        raise RuntimeError("Use an isolated editor and -BuildMeadow -unattended")
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    if not world or world.get_name() != "Entry":
        raise RuntimeError("Meadow material generation requires /Engine/Maps/Entry")
    path = ROOT + "/" + NAME
    if ASSETS.does_asset_exist(path):
        mat = ue.load_asset(path)
        if not isinstance(mat, ue.Material) or ASSETS.get_metadata_tag(mat, "MeadowAuthor") != SIGNATURE:
            raise RuntimeError("Existing material has a different owner")
        if "-refreshmeadow" not in flags:
            return mat
        # Disconnect output expressions before their inputs. In this engine
        # DeleteAllMaterialExpressions mutates the expression array while
        # iterating it, which can leave orphaned parameters on each refresh.
        # DeleteUnusedExpressions first gathers a separate list of nodes.
        for prop in (
            PROP.MP_BASE_COLOR, PROP.MP_NORMAL,
            PROP.MP_WORLD_POSITION_OFFSET, PROP.MP_SPECULAR,
        ):
            old = GRAPH.get_material_property_input_node(mat, prop)
            if old is not None:
                GRAPH.delete_material_expression(mat, old)
        GRAPH.delete_unused_expressions(mat)
        if GRAPH.get_num_material_expressions(mat):
            raise RuntimeError("Meadow material has unexpected remaining expressions")
    else:
        if not ASSETS.does_directory_exist(ROOT):
            ASSETS.make_directory(ROOT)
        mat = ue.AssetToolsHelpers.get_asset_tools().create_asset(
            NAME, ROOT, ue.Material, ue.MaterialFactoryNew()
        )
    assert mat
    model = next(
        s for s in dir(ue.MaterialShadingModel) if s.replace("_", "").upper() == "MSMTWOSIDEDFOLIAGE"
    )
    mat.set_editor_properties(
        dict(
            shading_model=getattr(ue.MaterialShadingModel, model),
            two_sided=True,
            max_world_position_offset_displacement=44.0,
        )
    )

    def node(kind, x, y, **attrs):
        expr = GRAPH.create_material_expression(mat, kind, x, y)
        assert expr
        if attrs:
            expr.set_editor_properties(attrs)
        return expr

    types = ue.CustomMaterialOutputType
    f1 = types.CMOT_FLOAT1
    f3 = types.CMOT_FLOAT3

    def custom(code, title, y, inputs, outputs=()):
        ins, outs = [], []
        for label in inputs:
            obj = ue.CustomInput()
            obj.set_editor_property("input_name", label)
            ins.append(obj)
        for label, kind in outputs:
            obj = ue.CustomOutput()
            obj.set_editor_properties(dict(output_name=label, output_type=kind))
            outs.append(obj)
        expr = node(
            ue.MaterialExpressionCustom, -510, y, description=title,
            code=code, inputs=ins, output_type=f3, additional_outputs=outs,
        )
        for key, source in inputs.items():
            channel = "RGBA" if isinstance(source,ue.MaterialExpressionVectorParameter) else ""
            assert GRAPH.connect_material_expressions(source, channel, expr, key), key
        return expr

    def scalar(name, value, y):
        return node(
            ue.MaterialExpressionScalarParameter, -1070, y, parameter_name=name, default_value=value
        )

    uv = node(ue.MaterialExpressionTextureCoordinate, -1070, -575)
    world_pos = node(ue.MaterialExpressionWorldPosition, -1070, -367)
    autumn = scalar("MeadowAutumn", 0.0, -185)
    wet = scalar("MeadowWetness", 0.0, -21)
    snow = scalar("MeadowSnow", 0.0, 147)
    wind = scalar("MeadowWind", 1.0, 333)
    time = node(ue.MaterialExpressionTime, -1070, 503)
    lit = custom(
        PIGMENT, "Living meadow / lit blades and shingle", -288,
        dict(UV=uv, Place=world_pos, Autumn=autumn, Rain=wet, Snow=snow),
        (("Backlight", f3), ("SurfaceRough", f1), ("Occlusion", f1)),
    )
    movement = dict(UV=uv, Place=world_pos, T=time, Wind=wind, Snow=snow)
    movement["TrailRadius"] = scalar("MeadowTrailRadius", 0.0, 698)
    for i, label in enumerate(["TrailBox"] + [f"Trail{k}" for k in range(6)]):
        movement[label] = node(
            ue.MaterialExpressionVectorParameter, -1090, 870 + i*188,
            parameter_name="Meadow" + label, default_value=ue.LinearColor(0., 0., 0., 0.),
        )
    sway = custom(WIND, "Root-anchored wind and foot pressure", 301, movement)
    # Both faces should use the generated meadow normal. Unreal reverses
    # tangent-space normals on backfaces, so apply the sign exactly once here.
    sign = node(ue.MaterialExpressionTwoSidedSign, -790, 1150)
    normal = custom("return float3(0.,0.,Face);", "Blade normal", 1148, dict(Face=sign))
    spec = node(ue.MaterialExpressionConstant, -267, 119, r=0.184)
    for src, pin, prop in (
        (lit, "", PROP.MP_BASE_COLOR),
        (lit, "Backlight", PROP.MP_SUBSURFACE_COLOR),
        (lit, "SurfaceRough", PROP.MP_ROUGHNESS),
        (lit, "Occlusion", PROP.MP_AMBIENT_OCCLUSION),
        (sway, "", PROP.MP_WORLD_POSITION_OFFSET),
        (normal, "", PROP.MP_NORMAL),
        (spec, "", PROP.MP_SPECULAR),
    ):
        assert GRAPH.connect_material_property(src, pin, prop), pin
    errors = GRAPH.recompile_material(mat)
    if errors:
        raise RuntimeError(f"Cannot compile {mat.get_path_name()} / {list(errors)}")
    ue.log(f"DREAM_MEADOW_GRAPH nodes={GRAPH.get_num_material_expressions(mat)}")
    ASSETS.set_metadata_tag(mat, "MeadowAuthor", SIGNATURE)
    assert ASSETS.save_loaded_asset(mat, False)
    return mat


if __name__ == "__main__" or "-buildmeadow" in ue.SystemLibrary.get_command_line().lower():
    ue.log("DREAM_MEADOW_ASSET_OK " + make().get_path_name())
