// Roads are a CPU-authored flow field. The GPU owns each walker's identity, position and local traffic response.
struct RouteNode { float4 Site; float4 Flow; };
struct Villager { float4 Pose; float4 Travel; uint4 Life; uint4 Path; };
struct Instructions {
    uint4 Routes; uint4 Commands; float4 PickAndStep; uint4 Setup; float4 SpeedAndPickZ; float4 PickDirection;
};
struct CrowdStatus { uint4 Selection; uint4 Population; float4 SelectedPose; };
struct DreamInstance { float4 Position; float4 Rotation; float4 Scale; };

StructuredBuffer<Instructions> Input;
StructuredBuffer<RouteNode> Nodes;
RWStructuredBuffer<Villager> Persons;
RWStructuredBuffer<uint4> Totals, Focus, Seen;
RWStructuredBuffer<uint> Limit, WorkerN, PorterN;
StructuredBuffer<Villager> Previous, Ready;
RWStructuredBuffer<Villager> ReadyOut;
RWStructuredBuffer<int4> Bins;
StructuredBuffer<int4> Cells;
// The indirect dispatch can contain a partial final group. The actor supplies the clamped GPU high-water mark.
StructuredBuffer<uint> DcsActiveCounter;
RWStructuredBuffer<DreamInstance> WorkRows, PortRows, Mark;
StructuredBuffer<uint4> TotalsIn, FocusIn;
RWStructuredBuffer<CrowdStatus> ReportOut;
RWStructuredBuffer<uint> ReportN;

static const uint Missing = 0xffffffffu;
static const uint GridSide = 112u;
static const float CellSize = 80.0;

uint Hash(uint n)
{
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; return n ^ (n >> 16);
}
float Noise(uint n) { return float(Hash(n) >> 8) / 16777216.0; }
float2 Direction(float2 v) { return v * rsqrt(max(dot(v,v), 0.00001)); }
uint SatAdd(uint a,uint b) { return a + min(Missing-a,b); }

uint PickWalker(Instructions c, uint high, uint oldSlot)
{
    if (c.Setup.x==1u) {
        uint first=oldSlot<high ? oldSlot+1u : 0u;
        [loop] for (uint offset=0; offset<high; ++offset) {
            uint i=(first+offset)%high;
            if (Persons[i].Life.x != 0u) return i;
        }
        return Missing;
    }
    float best=c.PickAndStep.z*c.PickAndStep.z, bestDepth=3.4e38;
    uint picked=Missing;
    float3 origin=float3(c.PickAndStep.xy,c.SpeedAndPickZ.y);
    float3 ray=c.PickDirection.xyz*rsqrt(max(1e-12,dot(c.PickDirection.xyz,c.PickDirection.xyz)));
    [loop] for (uint i=0; i<high; ++i) {
        Villager p=Persons[i];
        if (p.Life.x==0u || p.Life.w==0u) continue;
        float2 xy=p.Pose.xy-c.PickAndStep.xy;
        float d=dot(xy,xy), depth=0;
        if (c.Setup.x==2u) {
            float3 toBody=p.Pose.xyz+float3(0,0,78)-origin;
            depth=dot(toBody,ray);
            if (depth<=0) continue;
            float3 lateral=toBody-depth*ray;
            d=dot(lateral,lateral);
        }
        if (d<best || (d==best && depth<bestDepth)) { best=d; bestDepth=depth; picked=i; }
    }
    return picked;
}

[numthreads(1,1,1)]
void ManageRoster(uint3 tid : SV_DispatchThreadID)
{
    Instructions c=Input[0];
    uint4 pop=Totals[0], cmd=Seen[0], selected=Focus[0];
    // The bound DCS view has the declared logical capacity even when RDG pools a larger allocation.
    uint capacity,stride; Persons.GetDimensions(capacity,stride);
    uint high=min(Limit[0],capacity);
    // Input totals are consumed once, even if an actor dispatches several simulation substeps in one frame.
    if (selected.z!=c.Commands.w) {
        uint slot=PickWalker(c,high,selected.y);
        selected.x=0;
        if (slot<high) selected.x=Persons[slot].Life.x;
        selected.y=slot; selected.z=c.Commands.w;
    }
    if (cmd.y!=c.Commands.y) {
        cmd.y=c.Commands.y;
        if (c.Commands.z!=0u && selected.x==c.Commands.z && selected.y<high) {
            uint slot=selected.y;
            if (Persons[slot].Life.x==c.Commands.z) {
                Persons[slot]=(Villager)0;
                selected.w=selected.x; selected.x=0; selected.y=Missing;
                pop.x-=1u; pop.z=SatAdd(pop.z,1u);
                [loop] while (high>0u && Persons[high-1u].Life.x==0u) --high;
            }
        }
    }
    if (c.Routes.x>0u && (cmd.z==0u || cmd.x!=c.Commands.x)) {
        uint requested=c.Commands.x-cmd.x;
        if (cmd.z==0u) requested=SatAdd(requested,c.Setup.y);
        cmd.z=1; cmd.x=c.Commands.x;
        uint admit=min(requested,min(capacity-pop.x,Missing-pop.y));
        pop.w=SatAdd(pop.w,requested-admit);
        // Slot reuse is independent of the monotone ID. Refuse births after ID exhaustion instead of aliasing old handles.
        uint i=(high==pop.x) ? high : 0u;
        [loop] for (uint born=0u; born<admit; ++born) {
            [loop] while (i<high && Persons[i].Life.x!=0u) ++i;
            Villager newborn=(Villager)0;
            newborn.Life.x=++pop.y;
            Persons[i]=newborn; ++pop.x;
            high=max(high,++i);
        }
    }
    Totals[0]=pop; Seen[0]=cmd; Focus[0]=selected;
    Limit[0]=high; WorkerN[0]=high; PorterN[0]=high;
}

uint NextNode(RouteNode node,uint goal,uint count)
{
    float n=goal==0u ? node.Flow.x : node.Flow.y;
    if (n<0 || n>=float(count)) return Missing;
    return uint(n);
}
uint Bank(float marker,uint fallback) { return marker<-.5 ? 0u : (marker>.5 ? 1u : fallback); }
float PreferredLane(uint id) { return lerp(13.,45.,Noise(id+32771u)); }

void AtNode(inout Villager p,uint from,uint count)
{
    p.Path.xy=from; p.Travel.x=0;
    RouteNode a=Nodes[from];
    p.Path.w=Bank(a.Site.w,p.Path.w);
    uint next=NextNode(a,p.Life.y,count);
    if (next==from) {
        p.Life.y=1u-p.Life.y; p.Path.z=SatAdd(p.Path.z,1u);
        next=NextNode(a,p.Life.y,count);
    }
    p.Life.w=(next<count && next!=from) ? 1u : 2u;
    if (p.Life.w==1u) p.Path.y=next;
}

void SpawnOnRoad(inout Villager p, Instructions c)
{
    uint n=c.Routes.x, id=p.Life.x;
    uint from=Hash(id+3329u)%n;
    bool crowded=c.Setup.z==1u;
    if (crowded && c.Routes.z<n) from=c.Routes.z;
    RouteNode a=Nodes[from];
    p.Path.w=Bank(a.Site.w,id&1u);
    p.Life.y=1u-p.Path.w; p.Life.z=c.Routes.y;
    AtNode(p,from,n);
    p.Pose.xyz=a.Site.xyz; p.Travel.y=0;
    if (p.Life.w==1u) {
        float3 b=Nodes[p.Path.y].Site.xyz;
        float u=crowded ? .14*Noise(id+11) : Noise(id+11);
        float2 f=Direction(b.xy-a.Site.xy);
        float lateral=crowded ? lerp(-9.,9.,Noise(id+19)) : PreferredLane(id);
        p.Pose.xyz=lerp(a.Site.xyz,b,u);
        p.Pose.xy+=float2(f.y,-f.x)*lateral;
        p.Pose.w=atan2(f.y,f.x);
        p.Travel.x=u; p.Travel.z=lateral;
    }
}

// Re-index only after a road edit. Fit a surviving edge on the original bank or a nearby intact bridge.
// If the occupied bridge disappeared, recover to a dry node on the last visited bank.
void Reattach(inout Villager p,Instructions c)
{
    uint n=c.Routes.x, lastBank=p.Path.w;
    uint from=Missing, to=Missing, nearDry=Missing;
    bool canTravel=false;
    float best=3.4e38, bestDry=3.4e38, bestU=0;
    [loop] for (uint i=0;i<n;i++) {
        RouteNode a=Nodes[i];
        bool sameBank=abs(a.Site.w)>.5 && Bank(a.Site.w,lastBank)==lastBank;
        float2 rel=p.Pose.xy-a.Site.xy;
        float dryDist=dot(rel,rel);
        if (sameBank && dryDist<bestDry) {bestDry=dryDist; nearDry=i;}
        uint j=NextNode(a,p.Life.y,n);
        bool toGoal=j<n && j!=i;
        // On an isolated bank the route to the opposite market is absent. Its own market tree still
        // describes surviving road segments: fit the current feet to that segment and stand there.
        if (!toGoal) j=NextNode(a,1u-p.Life.y,n);
        if (j==Missing || j==i) continue;
        RouteNode b=Nodes[j];
        float2 v=b.Site.xy-a.Site.xy;
        float u=saturate(dot(rel,v)/max(1.e-6,dot(v,v)));
        float2 off=rel-u*v;
        float d=dot(off,off);
        bool dryPair=sameBank && abs(b.Site.w)>.5 && Bank(b.Site.w,lastBank)==lastBank;
        bool localBridge=toGoal && (abs(a.Site.w)<.5 || abs(b.Site.w)<.5) && d<75.*75.;
        if ((dryPair || localBridge) && d<best) {best=d; from=i; to=j; bestU=u; canTravel=toGoal;}
    }
    p.Life.z=c.Routes.y; p.Travel.y=0;
    if (from!=Missing) {
        float3 a=Nodes[from].Site.xyz,b=Nodes[to].Site.xyz;
        float2 f=Direction(b.xy-a.xy), normal=float2(f.y,-f.x);
        p.Path.xy=uint2(from,to); p.Travel.x=bestU;
        float3 center=lerp(a,b,bestU);
        p.Travel.z=clamp(dot(p.Pose.xy-center.xy,normal),-42.,58.);
        p.Pose.xyz=center; p.Pose.xy+=normal*p.Travel.z;
        p.Pose.w=atan2(f.y,f.x); p.Life.w=canTravel ? 1u : 2u;
    } else if (nearDry!=Missing) {
        float3 a=Nodes[nearDry].Site.xyz;
        AtNode(p,nearDry,n);
        // Keep a clipped coastal waiting space so the crowd can resume on the same side after reconnection.
        float2 offset=p.Pose.xy-a.xy;
        p.Pose.xyz=a; p.Pose.xy+=offset*min(1.,28.*rsqrt(max(dot(offset,offset),.001)));
        p.Travel.z=0;
    } else {
        p.Life.w=2; p.Path.xy=Missing;
    }
}

[numthreads(64,1,1)]
void LocateWalkers(uint3 tid : SV_DispatchThreadID)
{
    uint i=tid.x;
    if (i>=DcsActiveCounter[0]) return;
    Villager p=Previous[i];
    if (p.Life.x!=0) {
        Instructions c=Input[0];
        if (c.Routes.x==0u) {
            p.Life.w=2; p.Life.z=c.Routes.y; p.Path.xy=Missing; p.Travel.y=0;
        }
        else if (p.Life.w==0u) SpawnOnRoad(p,c);
        else if (p.Life.z!=c.Routes.y) Reattach(p,c);
    }
    ReadyOut[i]=p;
}

int2 GridCell(float2 p)
{
    return clamp(int2(floor(p/CellSize)+float(GridSide)*.5),int2(0,0),int2(GridSide-1u,GridSide-1u));
}
float2 CellCenter(int2 cell) { return (float2(cell)+.5-float(GridSide)*.5)*CellSize; }
uint CellIndex(int2 cell) { return uint(cell.x)+GridSide*uint(cell.y); }

[numthreads(64,1,1)]
void CountNeighbours(uint3 tid : SV_DispatchThreadID)
{
    uint i=tid.x;
    if (i>=DcsActiveCounter[0]) return;
    Villager p=Ready[i];
    if (p.Life.x==0u) return;
    int2 cell=GridCell(p.Pose.xy);
    uint j=CellIndex(cell);
    // Integer sums make the cell centroid independent of atomic insertion order.
    int2 offset=int2(round((p.Pose.xy-CellCenter(cell))*8.));
    InterlockedAdd(Bins[j].x,1);
    InterlockedAdd(Bins[j].y,offset.x);
    InterlockedAdd(Bins[j].z,offset.y);
}

void Traffic(float2 pos,float2 f,out float density,out float dodge)
{
    int2 here=GridCell(pos);
    float2 right=float2(f.y,-f.x);
    density=0; dodge=0;
    [unroll] for (int y=-1;y<=1;y++) [unroll] for (int x=-1;x<=1;x++) {
        int2 cell=here+int2(x,y);
        if (any(cell<0) || any(cell>=int(GridSide))) continue;
        int4 m=Cells[CellIndex(cell)];
        if (all(cell==here)) {
            m.x--; m.yz-=int2(round((pos-CellCenter(cell))*8.));
        }
        if (m.x<=0) continue;
        float2 offset=CellCenter(cell)+float2(m.yz)/(8.*m.x)-pos;
        float dist=length(offset);
        float weight=saturate(1.-dist/82.)*m.x;
        density+=weight*(dot(offset,f)<-8. ? .35 : 1.);
        dodge-=weight*dot(offset,right)/max(dist,4.);
    }
}

[numthreads(64,1,1)]
void WalkAndDisplay(uint3 tid : SV_DispatchThreadID)
{
    uint i=tid.x;
    if (i>=DcsActiveCounter[0]) return;
    Villager p=Ready[i];
    DreamInstance worker=(DreamInstance)0,porter=(DreamInstance)0;
    if (p.Life.x!=0u) {
        Instructions c=Input[0]; float dt=c.PickAndStep.w;
        float2 f=float2(cos(p.Pose.w),sin(p.Pose.w));
        float density=0,dodge=0;
        Traffic(p.Pose.xy,f,density,dodge);
        p.Travel.w=density;
        if (p.Life.w==1u && p.Path.x<c.Routes.x && p.Path.y<c.Routes.x) {
            float targetSpeed=c.SpeedAndPickZ.x*lerp(.81,1.18,Noise(p.Life.x+113u))/(1.+.48*min(density,24.));
            p.Travel.y=lerp(p.Travel.y,targetSpeed,1.-exp(-5.3*dt));
            float targetLane=clamp(PreferredLane(p.Life.x)+18.*clamp(dodge,-1.3,1.3),-35.,57.);
            float2 offset=p.Pose.xy-lerp(Nodes[p.Path.x].Site.xy,Nodes[p.Path.y].Site.xy,p.Travel.x);
            float remaining=p.Travel.y*dt;
            // Short crossing stubs are legal. Spend the residual travel on the following edges.
            [loop] for (uint k=0;k<12u && p.Life.w==1u;k++) {
                float3 a=Nodes[p.Path.x].Site.xyz,b=Nodes[p.Path.y].Site.xyz;
                float len=max(length(b-a),.001);
                float used=min(remaining,(1.-p.Travel.x)*len);
                p.Travel.x=saturate(p.Travel.x+used/len);
                f=Direction(b.xy-a.xy);
                p.Pose.xyz=lerp(a,b,p.Travel.x);
                remaining-=used;
                if (p.Travel.x<.999999) break;
                AtNode(p,p.Path.y,c.Routes.x);
                if (remaining<=.001) break;
            }
            // Keep a continuous offset at bends and U-turns. Changing travel direction must not
            // teleport someone the full width of both lanes in a single frame.
            float2 right=float2(f.y,-f.x), shift=right*targetLane-offset;
            offset+=shift*min(1.-exp(-4.*dt),110.*dt/max(.001,length(shift)));
            p.Pose.xy+=offset;
            p.Travel.z=dot(offset,right);
            float turn=atan2(f.y,f.x)-p.Pose.w;
            p.Pose.w+=clamp(atan2(sin(turn),cos(turn)),-6.*dt,6.*dt);
        } else p.Travel.y=0;
        float gait=sin(dot(p.Pose.xy,float2(.051,.042))+float(p.Life.x%19u));
        float motion=saturate(p.Travel.y/105.);
        float yaw=p.Pose.w*.5,roll=gait*motion*.025;
        float sy,cy,sr,cr; sincos(yaw,sy,cy); sincos(roll,sr,cr);
        DreamInstance row;
        row.Position=float4(p.Pose.xyz+float3(0,0,1.+1.5*abs(gait)*motion),1);
        row.Rotation=float4(cy*sr,sy*sr,sy*cr,cy*cr);
        float scale=lerp(.89,1.08,Noise(p.Life.x+4173u));
        row.Scale=float4(scale,scale,scale,0);
        if ((Hash(p.Life.x)&1u)==0u) worker=row; else porter=row;
    }
    Persons[i]=p; WorkRows[i]=worker; PortRows[i]=porter;
}

[numthreads(1,1,1)]
void PublishSelection(uint3 tid : SV_DispatchThreadID)
{
    uint4 choice=FocusIn[0]; CrowdStatus packet;
    packet.Selection=choice; packet.Population=TotalsIn[0]; packet.SelectedPose=0;
    DreamInstance ring=(DreamInstance)0;
    if (choice.x!=0u && choice.y!=Missing) {
        Villager p=Previous[choice.y];
        if (p.Life.x==choice.x) {
            packet.SelectedPose=p.Pose;
            ring.Position=float4(p.Pose.xyz+float3(0,0,5),1);
            ring.Rotation=float4(0,0,0,1); ring.Scale=float4(1,1,1,0);
        }
    }
    Mark[0]=ring; ReportOut[0]=packet; ReportN[0]=1;
}
