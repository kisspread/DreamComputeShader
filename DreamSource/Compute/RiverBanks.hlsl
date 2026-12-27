// Five output streams share the same chart and local exclusion tests. A candidate's
// random sequence is independent of the number of accepted candidates upstream.
struct DreamInstance { float4 Position; float4 Rotation; float4 Scale; };
struct BankSite {
    float4 BottomRadius;
    float4 Profile; // kind, reference water height, deterministic variation, height/radius
};

StructuredBuffer<uint4> Rules;  // intervals, columns, global first row, seed / preset, density * 1000, sites, exclusions
StructuredBuffer<float4> Bed;   // local XYZ in centimetres, signed depth
StructuredBuffer<float> Mask;
StructuredBuffer<BankSite> Anchors;
StructuredBuffer<float4> Reserve;
RWStructuredBuffer<DreamInstance> Chips;
RWStructuredBuffer<DreamInstance> Rush;
RWStructuredBuffer<DreamInstance> Tufts;
RWStructuredBuffer<DreamInstance> Coppice;
RWStructuredBuffer<BankSite> Blocks;

static const float Tau = 6.283185307;

uint MixBits(uint x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    return x ^ (x >> 16);
}

float Dice(uint s, uint stream)
{
    return float(MixBits(s + stream * 0x9e3779b9u) >> 8) * (1. / 16777216.);
}

float2 UnitVector(float angle)
{
    float sn, cs;
    sincos(angle, sn, cs);
    return float2(cs, sn);
}

DreamInstance Plant(float3 position, float3 scale, float3 N, float spin)
{
    // Rotate on the bed normal, then lean upright for emergent vegetation.
    float4 q = normalize(float4(-N.y, N.x, 0., 1.+N.z));
    float2 angle = UnitVector(spin*.5);
    DreamInstance row;
    row.Position = float4(position, 1.);
    row.Rotation = float4(q.x*angle.x + q.y*angle.y, q.y*angle.x - q.x*angle.y, q.w*angle.y, q.w*angle.x);
    row.Scale = float4(scale, 0.);
    return row;
}

bool Occupied(float2 p, float margin)
{
    [loop] for (uint i=0; i<Rules[1].w; ++i) {
        float4 stone=Reserve[i];
        float2 dr=p-stone.xy;
        if (dot(dr,dr)<(stone.w+margin)*(stone.w+margin)) return true;
    }
    return false;
}

// Locate the outermost wetted contour from the bank inwards. A dry row or a
// channel that fills the entire sample window cannot host a free bank.
float Shore(uint row, int side)
{
    uint cols=Rules[0].y;
    uint first=row*cols + (side>0 ? cols-1 : 0);
    float last=Bed[first].w;
    if (last>0.) return -1.;
    [loop] for (uint j=1; j<cols; ++j) {
        uint k=uint(int(first)-int(j)*side);
        float d=Bed[k].w;
        if (d>0.) {
            float cut=float(j)-d/max(.00001,d-last);
            return side>0 ? float(cols-1)-cut : cut;
        }
        last=d;
    }
    return -1.;
}

struct Probe { float4 Site; float3 Normal; float Allowed; };

Probe Place(uint row, float r, float k)
{
    Probe result=(Probe)0;
    uint cols=Rules[0].y;
    if (k<0. || k>float(cols-1)) return result;
    uint col=min(uint(k),cols-2);
    uint i=row*cols+col;
    float f=k-float(col);
    // Conservative corner mask prevents a footprint from leaking onto a bridge,
    // into a manually erased strip or through the roof of a buried reach.
    float permit=min(min(Mask[i],Mask[i+1]),min(Mask[i+cols],Mask[i+cols+1]));
    if (permit<.5) return result;
    float4 a=Bed[i], b=Bed[i+1], c=Bed[i+cols], d=Bed[i+cols+1];
    float3 ds=lerp(c.xyz-a.xyz,d.xyz-b.xyz,f);
    float3 dt=lerp(b.xyz-a.xyz,d.xyz-c.xyz,r);
    float3 n=cross(ds,dt);
    if (n.z<=.42*length(n)) return result;
    result.Normal=normalize(n);
    result.Site=lerp(lerp(a,b,f),lerp(c,d,f),r);
    result.Allowed=permit;
    return result;
}

void Stamp(uint i)
{
    DreamInstance pebbles=(DreamInstance)0, stems=(DreamInstance)0;
    BankSite block=(BankSite)0;
    if (i<Rules[1].z) {
        BankSite site=Anchors[i];
        uint kind=uint(site.Profile.x);
        float3 p=site.BottomRadius.xyz;
        float r=site.BottomRadius.w;
        float spin=Tau*site.Profile.z;
        // A hand-placed rock uses the exact same base and scale as the water obstacle.
        if (kind==0u) block=site;
        if (kind==1u) pebbles=Plant(p,clamp(r/14.,.68,3.2)*float3(1.,1.,.88),float3(0,0,1),spin);
        if (kind==2u) stems=Plant(p,clamp(r/26.,.65,1.75)*float3(1.,1.,1.),float3(0,0,1),spin);
    }
    Chips[9216+i]=pebbles;
    Rush[2048+i]=stems;
    Blocks[128+i]=block;
}

[numthreads(64,1,1)]
void PlaceBanks(uint3 gid:SV_DispatchThreadID)
{
    uint i=gid.x;
    if (i>=1024u) { if (i<1152u) Stamp(i-1024u); return; }
    uint row=i>>1, bank=i&1u, cols=Rules[0].y;
    int side=bank==1u ? 1 : -1;
    bool slab=(row&7u)==0u;
    uint slabId=(row>>3)*2+bank;
    if (slab) Blocks[slabId]=(BankSite)0;
    [unroll] for (uint j=0; j<2; ++j) Rush[2*i+j]=(DreamInstance)0;
    Coppice[i]=(DreamInstance)0;
    [unroll] for (uint j=0; j<4; ++j) Tufts[4*i+j]=(DreamInstance)0;
    [unroll] for (uint j=0; j<9; ++j) Chips[9*i+j]=(DreamInstance)0;
    if (row>=Rules[0].x || Rules[1].y==0u) return;

    float a=Shore(row,side), b=Shore(row+1,side);
    if (a<0. || b<0.) return;
    uint mid=row*cols+(cols>>1);
    float cell=length(Bed[mid].xy-Bed[mid-1].xy);
    if (cell<.5 || abs(b-a)*cell>275.) return;
    uint preset=Rules[1].x;
    uint s=MixBits(Rules[0].w ^ (2*(Rules[0].z+row)+bank)*0x811c9dc5u);
    float2 centre=lerp(Bed[mid].xy,Bed[mid+cols].xy,.5);
    // Evaluate metre-scale patch fields on the bank, not at the river centre.
    // Alternating stone bars and emergent stands break the continuous outline.
    float2 p=lerp(centre,Bed[row*cols+uint(a)].xy,.78)+float(side)*float2(143.,81.);
    float phase=Dice(Rules[0].w,1)*Tau;
    float swath=.5+.29*sin(dot(p,float2(.0075,.0047))+phase)
                  +.23*cos(dot(p,float2(.0029,-.0102))-phase)+.09*sin(dot(p,float2(.0163,.019)));
    float bar=smoothstep(.22,.75,swath);
    float rushBed=smoothstep(.32,.77,1.-swath+.12*sin(p.x*.012+phase));
    float thicket=smoothstep(.39,.79,.5+.28*sin(dot(p,float2(.0079,-.0031))-phase)
                                     +.25*cos(dot(p,float2(.012,.0155))+phase));
    float density=min(3.,.001*float(Rules[1].y));
    // Stream: more fractured rock. Meander: emergent beds and willows.
    // Town: sparse, with room for structures. Canal: mostly managed margins.
    float gravel=density*(preset==0 ? 1.28 : preset==1 ? .98 : preset==2 ? .71 : .26);
    float verge=density*(preset==0 ? .82 : preset==1 ? 1. : preset==2 ? .69 : .28);

    [loop] for (uint j=0; j<9; ++j) {
        float r=.035+.93*Dice(s,10*j);
        float away=j<3 ? -27.+(float(j)+Dice(s,10*j+1))*28. :
            -12.+(float(j-3u)+Dice(s,10*j+1))*(15.+15.*bar);
        Probe hit=Place(row,r,lerp(a,b,r)+side*away/cell);
        float take=gravel*hit.Allowed*(j<3 ? .28+.55*bar : .025+.64*bar*bar);
        if (Dice(s,10*j+2)<take && hit.Site.w>-115. && hit.Site.w<37. && !Occupied(hit.Site.xy,3.)) {
            float size=Dice(s,10*j+3);
            float scale=.53+(1.36+.58*bar)*size*size;
            float3 stretch=scale*float3(.74+.73*Dice(s,10*j+4),1.,.62+.74*Dice(s,10*j+5));
            Chips[9*i+j]=Plant(hit.Site.xyz-hit.Normal*(.52*scale),stretch,hit.Normal,Dice(s,10*j+6)*Tau);
        }
    }

    [unroll] for (uint j=0;j<2;++j) {
        uint t=100+8*j;
        float r=.09+.83*Dice(s,t);
        float away=-12.+(float(j)+Dice(s,t+1))*45.;
        Probe reed=Place(row,r,lerp(a,b,r)+side*away/cell);
        if (reed.Allowed>.5 && reed.Site.w>-42. && reed.Site.w<23. && reed.Normal.z>.69 &&
            Dice(s,t+2)<verge*(.015+.71*rushBed) && !Occupied(reed.Site.xy,16.)) {
            float scale=.56+.9*Dice(s,t+3);
            Rush[2*i+j]=Plant(reed.Site.xyz,scale*float3(1.14,1.,.77+.54*Dice(s,t+4)),
                              float3(0,0,1),Dice(s,t+5)*Tau);
        }
    }

    [loop] for (uint k=0;k<4;++k) {
        float u=.08+.85*Dice(s,120+5*k);
        float away=38.+(float(k)+Dice(s,121+5*k))*69.;
        Probe tuft=Place(row,u,lerp(a,b,u)+side*away/cell);
        if (tuft.Allowed>.5 && tuft.Site.w<2. && tuft.Normal.z>.57 &&
            Dice(s,122+5*k)<verge*(.17+.59*rushBed+.17*thicket) && !Occupied(tuft.Site.xy,12.)) {
            float scale=.64+1.29*Dice(s,123+5*k);
            float3 up=normalize(lerp(float3(0,0,1),tuft.Normal,.38));
            Tufts[4*i+k]=Plant(tuft.Site.xyz,scale*float3(1.13,1.2,.84),up,Dice(s,124+5*k)*Tau);
        }
    }

    float r=.08+.81*Dice(s,151);
    Probe shrub=Place(row,r,lerp(a,b,r)+side*(154.+185.*Dice(s,152))/cell);
    if (shrub.Allowed>.5 && shrub.Site.w<-8. && shrub.Normal.z>.77 &&
        Dice(s,153)<verge*(.008+.58*thicket*thicket) && !Occupied(shrub.Site.xy,52.)) {
        float scale=.51+Dice(s,154)*1.28;
        Coppice[i]=Plant(shrub.Site.xyz,scale*float3(1.24,1.,.63+.52*Dice(s,156)),
                         float3(0,0,1),Dice(s,155)*Tau);
    }

    if (slab && preset!=3 && Dice(s,160)<gravel*(.33+.62*bar)) {
        r=.14+.72*Dice(s,161);
        float radius=lerp(19.,71.,Dice(s,162));
        Probe toe=Place(row,r,lerp(a,b,r)+side*(radius+11.+58.*Dice(s,163))/cell);
        if (toe.Allowed>.5 && toe.Site.w<0. && !Occupied(toe.Site.xy,radius+6.)) {
            BankSite rock;
            rock.BottomRadius=float4(toe.Site.xyz-float3(0,0,.18*radius),radius);
            rock.Profile=float4(3.,toe.Site.z+toe.Site.w,Dice(s,164),.42+.59*Dice(s,165));
            Blocks[slabId]=rock;
        }
    }
}

StructuredBuffer<BankSite> Sites;
RWStructuredBuffer<uint2> Ranges;
RWStructuredBuffer<uint> Used;
groupshared uint Prefix[256];

// One scan gives a compact, stable offset for each rock. There is no append-order
// dependency and no host readback for the indexed draw count.
[numthreads(256,1,1)]
void PlanStones(uint lane:SV_GroupIndex)
{
    BankSite site=Sites[lane];
    uint count=site.BottomRadius.w>0. ? (site.Profile.x==0. ? 10u : 7u)+uint(3.*frac(site.Profile.z*3.47)) : 0u;
    Prefix[lane]=count;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint stepSize=1u; stepSize<256u; stepSize<<=1u) {
        uint carry=lane>=stepSize ? Prefix[lane-stepSize] : 0u;
        GroupMemoryBarrierWithGroupSync();
        Prefix[lane]+=carry;
        GroupMemoryBarrierWithGroupSync();
    }
    Ranges[lane]=uint2(Prefix[lane]-count,count);
    if(lane==255u) Used[0]=24u*Prefix[lane];
}

StructuredBuffer<uint2> Plan;
RWStructuredBuffer<float4> Points;
RWStructuredBuffer<float4> Shading;
RWStructuredBuffer<uint> Faces;

float3 Rim(BankSite rock,uint lane,uint n,uint band)
{
    uint root=MixBits(uint(rock.Profile.z*16777215.));
    uint s=MixBits(root+13u*lane);
    float2 axis=UnitVector(rock.Profile.z*Tau);
    float2 radial=UnitVector((float(lane)+.46*(Dice(s,0)-.5))*Tau/n);
    float r=rock.BottomRadius.w;
    float h=rock.Profile.w*r;
    // Split across bedding planes. The same radial coordinate is used down the
    // entire face, so a cleft in the top of the rock continues below the water.
    float2 lean=UnitVector(Tau*Dice(root,1));
    float angle=dot(radial,lean);
    float rounded=Dice(root,2);
    float tilt=(.065+.16*Dice(root,3))*angle;
    float chip=(Dice(s,1)-.5)*.18;
    float waist=.31+tilt*.66+chip*.94;
    float shoulder=.68+tilt*.75+chip*.74;
    float cap=min(.992,.92+tilt*.56+chip*.62);
    float z=band==0u ? -.27+chip : band==1u ? waist : band==2u ? shoulder : cap;
    float spread=band==0u ? .83 : band==1u ? 1. :
                 band==2u ? .79+.18*rounded : .29+.41*Dice(root,4);
    float2 v=radial*spread*(.87+.24*Dice(s,2));
    float aspect=Dice(root,5);
    v*=rock.Profile.x==0. ? float2(1.+.18*aspect,1.-.18*aspect) :
                            float2(1.17+.24*aspect,.74-.22*aspect);
    v+=lean*(z-.3)*.21;
    // Intersect with two nonparallel planes instead of shrinking circular
    // rings uniformly. The second plane leaves an oblique exposed face.
    float2 flank=float2(-lean.y,lean.x);
    v-=lean*max(0.,dot(lean,v)+.45*z-(.95+.26*Dice(root,6)));
    v-=flank*max(0.,dot(flank,v)+.36*z-(.84+.24*Dice(root,7)));
    float2 offset=axis*v.x+float2(-axis.y,axis.x)*v.y;
    return rock.BottomRadius.xyz+float3(r*offset,h*z);
}

void Facet(uint v,uint i,float3 a,float3 b,float3 c,float3 d,bool quad,float level,float pigment)
{
    float3 n=cross(b-a,c-a);
    n=n*rsqrt(max(dot(n,n),.000001));
    Points[v]=float4(a,pigment);
    Points[v+1]=float4(b,pigment);
    Points[v+2]=float4(c,pigment);
    Shading[v]=float4(n,a.z-level);
    Shading[v+1]=float4(n,b.z-level);
    Shading[v+2]=float4(n,c.z-level);
    // UE draws clockwise front faces.
    Faces[i]=v; Faces[i+1]=v+2; Faces[i+2]=v+1;
    if(quad) {
        Points[v+3]=float4(d,pigment);
        Shading[v+3]=float4(n,d.z-level);
        Faces[i+3]=v; Faces[i+4]=v+3; Faces[i+5]=v+2;
    }
}

[numthreads(64,1,1)]
void CutStones(uint3 gid:SV_DispatchThreadID)
{
    uint id=gid.x/12, k=gid.x%12;
    if(id>=256u)return;
    uint2 section=Plan[id];
    uint n=section.y;
    if(k>=n)return;
    BankSite rock=Sites[id];
    uint j=(k+1u)%n, v=18u*(section.x+k), i=24u*(section.x+k);
    float level=rock.Profile.y;
    uint seed=MixBits(uint(rock.Profile.z*16777215.));
    float pigment=.10+.8*Dice(seed,8)+.17*(Dice(seed,12+k)-.5);
    float3 a=Rim(rock,k,n,0), b=Rim(rock,j,n,0);
    float3 base=rock.BottomRadius.xyz;
    float h=rock.Profile.w*rock.BottomRadius.w;
    Facet(v,i,base-float3(0,0,.18*h),b,a,a,false,level,pigment);
    [unroll] for(uint band=1;band<=3;++band){
        float3 c=Rim(rock,j,n,band), d=Rim(rock,k,n,band);
        float seam=.21*(Dice(seed,30+band)-.5);
        Facet(v+3+4*(band-1),i+3+6*(band-1),a,b,c,d,true,level,pigment+seam);
        a=d; b=c;
    }
    Facet(v+15,i+21,base+float3(0,0,h),a,b,b,false,level,pigment);
}
