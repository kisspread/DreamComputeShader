// CPU sites use local centimetres. A.xyz anchors the site at its base, A.w is
// the site kind. B.xyz contains full dimensions and B.w is its yaw in radians.
// The mesh kit has a centred 100 cm reference box; all instance rows are local.
struct TownSite { float4 A; float4 B; float4 C; float4 D; };
struct DreamInstance { float4 Position; float4 Rotation; float4 Scale; };
cbuffer DreamGlobals { uint4 WorkOrigin; uint4 WorkExtent; float Growth; };
StructuredBuffer<TownSite> Sites;

static const uint HOUSE = 1, SUPPORT = 2, PLATFORM = 3, STAIR = 4, WALL = 5;
static const uint ROAD = 6, BRIDGE = 7, PIER = 8, TREE = 9, GRASS = 10, LAMP = 11, FLOWER = 12;
static const uint WINDOWS = 8, FRAME_PARTS = 22, BRICKS = 48, STEPS = 28;
static const float Tau = 6.28318530718;

float Noise(uint seed, uint trait)
{
    uint h = seed ^ (trait * 0x9e3779b9u);
    h ^= h >> 16u; h *= 0x7feb352du; h ^= h >> 15u; h *= 0x846ca68bu;
    return float((h ^ (h >> 16u)) >> 8u) / 16777216.0;
}

float4 QYaw(float angle)
{
    return float4(0, 0, sin(0.5 * angle), cos(0.5 * angle));
}

float4 QMul(float4 a, float4 b)
{
    return float4(a.w*b.xyz + b.w*a.xyz + cross(a.xyz,b.xyz), a.w*b.w - dot(a.xyz,b.xyz));
}

float3 Anchor(TownSite s, float3 offset)
{
    float sy, cy;
    sincos(s.B.w, sy, cy);
    return s.A.xyz + float3(cy*offset.x - sy*offset.y, sy*offset.x + cy*offset.y, offset.z);
}

DreamInstance Place(float3 centre, float4 rotation, float3 dimensions)
{
    DreamInstance r;
    r.Position = float4(centre,1);
    r.Rotation = rotation;
    r.Scale = float4(dimensions * 0.01, 0);
    return r;
}

DreamInstance Box(TownSite s, float3 offset, float3 dimensions)
{
    return Place(Anchor(s,offset), QYaw(s.B.w), dimensions);
}

// Orient local X along the segment while keeping the local Y axis horizontal.
DreamInstance Beam(float3 a, float3 b, float width, float depth)
{
    float3 d = b - a;
    float len = length(d);
    if (len < 0.01) return (DreamInstance)0;
    float xy = length(d.xy);
    float yaw = xy > 0.001 ? atan2(d.y,d.x) : 0.0;
    float pitch = -0.5 * atan2(d.z,xy);
    float4 rot = QMul(QYaw(yaw), float4(0,sin(pitch),0,cos(pitch)));
    return Place((a+b)*0.5, rot, float3(len,width,depth));
}

RWStructuredBuffer<DreamInstance> Shell, TileRoof, StoneRoof, Masonry, FrontDoor, Shutter, Frame;

[numthreads(32,1,1)]
void BuildHouses(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= WorkExtent.x) return;
    uint i = WorkOrigin.x + tid.x;
    TownSite s = Sites[i];
    DreamInstance hidden = (DreamInstance)0;
    Shell[i]=hidden; FrontDoor[i]=hidden; TileRoof[i]=hidden; StoneRoof[i]=hidden;
    for (uint k=0;k<3;k++) Masonry[3*i+k]=hidden;
    for (uint k=0;k<WINDOWS;k++) Shutter[WINDOWS*i+k]=hidden;
    for (uint k=0;k<FRAME_PARTS;k++) Frame[FRAME_PARTS*i+k]=hidden;
    if (uint(s.A.w) != HOUSE) return;

    float span=s.B.x, width=s.B.y, eave=s.B.z, rise=s.C.z;
    float halfX=span*0.5, halfY=width*0.5;
    Shell[i]=Box(s,float3(0,0,eave*0.5),float3(span,width,eave));
    DreamInstance roof=Box(s,float3(0,0,eave+rise*0.5-2),float3(span+46,width+54,rise+4));
    if (uint(s.C.y)==1u) StoneRoof[i]=roof;
    else TileRoof[i]=roof;
    // The skirt bears directly on the solved foundation; the chimney starts inside the roof skin.
    Masonry[3*i]=Box(s,float3(0,0,5),float3(span+10,width+10,16));
    float chimneyX=span*(Noise(uint(s.D.x),4)-0.5)*0.53;
    float chimneyBase=eave+0.30*rise;
    float chimneyTop=eave+rise+lerp(23,62,Noise(uint(s.D.x),5));
    Masonry[3*i+1]=Box(s,float3(chimneyX,width*0.25,(chimneyBase+chimneyTop)*0.5),float3(48,52,chimneyTop-chimneyBase));
    Masonry[3*i+2]=Box(s,float3(chimneyX,width*0.25,chimneyTop+4),float3(59,63,10));
    FrontDoor[i]=Box(s,float3(0,-halfY-5,96),float3(91,16,192));

    // Leave a central clear width for the door even when a row requests eight windows.
    uint windows=min(uint(max(s.C.x,0.0)),WINDOWS);
    for (uint k=0;k<windows;k++)
    {
        bool left=(k&1u)==0u;
        uint perSide=left ? (windows+1u)/2u : windows/2u;
        float sideSpan=halfX-69;
        float x=58+sideSpan*(0.5+float(k/2u))/float(perSide);
        float frameWidth=min(77.0,0.81*sideSpan/perSide);
        Shutter[WINDOWS*i+k]=Box(s,float3(left ? -x : x,-halfY-5,eave*0.56),float3(frameWidth,15,92));
    }

    uint frameBase=FRAME_PARTS*i;
    for (uint face=0;face<2;face++)
    {
        float y=(face==0u ? -1.0:1.0)*(halfY+1.8);
        uint k=frameBase+face*7;
        Frame[k]=Box(s,float3(0,y,eave-8),float3(span+12,11,15));
        Frame[k+1]=Box(s,float3(0,y,eave*0.79),float3(span+12,10,12));
        for (uint post=0;post<4;post++)
        {
            float x=lerp(-halfX+4,halfX-4,post/3.0);
            // The street frontage's inner posts frame the door.
            if (face==0u && (post==1u || post==2u)) x=post==1u ? -52.0:52.0;
            Frame[k+2+post]=Box(s,float3(x,y,eave*0.5),float3(11,12,eave));
        }
        Frame[k+6]=Box(s,float3(0,y,eave-27),float3(span,8,5));
    }
    // On the gable ends diagonal braces transfer towards the corner posts.
    for (uint end=0;end<2;end++)
    {
        float x=(end==0u ? -1:1)*(halfX+3);
        uint k=frameBase+14+end*4;
        Frame[k]=Box(s,float3(x,0,eave*0.50),float3(13,width,14));
        Frame[k+1]=Box(s,float3(x,0,eave*0.5),float3(13,12,eave));
        Frame[k+2]=Beam(Anchor(s,float3(x,-halfY+4,13)),Anchor(s,float3(x,-5,eave*0.5)),12,12);
        Frame[k+3]=Beam(Anchor(s,float3(x,5,eave*0.5)),Anchor(s,float3(x,halfY-4,13)),12,12);
    }
}

RWStructuredBuffer<DreamInstance> Block;

[numthreads(32,1,1)]
void LayWall(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= WorkExtent.x) return;
    uint i=WorkOrigin.x+tid.x;
    TownSite s=Sites[i];
    uint seed=uint(s.D.x);
    float len=max(s.B.x,1.0);
    uint courseCount=6u;
    uint columns=clamp(uint(round(len/58.0)),2u,6u);
    float topHeight=s.B.z*0.095;
    float courseH=(s.B.z-topHeight)/courseCount;
    float pitch=len/columns;
    // Each course has seven reserved blocks. Half-blocks at the ends enforce a running bond.
    for (uint k=0;k<BRICKS;k++)
    {
        DreamInstance brick=(DreamInstance)0;
        uint course=k/7u, col=k%7u;
        bool crown=course==courseCount;
        bool stagger=(course&1u)!=0u && !crown;
        if (uint(s.A.w)==WALL && col<columns+uint(stagger) && course<=courseCount)
        {
            float a=clamp((float(col)-(stagger ? 0.5:0.0))*pitch,0.0,len);
            float b=min(len,(float(col)+1.0-(stagger ? 0.5:0.0))*pitch);
            float x=0.5*(a+b)-0.5*len;
            float ground=s.C.x*(x/len);
            float h=crown ? topHeight : courseH;
            float z=ground+course*courseH+h*0.5;
            float y=(Noise(seed,k+8)-0.5)*2.0;
            float depth=s.B.y*(crown ? 1.10 : 1.0);
            brick=Beam(Anchor(s,float3(a-len*0.5+0.45,y,z+(a-(a+b)*0.5)*s.C.x/len)),
                       Anchor(s,float3(b-len*0.5-0.45,y,z+(b-(a+b)*0.5)*s.C.x/len)),
                       depth,h-0.7);
        }
        Block[BRICKS*i+k]=brick;
    }
}

RWStructuredBuffer<DreamInstance> Tendril, IvyLeaf;

float3 IvySpine(TownSite s, float t, uint faceSeed, float side)
{
    float p=Noise(faceSeed,1)*Tau;
    float x=s.B.x*(0.14*sin(p)+0.18*sin(4.7*t+p)+0.06*sin(t*12+p));
    return float3(x,side*(s.B.y*0.5+3.8+1.5*sin(t*7+p)),
                  x*s.C.x/max(s.B.x,1.0)+2+t*s.B.z*lerp(0.69,0.96,Noise(faceSeed,2)));
}

[numthreads(32,1,1)]
void ClimbWall(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= WorkExtent.x) return;
    uint i=WorkOrigin.x+tid.x;
    TownSite s=Sites[i];
    for (uint k=0;k<16;k++)
    {
        DreamInstance stem=(DreamInstance)0;
        uint face=k/8u, part=k%8u, seed=uint(s.D.x)+face*997u;
        float side=face==0u ? -1.0:1.0;
        float birth=(part<5u) ? 0.17*part : 0.20+0.18*(part-5u);
        float phase=saturate((Growth-birth)/(part<5u ? 0.18 : 0.23));
        bool growing=uint(s.A.w)==WALL && s.C.z>Noise(seed,12)*0.89 && phase>0.001;
        float3 a=0, b=0;
        if (growing)
        {
            if (part<5u)
            {
                a=IvySpine(s,part/5.0,seed,side);
                b=IvySpine(s,(part+1)/5.0,seed,side);
            }
            else
            {
                float t=(part-4u)/5.0;
                a=IvySpine(s,t,seed,side);
                b=IvySpine(s,t+0.22,seed,side);
                float branchSide=(part&1u)==0u ? 1.0:-1.0;
                b.x=clamp(b.x+branchSide*s.B.x*0.24,-0.47*s.B.x,0.47*s.B.x);
                b.y+=side*2.5;
            }
            float thickness=part<5u ? lerp(3.8,1.8,part/4.0) : 1.6;
            stem=Beam(Anchor(s,a),Anchor(s,lerp(a,b,phase)),thickness,thickness);
        }
        Tendril[i*16+k]=stem;
        for (uint j=0;j<2;j++)
        {
            float attach=0.40+0.47*j;
            float growth=smoothstep(attach-0.12,attach+0.08,phase);
            DreamInstance leaf=(DreamInstance)0;
            if (growing && growth>0.001)
            {
                float3 at=lerp(a,b,attach);
                at.x+=(j==0u ? -1:1)*3.8;
                at.y+=side*6.5;
                float spread=growth*lerp(35,53,Noise(seed,k*2u+j+98u));
                leaf=Place(Anchor(s,at),QYaw(s.B.w+(face==0u ? 0.0:3.141593)),
                           spread*float3(1.30,0.48,1.0));
            }
            IvyLeaf[i*32+k*2+j]=leaf;
        }
    }
}

RWStructuredBuffer<DreamInstance> Pavers, Loam, Fill, Span, Parapet;

[numthreads(64,1,1)]
void BuildWays(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= WorkExtent.x) return;
    uint i=WorkOrigin.x+tid.x;
    TownSite s=Sites[i];
    uint kind=uint(s.A.w);
    DreamInstance hidden=(DreamInstance)0;
    Pavers[i]=hidden; Loam[i]=hidden; Fill[i]=hidden; Span[i]=hidden;
    for (uint k=0;k<6;k++) Parapet[6*i+k]=hidden;
    if (kind!=ROAD && kind!=BRIDGE) return;

    // Reconstruct the slope along the path and the crossfall from the CPU terrain samples.
    float grade=s.C.x/max(1.0,s.B.x);
    float pitch=-0.5*atan(grade);
    float bank=0.5*atan(s.C.w/max(1.0,s.B.y));
    float4 orientation=QMul(QYaw(s.B.w),QMul(float4(0,sin(pitch),0,cos(pitch)),float4(sin(bank),0,0,cos(bank))));
    float len=length(float2(s.B.x,s.C.x));
    float width=length(float2(s.B.y,s.C.w));
    bool urban=uint(s.C.y)==2u;
    float surfaceOffset=kind==BRIDGE ? 0.0 : (urban ? 1.8 : 0.25)+Noise(uint(s.D.x),7)*0.9;
    DreamInstance deck=Place(Anchor(s,float3(0,0,s.B.z*0.5+surfaceOffset)),orientation,
                             float3(len+(kind==BRIDGE ? 0.5 : 3.0),width,s.B.z));
    if (kind==ROAD)
    {
        // Earth shoulders carry a raised approach down to the sampled ground. Moving along the
        // actual normal keeps the upper face buried against the underside of the pitched road.
        if (s.C.z>0.5)
        {
            float3 up=float3(0,0,1);
            float3 twice=2.0*cross(orientation.xyz,up);
            float3 normal=up+orientation.w*twice+cross(orientation.xyz,twice);
            float depth=s.C.z+3;
            float3 fillCentre=deck.Position.xyz-normal*((s.B.z+depth)*0.5-0.8);
            Fill[i]=Place(fillCentre,orientation,float3(len+4,width+min(depth*0.6,45.0),depth));
        }
        if (urban) Pavers[i]=deck;
        else Loam[i]=deck;
        return;
    }

    Span[i]=deck;
    for (uint face=0;face<2;face++)
    {
        float y=(face==0u ? -1:1)*(s.B.y*0.5-7);
        uint k=i*6u+face*3u;
        float3 a=float3(-s.B.x*0.5,y,s.B.z-s.C.x*0.5);
        float3 b=float3( s.B.x*0.5,y,s.B.z+s.C.x*0.5);
        Parapet[k]=Beam(Anchor(s,a+float3(0,0,88)),Anchor(s,b+float3(0,0,88)),11,12);
        Parapet[k+1]=Beam(Anchor(s,a+float3(0,0,49)),Anchor(s,b+float3(0,0,49)),7,8);
        Parapet[k+2]=Box(s,float3(0,y,s.B.z+42),float3(12,12,94));
    }
}

RWStructuredBuffer<DreamInstance> SupportWood, Foundation, Tread, Lantern;

[numthreads(64,1,1)]
void BuildStructures(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= WorkExtent.x) return;
    uint i=WorkOrigin.x+tid.x;
    TownSite s=Sites[i];
    DreamInstance hidden=(DreamInstance)0;
    for (uint k=0;k<3;k++) SupportWood[i*3+k]=hidden;
    Foundation[2*i]=hidden; Foundation[2*i+1]=hidden; Lantern[i]=hidden;
    for (uint k=0;k<STEPS;k++) Tread[i*STEPS+k]=hidden;
    uint kind=uint(s.A.w);
    float height=s.B.z;
    if (kind==SUPPORT)
    {
        // Ground shoe and vertical load path meet exactly under the platform.
        float shoe=s.C.x>0.5 ? height : min(27.0,height*0.3);
        Foundation[2*i]=Box(s,float3(0,0,shoe*0.5),float3(s.B.xy*1.18,shoe));
        if (shoe<height) SupportWood[3*i]=Box(s,float3(0,0,(height+shoe)*0.5),float3(s.B.xy,height-shoe));
    }
    else if (kind==PIER)
    {
        float footing=min(height*0.28,48.0);
        Foundation[2*i]=Box(s,float3(0,0,footing*0.5),float3(s.B.xy*1.24,footing));
        Foundation[2*i+1]=Box(s,float3(0,0,(height+footing)*0.5),float3(s.B.xy,height-footing));
    }
    else if (kind==PLATFORM)
    {
        Tread[i*STEPS]=Box(s,float3(0,0,height*0.5),s.B.xyz);
    }
    else if (kind==STAIR)
    {
        uint count=clamp(uint(round(s.C.x)),1u,STEPS);
        float run=s.B.x/count, rise=height/count;
        for (uint k=0;k<count;k++)
        {
            Tread[i*STEPS+k]=Box(s,float3((k+0.5)*run-s.B.x*0.5,0,(k+0.5)*rise),
                                   float3(run+1.0,s.B.y,rise));
        }
        for (uint side=0;side<2;side++)
        {
            float y=(side==0u ? -1:1)*(s.B.y*0.5-9);
            SupportWood[3*i+side]=Beam(Anchor(s,float3(-s.B.x*0.5,y,-2)),
                                      Anchor(s,float3(s.B.x*0.5,y,height-2)),11,17);
        }
    }
    else if (kind==LAMP)
    {
        Lantern[i]=Box(s,float3(0,0,height*0.5),s.B.xyz);
    }
}

RWStructuredBuffer<DreamInstance> Crown, Tuft, Flowers;

[numthreads(64,1,1)]
void DressLand(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= WorkExtent.x) return;
    uint i=WorkOrigin.x+tid.x;
    TownSite s=Sites[i];
    uint kind=uint(s.A.w);
    DreamInstance hidden=(DreamInstance)0;
    Crown[i]=hidden; Tuft[i]=hidden; Flowers[i]=hidden;
    if (kind!=TREE && kind!=GRASS && kind!=FLOWER) return;
    uint seed=uint(s.D.x);
    float3 dim=s.B.xyz*float3(lerp(0.90,1.0,Noise(seed,1)),lerp(0.87,1.0,Noise(seed,7)),1.0);
    DreamInstance sprig=Place(s.A.xyz+float3(0,0,dim.z*0.5),QYaw(s.B.w+Noise(seed,2)*Tau),dim);
    if (kind==TREE) Crown[i]=sprig;
    else if (kind==GRASS) Tuft[i]=sprig;
    else Flowers[i]=sprig;
}
