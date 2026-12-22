// Cell-centred conservative shallow water over a captured, single-valued terrain.
// The 8x8 group -> compact tile map is shared by the forcing, flux and material passes.
static const int2 Size = int2(192,128);
static const int2 TileGrid = Size / 8;
static const float Dx = 20.0;
static const float Gravity = 981.0;
static const float ThinFilm = 0.002; // cm; removal is explicitly included in the mass ledger.

StructuredBuffer<float> Ground;
StructuredBuffer<float4> Saved, SavedHistory, Previous, StoredHistory, Control;
RWStructuredBuffer<float4> Current, History, Next;
StructuredBuffer<uint> Active, TileIds;
RWStructuredBuffer<uint> Listed, N, ActiveOut;
StructuredBuffer<float4> Emitters; // pairs: centre in cells, radius, flow rate/target; mode in second row.x
RWTexture2D<float4> Displace, Basis, Flow;

cbuffer DreamGlobals {
    float Level : packoffset(c2);
    uint FromSave : packoffset(c3);
};

uint Address(int2 p) { return uint(p.x + Size.x*p.y); }
uint TileId(int2 t) { return uint(t.x + TileGrid.x*t.y); }
int2 TileXY(uint id) { return int2(id % uint(TileGrid.x), id / uint(TileGrid.x)); }
int2 Pixel(uint group, uint2 lane) { return 8*TileXY(TileIds[group]) + int2(lane); }
bool Inside(int2 p) { return all(p>=0) && all(p<Size); }
float2 SpeedOf(float4 s) { return s.x > ThinFilm ? s.yz/s.x : float2(0,0); }

[numthreads(8,8,1)]
void FillWater(uint3 tid : SV_DispatchThreadID)
{
    uint i=Address(tid.xy);
    float h=max(0.0,Level-Ground[i]);
    Current[i]=FromSave!=0u ? Saved[i] : float4(h,0,0,0);
    History[i]=FromSave!=0u ? SavedHistory[i] : float4(saturate(h),0,0,0);
}

[numthreads(8,8,1)]
void RestoreWater(uint3 tid : SV_DispatchThreadID)
{
    uint i=Address(tid.xy);
    Current[i]=Saved[i];
    History[i]=SavedHistory[i];
}

// Include one full neighbouring tile around both last step's active cells and newly enabled sources.
// A tick has two nearest-neighbour flux substeps, so the advancing front fits in the 8-cell halo.
bool TouchesSource(int2 tile, float4 controls)
{
    if (controls.w==0) return false;
    float2 minP=float2(tile*8)-8;
    float2 maxP=float2(tile*8+7)+8;
    return distance(controls.xy,clamp(controls.xy,minP,maxP))<controls.z;
}

[numthreads(64,1,1)]
void CompactTiles(uint3 tid : SV_DispatchThreadID)
{
    uint tile=tid.x;
    if (tile>=uint(TileGrid.x*TileGrid.y)) return;
    int2 t=TileXY(tile);
    bool use=Control[0].y!=0 || TouchesSource(t,Control[1]) || TouchesSource(t,Control[2]) ||
        TouchesSource(t,Control[4]) || (Control[0].w!=0 && TouchesSource(t,float4(Control[3].xyz,1)));
    [loop] for (uint j=0;j<uint(Control[5].y) && !use;++j)
    {
        float4 emitter=Emitters[j*2u];
        use=TouchesSource(t,float4(emitter.xyz,1));
    }
    [unroll] for (int j=-1;j<=1;j++) [unroll] for (int k=-1;k<=1;k++) {
        int2 other=t+int2(k,j);
        if (all(other>=0) && all(other<TileGrid)) use=use || Active[TileId(other)]!=0u;
    }
    if (use) {
        uint slot;
        InterlockedAdd(N[0],1u,slot);
        Listed[slot]=tile;
    }
}

float Brush(float2 cell,float4 params)
{
    return 1.0-smoothstep(0.0,params.z,distance(cell,params.xy));
}

// Newly injected water carries no initial horizontal momentum. Pumping removes a proportional
// share of the momentum, so extracting from an almost dry cell cannot cause a velocity spike.
void ExchangeDepth(inout float4 s, inout float4 mem, float requested)
{
    float oldH=s.x;
    float newH=max(0.0,oldH+requested);
    if (newH<oldH) {
        s.yz*=newH/max(oldH,1.e-8);
        mem.z+=oldH-newH;
    } else if (newH>oldH) {
        s.w*=oldH/newH;
        mem.y+=newH-oldH;
    }
    s.x=newH;
}

[numthreads(8,8,1)]
void InjectWater(uint3 group : SV_GroupID,uint3 lane : SV_GroupThreadID)
{
    int2 p=Pixel(group.x,lane.xy);
    uint i=Address(p);
    float4 s=Current[i], m=History[i], mode=Control[0];
    float4 a=Control[1], b=Control[2], pump=Control[3], tap=Control[4];
    float inlet=mode.x*(a.w*Brush(p,a)+b.w*Brush(p,b));
    ExchangeDepth(s,m,min(inlet,max(0.0,450.0-s.x)));
    if (tap.w!=0) ExchangeDepth(s,m,min(tap.w*Brush(p,tap),max(0.0,450.0-s.x)));
    float influence=Brush(p,pump);
    ExchangeDepth(s,m,-mode.x*pump.w*influence);
    if (mode.w!=0) {
        float targetDepth=clamp(Control[5].x-Ground[i],0.0,450.0);
        ExchangeDepth(s,m,(targetDepth-s.x)*(1.0-exp(-2.1*mode.x*influence)));
    }
    [loop] for (uint j=0;j<uint(Control[5].y);++j)
    {
        float4 emitter=Emitters[j*2u];
        float weight=Brush(p,emitter);
        if (weight<=0) continue;
        float change=Emitters[j*2u+1u].x!=0 ?
            (clamp(emitter.w-Ground[i],0.,450.)-s.x)*(1-exp(-2.1*mode.x*weight)) :
            mode.x*clamp(emitter.w,-600.,400.)*weight;
        ExchangeDepth(s,m,min(change,max(0.,450.-s.x)));
    }
    Current[i]=s;
    History[i]=m;
}

// Outward Rusanov flux with hydrostatic reconstruction. The reference pressure cancels
// per-cell across its four faces. Only the residual pressure is needed, making a level
// free surface over an uneven bed stationary even at the edge of a body of water.
float3 Face(float4 c,float zc,float4 b,float zb,float2 n,float dt)
{
    float crest=max(zc,zb);
    float hl=max(0.0,c.x+(zc-crest));
    float hr=max(0.0,b.x+(zb-crest));
    if (abs(hl-hr)<.00008) hl=hr=.5*(hl+hr);
    if (max(hl,hr)==0) return 0;
    float2 ul=SpeedOf(c), ur=SpeedOf(b);
    float vl=dot(ul,n), vr=dot(ur,n);
    float wave=max(abs(vl)+sqrt(Gravity*hl),abs(vr)+sqrt(Gravity*hr));
    float mass=.5*(hl*vl+hr*vr-wave*(hr-hl));
    float2 transport=.5*(hl*vl*ul+hr*vr*ur-wave*(hr*ur-hl*ul));
    // Four outward faces can each withdraw at most a quarter of the donor cell's volume.
    // Both sides compute the same donor and scale; the limiter transports mass across a face only once.
    float donor=mass>0 ? c.x : b.x;
    float fraction=min(1.0,.25*donor*Dx/max(dt*abs(mass),1.e-12));
    float pressure=.25*Gravity*(hr-hl)*(hr+hl);
    return float3(mass*fraction,transport*fraction+n*pressure);
}

float3 Side(int2 p,int2 d,float4 center,float bed,float dt,bool eastOpen,out float leaving)
{
    int2 q=p+d;
    float4 neighbor=center;
    float z=bed;
    bool outlet=eastOpen && q.x==Size.x;
    if (Inside(q)) { uint k=Address(q); neighbor=Previous[k]; z=Ground[k]; }
    else if (outlet) { neighbor=0; }
    else neighbor.yz-=2.0*dot(neighbor.yz,float2(d))*float2(d);
    float3 flux=Face(center,bed,neighbor,z,float2(d),dt);
    leaving=outlet ? max(flux.x,0.0)*dt/Dx : 0;
    return flux;
}

float AdvectedFoam(int2 p,float2 velocity,float dt)
{
    float2 prev=clamp(float2(p)-dt/Dx*velocity,0,float2(Size-1));
    int2 a=int2(floor(prev)), b=min(a+1,Size-1);
    float2 f=frac(prev);
    return lerp(lerp(Previous[Address(a)].w,Previous[Address(int2(b.x,a.y))].w,f.x),
                lerp(Previous[Address(int2(a.x,b.y))].w,Previous[Address(b)].w,f.x),f.y);
}

[numthreads(8,8,1)]
void AdvanceWater(uint3 group : SV_GroupID,uint3 lane : SV_GroupThreadID)
{
    int2 p=Pixel(group.x,lane.xy);
    uint i=Address(p);
    float4 s=Previous[i];
    float bed=Ground[i], dt=.5*Control[0].x;
    bool openEast=Control[0].z!=0.0;
    float east,unused;
    float3 net=Side(p,int2(1,0),s,bed,dt,openEast,east);
    net+=Side(p,int2(-1,0),s,bed,dt,false,unused);
    net+=Side(p,int2(0,1),s,bed,dt,false,unused);
    net+=Side(p,int2(0,-1),s,bed,dt,false,unused);
    float3 next=s.xyz-(dt/Dx)*net;
    float4 mem=History[i];
    mem.z+=east;
    if (next.x<=ThinFilm) {
        mem.w+=next.x; // Signed even in case of floating point roundoff at zero.
        Next[i]=0;
    } else {
        float2 velocity=next.yz/next.x;
        float speed=length(velocity);
        velocity*=min(1.,385./max(speed,.001))/(1.+dt*(.32+2.8/max(next.x,1.)));
        float froude=length(velocity)/sqrt(Gravity*max(next.x,1.0));
        float run=smoothstep(50.,185.,length(velocity));
        float turbulent=run*(.22+1.9*smoothstep(.44,1.35,froude))*smoothstep(.45,4.,next.x);
        float foam=AdvectedFoam(p,velocity,dt);
        foam=saturate(foam+dt*(turbulent*(1.-foam)-.72*foam));
        Next[i]=float4(next.x,next.x*velocity,foam);
    }
    History[i]=mem;
}

float SurfaceHeight(int2 q,float center)
{
    if (!Inside(q)) return center;
    uint k=Address(q);
    float4 w=Previous[k];
    // A dry uphill bank is an occluder, not a vertical ribbon of visible water.
    return w.x<=ThinFilm ? min(center,Ground[k]) : Ground[k]+w.x;
}

void Display(int2 p,float4 s,float wet)
{
    uint i=Address(p);
    float height=Ground[i]+s.x;
    float2 slope=float2(SurfaceHeight(p+int2(1,0),height)-SurfaceHeight(p-int2(1,0),height),
                       SurfaceHeight(p+int2(0,1),height)-SurfaceHeight(p-int2(0,1),height))/(2.*Dx);
    Displace[p]=float4(0,0,height,s.x);
    Basis[p]=float4(normalize(float3(-slope,1)),s.w);
    Flow[p]=float4(SpeedOf(s),wet,s.x);
}

// A historically wet tile remains scheduled until its bank colour has completely dried.
groupshared uint Alive;
void FlagTile(uint tile,uint lane,bool occupied)
{
    if (lane==0u) Alive=0u;
    GroupMemoryBarrierWithGroupSync();
    if (occupied) InterlockedOr(Alive,1u);
    GroupMemoryBarrierWithGroupSync();
    if (lane==0u) ActiveOut[tile]=Alive;
}

[numthreads(8,8,1)]
void RebuildAll(uint3 id:SV_DispatchThreadID,uint3 group:SV_GroupID,uint lane:SV_GroupIndex)
{
    int2 p=int2(id.xy);
    float4 s=Previous[Address(p)];
    float wet=StoredHistory[Address(p)].x;
    Display(p,s,wet);
    FlagTile(TileId(group.xy),lane,s.x>0 || wet>0);
}

[numthreads(8,8,1)]
void PublishTile(uint3 group:SV_GroupID,uint3 local:SV_GroupThreadID,uint lane:SV_GroupIndex)
{
    int2 p=Pixel(group.x,local.xy);
    uint i=Address(p);
    float4 s=Previous[i],m=History[i];
    m.x=max(saturate(s.x/1.25),max(0.,m.x-Control[0].x/8.0));
    History[i]=m;
    Display(p,s,m.x);
    FlagTile(TileIds[group.x],lane,s.x>0 || m.x>0);
}
