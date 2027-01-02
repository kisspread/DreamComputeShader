// Surface records are independent of eye position. Moving the view changes
// the set of visible cells, never the random sequence of a surviving plant.
// The same height triangle is used for the clump, every grass root, and stone.
struct MeadowSite
{
    float4 Place; // planted xyz, typical blade height or stone radius
    float4 Bed;   // rise per cm, colour, fractional density
    uint4 Spec;   // stable seed, plant kind, count, flower palette / short grass
    uint2 Local;  // group-local vertex and index offsets
};

StructuredBuffer<uint4> Setup;  // grid offset/step, extent/seed/flags, eye/density, height/autumn/snow, anchor/scree seed
StructuredBuffer<uint4> Cells;  // ground Z, water Z, packed habitat and plant masks
RWStructuredBuffer<MeadowSite> Work;
RWStructuredBuffer<uint2> Totals;
StructuredBuffer<uint2> Counts;
RWStructuredBuffer<uint2> Offsets;
RWStructuredBuffer<uint> Used;
StructuredBuffer<MeadowSite> Sites;
StructuredBuffer<uint2> Starts;
RWStructuredBuffer<float4> P;
RWStructuredBuffer<float4> N;
RWStructuredBuffer<uint> Faces;

static const uint Fine = 1, Fringe = 2, Distance = 3, Blossom = 4, Frond = 5, Shingle = 6;
static const uint Panicle = 7, Broadleaf = 8, Mugwort = 9;
static const float Tau = 6.283185307;
static const uint GroupCount = 538;
static const uint2 Capacity = uint2(1441792,1966080);

uint Scramble(uint x)
{
    x ^= x >> 16u; x *= 0x7feb352du;
    x ^= x >> 15u; x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}

float Dice(uint key, uint n)
{
    return float(Scramble(key + n * 0x9e3779b9u) >> 8) * (1. / 16777216.);
}

float2 VectorAt(float angle)
{
    float c, s;
    sincos(angle, s, c);
    return float2(c,s);
}

float4 Factors(uint pack)
{
    return float4((pack >> uint4(0,8,16,24)) & 255u) * (1. / 255.);
}

struct SiteInfo
{
    float Height;
    float2 Gradient;
    float4 Surface; // grass, wetness, rock, sediment
    float4 Habitat; // wear, cliff, forest, mown
    bool Dry;
};

SiteInfo Survey(float2 p)
{
    SiteInfo q = (SiteInfo)0;
    uint2 size = Setup[1].xy;
    if (any(size < 2u)) return q;
    float3 header = asfloat(Setup[0].xyz);
    float2 pos = (p-header.xy) / header.z;
    if (any(pos < 0.) || any(pos > float2(size - 1u))) return q;
    uint2 lo = min(uint2(pos),size-2u);
    float2 f = pos - float2(lo);
    bool lower = f.x + f.y <= 1.;
    uint i = lo.x + lo.y*size.x;
    uint4 a = Cells[lower ? i : i+size.x+1];
    uint4 b = Cells[lower ? i+1 : i+size.x];
    uint4 c = Cells[lower ? i+size.x : i+1];
    float2 w = lower ? f : 1.-f;
    float3 bary = float3(1.-w.x-w.y,w);
    float3 z = asfloat(uint3(a.x,b.x,c.x));
    q.Height = dot(z,bary);
    q.Gradient = (z.yz-z.xx) * ((lower ? 1. : -1.) / header.z);
    // Match the rendered water triangles. The unmarked dry sentinel is
    // limited to the same negative depth as the host's shoreline cutter.
    float3 depth = max(-3000., asfloat(uint3(a.y,b.y,c.y)) - z);
    q.Surface = Factors(a.z)*bary.x + Factors(b.z)*bary.y + Factors(c.z)*bary.z;
    q.Habitat = Factors(a.w)*bary.x + Factors(b.w)*bary.y + Factors(c.w)*bary.z;
    // Mown = 127, completely cleared = 255. Use the dominant corner for
    // explicit vetoes, and the continuous field for all the soft transitions.
    uint control = (bary.x>=max(w.x,w.y) ? a.w : (w.x>w.y ? b.w : c.w)) >> 24;
    q.Dry = dot(depth,bary) <= 0.001 && control < 250u;
    return q;
}

float3 NormalAt(float2 gradient)
{
    return normalize(float3(-gradient,1.));
}

// Matches the terrain shader in metres. Rotated, warped value noise avoids
// repeating parallel stripes and keeps broad colour patches through the LODs.
float MeadowHash(int2 cell)
{
    uint k=asuint(cell.x)*0x5bf03635u ^ asuint(cell.y)*0x2c1b3c6du ^ 0x165667b1u;
    k^=k>>16; k*=0x7feb352du;
    k^=k>>15; k*=0x846ca68bu;
    return float((k^(k>>16))>>8)*(1./16777216.);
}
float MeadowValue(float2 x)
{
    int2 a=int2(floor(x));
    float2 t=frac(x); t=t*t*(3.-2.*t);
    return lerp(lerp(MeadowHash(a),MeadowHash(a+int2(1,0)),t.x),
                lerp(MeadowHash(a+int2(0,1)),MeadowHash(a+int2(1,1)),t.x),t.y);
}
float MeadowGold(float2 m)
{
    float2 a=float2(.8*m.x+.6*m.y,.8*m.y-.6*m.x);
    float w=MeadowValue(a*.072+float2(11.27,34.41))-.5;
    float h=MeadowValue(m*.034+float2(.53,-.38)*w+float2(4.13,-8.27));
    float j=MeadowValue(a*.161+float2(-.35,.48)*w+float2(17.2,32.43));
    float f=MeadowValue(m*.537+float2(.67,.18)*j+float2(-21.43,9.7));
    return saturate(.5+1.22*(.58*h+.27*j+.15*f-.5));
}

uint2 SizeOf(MeadowSite item)
{
    uint type = item.Spec.y, n = item.Spec.z;
    if (type==Fine) return uint2(5,9)*n;
    if (type==Fringe) return uint2(3,3)*n;
    if (type==Distance) return uint2(6,9)*n;
    if (type==Blossom || type==Panicle) return uint2(31,33)*n;
    if (type==Frond) return uint2(92,108);
    if (type==Broadleaf) return uint2(45,108);
    if (type==Mugwort) return uint2(87,99);
    if (type==Shingle) return uint2(13,54);
    return 0;
}

MeadowSite Candidate(uint k)
{
    MeadowSite item = (MeadowSite)0;
    // 192^2 grasses, 160^2 distant bunches, 48^2 wildflowers and
    // ferns, 64^2 pockets of scree. The origin belongs to the terrain.
    uint layer = k<36864u ? 0u : k<62464u ? 1u : k<64768u ? 2u : 3u;
    uint offset = layer==0u ? 0u : layer==1u ? 36864u : layer==2u ? 62464u : 64768u;
    uint side = layer==0u ? 192u : layer==1u ? 160u : layer==2u ? 48u : 64u;
    float spacing = layer==0u ? 32. : layer==1u ? 112. : layer==2u ? 132. : 100.;
    float reach = layer==0u ? 3000. : layer==1u ? 8700. : layer==2u ? 2750. : 3100.;
    uint flags = Setup[1].w;
    bool draft = (flags & 1u)!=0u;
    if ((layer==3u && (flags & 2u)==0u) || (layer==2u && (flags & 12u)==0u)) return item;
    float4 eye = asfloat(Setup[2]);
    float4 style = asfloat(Setup[3]);
    // Work in small local centimetres. The site identity still uses the
    // absolute integer cell across cropped uploads and map extension.
    int2 anchor = asint(Setup[4].xy);
    int2 centre = int2(floor((eye.xy+float2(anchor))/spacing));
    uint n = k-offset;
    int2 cell = centre + int2(n%side,n/side) - int(side/2u);
    uint variation = layer==3u ? Setup[4].z : Setup[1].z;
    uint seed = Scramble(asuint(cell.x)*0xec129d1bu ^ asuint(cell.y)*0xaf5d2581u ^
                         variation ^ (layer*0x1bcba61bu));
    float2 jitter = .04 + .92*float2(Dice(seed,0),Dice(seed,1));
    float2 p = float2(cell*int(spacing)-anchor) + spacing*jitter;
    float2 delta = p-eye.xy;
    if (dot(delta,delta)>reach*reach) return item;
    SiteInfo q = Survey(p);
    if (!q.Dry) return item;
    float3 root = float3(p,q.Height);
    float distCm = length(root-eye.xyz);
    if (distCm>=reach) return item;
    float up = rsqrt(1.+dot(q.Gradient,q.Gradient));
    float grass = saturate(q.Surface.x), wet = q.Surface.y;
    float rock = q.Surface.z, soil = q.Surface.w, cover = q.Habitat.z;
    float wear = q.Habitat.x;
    float mown = saturate(q.Habitat.w * 2.);
    float threshold = Dice(seed,2);
    float density = eye.w*(draft ? .52 : 1.);
    float2 terrainXY = (p + float2(anchor))*.01;
    float2 family = float2(Dice(variation,9),Dice(variation,17))*47.;
    float clump = MeadowValue(terrainXY*.47+family);
    float tuft = MeadowValue(terrainXY*1.63+family.yx+clump*.38);
    float flow = .67*clump+.33*tuft;
    // Independent bands for small tussocks, worn gaps and longer grass on
    // the sheltered side of a knoll. All anchored to soil, never the eye.
    float hollow = MeadowValue(terrainXY*float2(.124,.206)+float2(7.1,29.8)+family*.93);
    float patchwork = smoothstep(.18,.78,.48*flow+.32*hollow+.2*tuft);
    float dry = saturate(.58*MeadowGold(terrainXY)+.5*(1.-wet)+.18*(Dice(seed,3)-.5)-.24*cover+.18*(flow-.5)+.21*(.5-hollow)-.064);
    float fade = 1.-smoothstep(reach*(.67+.095*Dice(seed,4)),reach,distCm);
    uint kind = 0u, parts = 1u;
    uint species = 0u;
    float height = 0.;
    float amount = 1.;
    if (layer==3u)
    {
        float chips = (.011+.39*rock+.73*soil+.067*wear)*(1.-.84*grass);
        if (threshold>=chips*(.52+flow) || up<.71 || mown>.12) return item;
        height = (1.18+7.05*pow(Dice(seed,5),3.1))*(.88+.41*rock)*fade;
        if (height<.54) return item;
        kind = Shingle;
        dry = saturate(.68*Dice(seed,6)+.32*dry);
    }
    else
    {
        if (grass<.013 || density<=.001 || style.x<=.001 || up<.62) return item;
        float access = smoothstep(.62,.91,up)*(1.-.96*q.Habitat.y);
        float accept = saturate(1.23*grass+.19*sqrt(grass)) * access;
        accept *= saturate(1.+.36*(flow-.47)-.54*wear);
        // In deep snow most of the turf is buried. A few uneven islands
        // still expose last year's straw. Keep the mask continuous on thaw.
        float winter=smoothstep(.27,.97,style.z);
        float sheltered=smoothstep(.40,.83,.66*clump+.25*tuft+.09*cover);
        accept*=saturate(1.-.7*style.z-winter*(.293-.34*sheltered));
        dry=lerp(dry,.75+.17*Dice(seed,16),.9*winter);
        float candidate = saturate(accept*density);
        if (threshold>=candidate) return item;
        float h = (.71+.54*Dice(seed,7))*(.64+.44*grass)*(.52+.85*patchwork);
        h*=lerp(1.,.75,cover)*lerp(.89,1.08,wet);
        height = h*(26.+11.8*wet)*style.x*(1.-.82*mown)*(1.-.48*style.z-.12*winter);
        if (height<2.4) return item;
        if (layer==2u)
        {
            if (mown>.13 || style.z>.35 || draft) return item;
            // Neighbouring plants share a small, irregular habitat. Taller
            // ferns occupy wet shade, broad leaves favour damp openings,
            // mugwort and seed heads favour drier ground. Flowers of the
            // same species form loose clusters interspersed with gaps.
            float patch=MeadowValue(terrainXY*.232+family.yx*.38);
            float familyMix=MeadowValue(terrainXY*.166+family+13.46);
            float shade=smoothstep(.26,.83,cover+.33*wet);
            float fern=.49*shade*smoothstep(.21,.68,wet)*smoothstep(.12,.67,1.-dry);
            float broad=(.052+.26*smoothstep(.2,.63,wet))*(1.-.63*shade)*smoothstep(.15,.61,familyMix);
            float herb=(.066+.24*smoothstep(.22,.62,dry))*(1.-.81*shade)*smoothstep(.24,.67,1.-familyMix);
            float foliage=saturate(fern+broad+herb);
            float drift=smoothstep(.37,.73,patch+.28*(clump-.5));
            float bloom=(.084+.63*drift)*(1.-.72*shade)*(1.-.73*style.y);
            float spike=(.049+.28*smoothstep(.29,.72,dry))*(1.-.61*shade)*(.73+.42*tuft);
            float chance = Dice(seed,21);
            float scatter=(chance-foliage)/max(.001,1.-foliage);
            if(chance<foliage && (flags & 8u)!=0u)
            {
                kind=chance<fern ? Frond : chance<fern+broad ? Broadleaf : Mugwort;
            }
            else if (scatter>=0. && scatter<bloom+spike && (flags & 4u)!=0u)
            {
                kind=scatter<bloom ? Blossom : Panicle;
                parts=(kind==Blossom && drift>.42 ? 2u : 1u);
                parts+=uint(Dice(seed,8)*float(4u-parts));
                float pigment=.81*familyMix+.19*Dice(seed,18);
                species=pigment<.45 ? 3u : pigment<.693 ? 4u : 5u;
            }
            else return item;
            float scale=kind==Frond?.76:kind==Broadleaf?.69:kind==Mugwort?.88:kind==Blossom?1.09:.97;
            height *= scale*(.96+.66*Dice(seed,9))*sqrt(fade);
            if (height<5.) return (MeadowSite)0;
        }
        else
        {
            float blades;
            if (layer==0u)
            {
                kind = distCm < 1000. ? Fine : Fringe;
                blades = 6.+18.*(1.-smoothstep(640.,1280.,distCm));
                // A patch and its neighbours thin together. Use a range of
                // handover distances so a hillside has no visible circular
                // boundary between individual blades and grouped tufts.
                float patch=MeadowValue(terrainXY*.128+family*.83);
                float stop=lerp(2100.,3000.,smoothstep(.16,.85,.63*patch+.24*flow+.13*Dice(seed,4)));
                fade=1.-smoothstep(stop*.57,stop,distCm);
                height*=.47+.53*sqrt(fade);
            }
            else
            {
                kind = Distance;
                // Move work from the outer ring to the handover region.
                // The upper radii here also bound the CPU capacity proof.
                float tufts=1.+(1.-smoothstep(4300.,5400.,distCm))
                              +(1.-smoothstep(3400.,4600.,distCm))
                              +(1.-smoothstep(2800.,4100.,distCm))
                              +(1.-smoothstep(2200.,3700.,distCm));
                blades=(draft ? min(2.,tufts) : tufts)*smoothstep(1100.,2300.,distCm);
                height *= 1.02;
            }
            amount=blades*fade*(.73+.27*Dice(seed,10))*saturate(.73+.34*density);
            if (amount<.06) return (MeadowSite)0;
            parts=uint(ceil(amount));
        }
    }
    item.Place=float4(root,height);
    item.Bed=float4(q.Gradient,dry,amount);
    item.Spec=uint4(seed,kind,parts,kind==Blossom ? species : mown>.53 || height<10. ? 1u : 0u);
    return item;
}

// One count per work group plus exact local offsets. Prefix order is stable
// even when many cells disappear at a wet edge or after an edit.
groupshared uint2 Scan[128];
[numthreads(128,1,1)]
void Sow(uint tid:SV_DispatchThreadID,uint lane:SV_GroupIndex,uint3 group:SV_GroupID)
{
    MeadowSite item = Candidate(tid);
    uint2 need = SizeOf(item);
    Scan[lane] = need;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint s=1u;s<128u;s<<=1u)
    {
        uint2 left = lane>=s ? Scan[lane-s] : uint2(0,0);
        GroupMemoryBarrierWithGroupSync();
        Scan[lane] += left;
        GroupMemoryBarrierWithGroupSync();
    }
    item.Local=Scan[lane]-need;
    Work[tid]=item;
    if(lane==127u) Totals[group.x]=Scan[lane];
}

[numthreads(1,1,1)]
void CountMeadow()
{
    uint2 total=0;
    [loop] for(uint i=0;i<GroupCount;++i)
    {
        Offsets[i]=total;
        total+=Counts[i];
    }
    Used[0]=all(total<=Capacity) ? total.y : 0u;
}

// Class and dry-season colour share the first UV. Keep each triangle within
// one integer bucket. UV.y anchors wind at the root and darkens the collar.
float Dye(uint kind, float dry)
{
    return float(kind)+.1+.8*saturate(dry);
}

void Corner(uint i, float3 xyz, float3 normal, float colour, float stem)
{
    P[i]=float4(xyz,colour);
    N[i]=float4(normal,stem);
}
void Face(uint i, uint a, uint b, uint c)
{
    Faces[i]=a; Faces[i+1u]=b; Faces[i+2u]=c;
}
void Ribbon(inout uint2 cursor, float3 a, float3 b, float3 c, float3 side,
            float width, float3 normal, float tint, float curve)
{
    uint v=cursor.x, i=cursor.y;
    // The last curved silhouette converges to the straight blade's edges
    // and normal before the second row of vertices disappears.
    float3 left=normalize(normal-.145*side*curve), right=normalize(normal+.145*side*curve);
    float span=width*(.50+.19*curve);
    Corner(v,   a-side*width,     left, tint,0.);
    Corner(v+1, a+side*width,     right,tint,0.);
    Corner(v+2, b-span*side, left, tint,.5);
    Corner(v+3, b+span*side, right,tint,.5);
    Corner(v+4, c,normalize(normal+float3(0,0,.28*curve)),tint,1.);
    Face(i,  v,v+2,v+1);
    Face(i+3,v+2,v+3,v+1);
    Face(i+6,v+2,v+4,v+3);
    cursor+=uint2(5,9);
}

void Taper(inout uint2 cursor,float3 a,float3 b,float3 c,float3 normal,float tint,float low,float high)
{
    uint v=cursor.x;
    Corner(v,  a,normal,tint,low);
    Corner(v+1,b,normal,tint,low);
    Corner(v+2,c,normal,tint,high);
    Face(cursor.y,v,v+2,v+1);
    cursor+=uint2(3,3);
}

void MeadowGrass(MeadowSite site, uint2 base)
{
    uint seed=site.Spec.x;
    float3 centre=site.Place.xyz;
    float range=length(centre-asfloat(Setup[2].xyz));
    float angle=Dice(seed,11)*Tau;
    float widen=smoothstep(590.,1510.,range);
    float bend=1.-smoothstep(640.,1000.,range);
    float3 up=NormalAt(site.Bed.xy);
    float2 soilXY=(centre.xy+float2(asint(Setup[4].xy)))*.01;
    float lean=MeadowValue(soilXY*.59+float2(12.53,7.19));
    float2 downhill=up.xy;
    float2 sweep=VectorAt(1.74+1.83*lean)*(.14+.18*lean)+.18*downhill;
    [loop] for(uint n=0;n<site.Spec.z;n++)
    {
        uint key=Scramble(seed+n*0x5021b467u);
        float2 radial=VectorAt(angle+float(n)*2.39996+.52*Dice(key,1));
        float2 dir=VectorAt(angle+float(n)*2.39996+1.32*(Dice(key,2)-.5));
        float3 side=float3(-dir.y,dir.x,0.);
        float3 normal=normalize(.66*up+float3(dir*lerp(.32,.21,widen),.42));
        float3 root=centre;
        float2 offset=radial*18.7*sqrt(Dice(key,3));
        SiteInfo q=Survey(root.xy+offset);
        if(q.Dry && q.Surface.x>.012 && dot(q.Gradient,q.Gradient)<1.6)
        {
            root.xy+=offset;
            root.z=q.Height;
        }
        root.z-=min(1.35,.09*site.Place.w);
        float edge=saturate(site.Bed.w-float(n));
        float height=site.Place.w*(.61+.67*Dice(key,4))*(.59+.41*edge);
        float width=lerp(.51,1.15,Dice(key,5)) * lerp(.91,1.72,widen);
        width*=max(.026,edge)*clamp(height*.091,.41,1.);
        float2 bow=dir*(.12+.59*Dice(key,6))+sweep*(.94-.38*Dice(key,7));
        normal=normalize(normal+float3(sweep*.68,0.));
        float3 tip=root+height*float3(bow,1.);
        float tint=Dye(site.Spec.w!=0u?9u:0u,site.Bed.z+.27*(Dice(key,7)-.5));
        if(site.Spec.y==Fine)
        {
            float3 middle=root+height*float3(bow*(.50-.34*bend),.5+.107*bend);
            Ribbon(base,root,middle,tip,side,width,normal,tint,bend);
        }
        else Taper(base,root-side*width,root+side*width,tip,normal,tint,0.,1.);
    }
}

// A nearly edge-on, wide single triangle reads as a black tooth. Each
// distant tuft instead has a narrow triangular base, three divergent tips,
// predominantly upward normals and a soft falloff into the ground colour.
void Rosettes(MeadowSite site, uint2 base)
{
    uint seed=site.Spec.x;
    float spin=Dice(seed,11)*Tau;
    [loop] for(uint j=0u;j<site.Spec.z;++j)
    {
        uint key=Scramble(seed+j*0x656141a3u);
        float3 root=site.Place.xyz;
        float2 offset=VectorAt(spin+j*2.39996+.58*Dice(key,2))*(11.+43.*Dice(key,3));
        SiteInfo ground=Survey(root.xy+offset);
        float2 slope=site.Bed.xy;
        if(ground.Dry && ground.Surface.x>.012 && dot(ground.Gradient,ground.Gradient)<1.6)
        {
            root.xy+=offset;
            root.z=ground.Height;
            slope=ground.Gradient;
        }
        float edge=saturate(site.Bed.w-float(j));
        float radius=(2.58+1.54*Dice(key,7))*max(.025,edge)*saturate(site.Place.w*.074);
        float height=site.Place.w*(.45+.55*edge);
        float orient=Dice(key,10)*Tau;
        float tint=Dye(10u,site.Bed.z+.09*(Dice(key,5)-.5));
        root.z-=min(1.2,.09*height);
        float3 normal=normalize(NormalAt(slope)+float3(0.,0.,.34));
        [unroll] for(uint k=0u;k<3u;++k)
        {
            float angle=orient+float(k)*(Tau/3.);
            float2 skirt=radius*VectorAt(angle);
            float2 dir=VectorAt(angle+Tau/6.+.39*(Dice(key,13+k)-.5));
            float3 tip=root+height*float3(dir*(.24+.48*Dice(key,16+k)),.53+.46*Dice(key,19+k));
            Corner(base.x+k,root+float3(skirt,dot(skirt,slope)),normal,tint,0.);
            Corner(base.x+3u+k,tip,normalize(normal+float3(.11*dir,0.)),tint,1.);
            Face(base.y+3u*k,base.x+k,base.x+3u+k,base.x+(k+1u)%3u);
        }
        base+=uint2(6u,9u);
    }
}

// In moist openings, groups of white, golden and violet wildflowers. In
// drier pockets the same stem and leaves carry seven staggered spikelets.
void Flowers(MeadowSite site, uint2 base)
{
    uint kind = site.Spec.w;
    bool seeds=site.Spec.y==Panicle;
    [loop] for(uint k=0;k<site.Spec.z;k++)
    {
        uint key=Scramble(site.Spec.x+k*0xb5297a4du);
        float2 dir=VectorAt(Dice(key,1)*Tau);
        float3 across=float3(-dir.y,dir.x,0.);
        float3 root=site.Place.xyz-float3(0,0,1.1);
        float height=site.Place.w*(1.02+.35*Dice(key,2));
        float3 axis=float3(dir*(.18+.26*Dice(key,3)),1.);
        float3 tip=root+height*axis;
        float3 normal=normalize(float3(dir*.45,1.));
        float stem=Dye(1u,site.Bed.z);
        float3 side=(seeds?.13:.18)*across;
        uint v=base.x;
        Corner(v,root-side,normal,stem,0.);
        Corner(v+1,root+side,normal,stem,0.);
        Corner(v+2,tip-.7*side,normal,stem,1.);
        Corner(v+3,tip+.7*side,normal,stem,1.);
        Face(base.y,v,v+2,v+1);
        Face(base.y+3,v+2,v+3,v+1);
        base+=uint2(4,6);
        [unroll] for(uint leaf=0;leaf<2;leaf++)
        {
            float3 a=root+axis*(height*(.19+.19*leaf));
            float3 blade=a+height*((leaf==0u?.19:-.19)*across+float3(0,0,.14));
            float3 stout=float3(dir,0)*(height*.032);
            Taper(base,a-stout,a+stout,blade,normal,stem,.19+.19*leaf,.33+.19*leaf);
        }
        if(seeds)
        {
            float lengthCm=clamp(.145*height,2.3,10.2);
            [unroll] for(uint s=0u;s<7u;s++)
            {
                float row=float(s)/6.;
                float3 turn=across*((s&1u)==0u?1.:-1.);
                float3 stalk=tip-axis*lengthCm*(1.-row);
                float3 awn=stalk+lengthCm*(axis*.37+turn*(.11+.15*Dice(key,24+s)));
                float3 splay=turn*lengthCm*(.081-.044*row);
                float v0=1.-(1.-row)*lengthCm/height;
                Taper(base,stalk-splay,stalk+splay,awn,normal,Dye(8u,site.Bed.z+.18*Dice(key,13+s)),
                      v0,saturate(v0+.37*lengthCm/height));
            }
            continue;
        }
        float radius=clamp(.059*height,1.28,3.45);
        float start=Dice(key,4)*Tau;
        float centre=Dye(6u,Dice(key,7));
        [unroll] for(uint j=0;j<6;j++)
        {
            float2 r=VectorAt(start+float(j)*(Tau/6.));
            float cup=kind==4u?.54:kind==5u?.36:.17;
            float3 mid=tip+float3(r,cup+dot(r,dir)*.26)*radius*(.83+.26*Dice(key,26+j));
            float3 halfWidth=float3(-r.y,r.x,0.)*radius*(kind==3u?.35:.44);
            Taper(base,mid-halfWidth,mid+halfWidth,tip,normal,Dye(kind,Dice(key,15+j)),1.,1.);
        }
        float3 eye=tip+float3(0,0,radius*.22);
        Taper(base,eye+radius*float3(-.34,-.19,0),eye+radius*float3(.34,-.19,0),
              eye+radius*float3(0,.38,0),normal,centre,1.,1.);
    }
}

void Fern(MeadowSite site,uint2 base)
{
    float3 root=site.Place.xyz-float3(0,0,1.4);
    [unroll] for(uint i=0;i<4;i++)
    {
        uint seed=Scramble(site.Spec.x+i*0x656141a3u);
        float2 dir=VectorAt(.5*Tau*float(i)*.5+.57*Dice(seed,14)+Tau*Dice(site.Spec.x,3));
        float3 side=float3(-dir.y,dir.x,0.);
        float3 normal=normalize(float3(-dir*.32,1.));
        float h=site.Place.w*(.63+.59*Dice(seed,3));
        float3 mid=root+h*float3(dir*.34,.68);
        float3 tip=root+h*float3(dir*.92,.76);
        float tint=Dye(2u,.04+.23*site.Bed.z+.04*Dice(seed,1));
        Ribbon(base,root,mid,tip,side,.015*h,normal,tint,1.);
        [unroll] for(uint pairId=0;pairId<3;pairId++)
        {
            float t=.30+.23*float(pairId);
            float3 p=t<.5?lerp(root,mid,t*2.):lerp(mid,tip,(t-.5)*2.);
            float3 along=normalize(t<.5?mid-root:tip-mid);
            [unroll] for(uint s=0;s<2;s++)
            {
                float3 end=p+h*(side*(s?.20:-.20)*(1.15-.26*pairId)+along*.163);
                float3 width=along*(.076*h);
                Taper(base,p-width,p+width,end,normal,tint,t,t+.12);
            }
        }
    }
}

// Nine unequal, folded leaves. The outer whorl lies along the slope and
// the inner whorl turns upwards. A raised central ridge splits both sides.
void GroundRosette(MeadowSite site,uint2 base)
{
    float3 root=site.Place.xyz-float3(0.,0.,.78);
    float spin=Tau*Dice(site.Spec.x,13);
    float3 up=NormalAt(site.Bed.xy);
    [loop] for(uint leaf=0u;leaf<9u;++leaf)
    {
        uint key=Scramble(site.Spec.x+leaf*0x1bcba61bu);
        float t=float(leaf)*.125;
        float2 dir=VectorAt(spin+2.39996*leaf+.43*Dice(key,1));
        float2 across=float2(-dir.y,dir.x);
        float3 side=float3(across,clamp(dot(across,site.Bed.xy),-.57,.57));
        float3 along=float3(dir,clamp(dot(dir,site.Bed.xy),-.63,.63));
        float size=site.Place.w*(.65+.45*Dice(key,2));
        float3 reach=along*size*(1.03-.72*t);
        float lift=size*(.16+.52*t+.14*Dice(key,3));
        float3 middle=root+.54*reach+float3(0.,0.,lift*.71+.12*size);
        float3 tip=root+reach+float3(0.,0.,lift);
        float3 span=side*size*(.124+.073*Dice(key,4));
        float3 normal=normalize(up+float3(-.29*dir, .35));
        float tint=Dye(2u,.39+.12*site.Bed.z+.08*Dice(key,7));
        uint v=base.x;
        Corner(v,root,up,tint,0.);
        Corner(v+1u,middle-span,normalize(normal-.34*side),tint,.39);
        Corner(v+2u,middle+float3(0.,0.,size*.064),normal,tint,.39);
        Corner(v+3u,middle+span,normalize(normal+.34*side),tint,.39);
        Corner(v+4u,tip,normalize(up+.23*along),tint,.78);
        Face(base.y,v,v+1u,v+2u);
        Face(base.y+3u,v,v+2u,v+3u);
        Face(base.y+6u,v+1u,v+4u,v+2u);
        Face(base.y+9u,v+2u,v+4u,v+3u);
        base+=uint2(5u,12u);
    }
}

// Dry, open patches carry taller branching herbs between the fine blades.
// Eight alternating offsets taper from the large basal leaves to
// the narrow tips. Shared stem parameters keep the leaves attached in wind.
void FieldHerb(MeadowSite site,uint2 base)
{
    float3 root=site.Place.xyz-float3(0.,0.,1.1);
    float spin=Tau*Dice(site.Spec.x,2);
    [loop] for(uint j=0u;j<3u;++j)
    {
        uint key=Scramble(site.Spec.x+j*0x5021b467u);
        float2 dir=VectorAt(spin+j*(Tau/3.)+.42*Dice(key,3));
        float3 across=float3(-dir.y,dir.x,0.);
        float h=site.Place.w*(.73+.37*Dice(key,5));
        float3 middle=root+float3(.22*dir,.49)*h;
        float3 tip=root+float3(.31*dir,1.)*h;
        float tint=Dye(2u,.65+.18*site.Bed.z+.13*Dice(key,1));
        float3 normal=normalize(float3(.21*dir,1.));
        Ribbon(base,root,middle,tip,across,.011*h,normal,tint,1.);
        [loop] for(uint k=0u;k<8u;++k)
        {
            float u=.136+.101*float(k);
            float3 p=u<.5?lerp(root,middle,2.*u):lerp(middle,tip,2.*u-1.);
            float signSide=(k&1u)==0u?1.:-1.;
            float3 arm=signSide*across+float3(dir*(Dice(key,6+k)-.33),.38+.47*u);
            float size=h*(.266-.17*u)*(.88+.26*Dice(key,16+k));
            float3 width=normalize(cross(arm,normal))*(.29*size);
            Taper(base,p-width,p+width,p+size*arm,
                  normalize(normal-.09*arm),tint,u,min(.98,u+.14));
        }
    }
}

// Six-sided bevelled scree, cut from a tilted local frame. The irregular
// foot extends below grade. Radius, strata tint and anisotropy vary per chip.
void Stone(MeadowSite site,uint2 base)
{
    uint v=base.x;
    float r=site.Place.w;
    uint seed=site.Spec.x;
    float3 up=NormalAt(site.Bed.xy);
    float3 tangent=normalize(cross(float3(0,1,0),up));
    float3 bitangent=cross(up,tangent);
    float heading=Dice(seed,4)*Tau;
    float2 direction=VectorAt(heading);
    float3 a=tangent*direction.x+bitangent*direction.y;
    float3 b=cross(up,a);
    float thick=.30+.45*Dice(seed,6);
    float bias=.52+.44*Dice(seed,8);
    float tint=Dye(7u,site.Bed.z);
    float3 p=site.Place.xyz;
    Corner(v+12,p+r*(up*thick+a*(Dice(seed,10)-.5)*.36),up,tint,1.);
    [unroll] for(uint k=0;k<6;k++)
    {
        float2 ray=VectorAt((k+(Dice(seed,k+14)-.5)*.42)*(Tau/6.));
        float3 d=(a*ray.x+b*(ray.y*bias))*(.77+.33*Dice(seed,k+23));
        Corner(v+k,p+r*(d-up*.47),normalize(d+up*.18),tint,.0);
        float h=thick*(.51+.37*Dice(seed,k+31));
        Corner(v+6+k,p+r*(d*(.57+.35*Dice(seed,k+37))+up*h),normalize(d+up*.83),tint,.67);
        uint next=(k+1u)%6u;
        uint j=base.y+k*9u;
        Face(j,v+k,v+6+k,v+next);
        Face(j+3,v+next,v+6+k,v+6+next);
        Face(j+6,v+6+k,v+12,v+6+next);
    }
}

[numthreads(128,1,1)]
void Bend(uint tid:SV_DispatchThreadID,uint3 group:SV_GroupID)
{
    MeadowSite site=Sites[tid];
    uint kind=site.Spec.y;
    if(kind==0u)return;
    uint2 start=Starts[group.x]+site.Local;
    if(any(start+SizeOf(site)>Capacity))return;
    if(kind==Fine || kind==Fringe) MeadowGrass(site,start);
    else if(kind==Distance) Rosettes(site,start);
    else if(kind==Blossom || kind==Panicle) Flowers(site,start);
    else if(kind==Frond) Fern(site,start);
    else if(kind==Broadleaf) GroundRosette(site,start);
    else if(kind==Mugwort) FieldHerb(site,start);
    else Stone(site,start);
}
