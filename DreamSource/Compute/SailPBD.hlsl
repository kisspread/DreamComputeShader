// Position-based textile solver. Units: centimetres, seconds. Each lane owns one grid particle.
StructuredBuffer<float4> SourcePositions, LastMotion;
RWStructuredBuffer<float4> Positions, Velocities, Candidate;
RWTexture2D<float4> Displacement, SurfaceBasis;
cbuffer DreamGlobals {
    uint4 WorkOrigin : packoffset(c0);
    uint4 WorkExtent : packoffset(c1);
    float Dt : packoffset(c2);
    float Wind : packoffset(c3);
    float GustForce : packoffset(c4);
    uint GustHeld : packoffset(c5);
};

static const int Columns = 33;
static const int Rows = 25;
static const float Spacing = 10;
static const float3 Ball = float3(48,70,-137);
static const float ContactDistance = 44; // 42 cm stone and 2 cm fabric clearance

int2 Grid(uint i) { return int2(i % Columns, i / Columns); }
uint IndexOf(int2 g) { return uint(g.y * Columns + g.x); }
float3 Rest(int2 g) { return float3((g.x - 16) * Spacing, 0, -g.y * Spacing); }
float StepSeconds() { return clamp(Dt, 0, 1.0 / 60.0); }

float3 SurfaceNormalAt(int2 g)
{
    int2 left=g, right=g, up=g, down=g;
    left.x=max(g.x-1,0); right.x=min(g.x+1,Columns-1);
    up.y=max(g.y-1,0); down.y=min(g.y+1,Rows-1);
    float3 horizontal=SourcePositions[IndexOf(right)].xyz-SourcePositions[IndexOf(left)].xyz;
    float3 vertical=SourcePositions[IndexOf(down)].xyz-SourcePositions[IndexOf(up)].xyz;
    float3 n=cross(vertical,horizontal);
    return dot(n,n)>1e-6 ? normalize(n) : float3(0,-1,0);
}

[numthreads(64,1,1)]
void PinToRail(uint3 id : SV_DispatchThreadID)
{
    if(id.x>=Columns*Rows) return;
    int2 g=Grid(id.x);
    Positions[id.x]=float4(Rest(g),g.y==0 ? 0 : 1);
    Velocities[id.x]=0;
}

[numthreads(64,1,1)]
void AdvanceCloth(uint3 id : SV_DispatchThreadID)
{
    if(id.x>=Columns*Rows) return;
    int2 g=Grid(id.x);
    float4 p=SourcePositions[id.x];
    if(p.w==0) { Candidate[id.x]=p; return; }
    float4 v=LastMotion[id.x];
    float h=StepSeconds();
    float3 normal=SurfaceNormalAt(g);
    // A travelling, spatially varying pressure acts along the current surface normal.
    float phase=.017*p.x+.010*p.z-2.6*v.w;
    float strength=GustHeld!=0 ? GustForce : Wind;
    float magnitude=clamp(strength,-1800,1800)*(.92+.25*sin(phase)+.13*sin(1.63*phase+3.2*v.w));
    float3 air=normalize(float3(.16*cos(.8*v.w),1,.07));
    float3 acceleration=float3(0,0,-981) + normal*(dot(air,normal)*magnitude);
    Candidate[id.x]=float4(p.xyz+h*exp(-3.0*h)*v.xyz+h*h*acceleration,p.w);
}

// The widest stencil reaches two vertices. A six-vertex halo therefore contains
// every dependency of the three Jacobi iterations producing the central 8x8.
static const int TileWidth=20;
groupshared float4 Patch[2][TileWidth*TileWidth];

void DistanceConstraint(int2 g,int local,int bank,int2 offset,float restLength,float weight,float4 p,
                        inout float3 correction,inout float total)
{
    int2 other=g+offset;
    if(any(other<0) || other.x>=Columns || other.y>=Rows) return;
    float4 q=Patch[bank][local+offset.x+TileWidth*offset.y];
    float3 diff=q.xyz-p.xyz;
    float squared=dot(diff,diff);
    if(squared<1e-8) return;
    float ownShare=p.w/(p.w+q.w);
    correction+=weight*ownShare*(1-restLength*rsqrt(squared))*diff;
    total+=weight;
}

float4 ProjectParticle(int2 g,int local,int bank)
{
    float4 p=Patch[bank][local];
    if(p.w==0 || Dt<=0) return p;
    const int2 axial[4]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
    const int2 bias[4]={int2(-1,-1),int2(1,-1),int2(-1,1),int2(1,1)};
    float3 delta=0; float weight=0;
    [unroll] for(uint k=0;k<4;k++) {
        DistanceConstraint(g,local,bank,axial[k],Spacing,1,p,delta,weight);
        DistanceConstraint(g,local,bank,bias[k],Spacing*sqrt(2.),.62,p,delta,weight);
        // Second-neighbour links resist sharp folds; this is a bend-distance approximation.
        DistanceConstraint(g,local,bank,2*axial[k],2*Spacing,.15,p,delta,weight);
    }
    float3 q=p.xyz+1.55*delta/max(weight,1.);
    // A unilateral inextensible warp tether prevents cumulative stretching far from the rail.
    float3 pin=Rest(int2(g.x,0)), warp=q-pin;
    q=pin+warp*min(1.,(Spacing*g.y)*rsqrt(max(dot(warp,warp),1e-10)));
    float3 fromBall=q-Ball;
    if(dot(fromBall,fromBall)<ContactDistance*ContactDistance)
        q=Ball+ContactDistance*(dot(fromBall,fromBall)>1e-8 ? normalize(fromBall) : float3(0,-1,0));
    return float4(q,p.w);
}

[numthreads(8,8,1)]
void ProjectCloth(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID, uint lane : SV_GroupIndex)
{
    int2 origin=int2(group.xy)*8-6;
    for(int i=lane;i<TileWidth*TileWidth;i+=64) {
        int2 g=origin+int2(i%TileWidth,i/TileWidth);
        if(all(g>=0) && g.x<Columns && g.y<Rows) Patch[0][i]=SourcePositions[IndexOf(g)];
    }
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(int sweep=0;sweep<3;sweep++) {
        int margin=2*(sweep+1);
        int width=TileWidth-2*margin;
        for(int i=lane;i<width*width;i+=64) {
            int2 coord=margin+int2(i%width,i/width);
            int2 g=origin+coord;
            int local=coord.y*TileWidth+coord.x;
            if(all(g>=0) && g.x<Columns && g.y<Rows)
                Patch[1-(sweep&1)][local]=ProjectParticle(g,local,sweep&1);
        }
        GroupMemoryBarrierWithGroupSync();
    }
    int2 g=int2(group.xy*8+thread.xy);
    if(g.x<Columns && g.y<Rows) Candidate[IndexOf(g)]=Patch[1][(thread.y+6)*TileWidth+thread.x+6];
}

[numthreads(64,1,1)]
void AcceptCloth(uint3 id : SV_DispatchThreadID)
{
    if(id.x>=Columns*Rows) return;
    float h=StepSeconds();
    if(h<=0) return;
    float4 q=SourcePositions[id.x];
    float3 velocity=(q.xyz-Positions[id.x].xyz)/h;
    float3 radial=q.xyz-Ball;
    float d=length(radial);
    if(d<ContactDistance+.03 && d>.01) {
        float3 n=radial/d;
        float vn=dot(velocity,n);
        velocity=(velocity-vn*n)*exp(-5*h)+max(vn,0)*n;
    }
    Velocities[id.x]=float4(q.w==0 ? 0 : velocity,Velocities[id.x].w+h);
    Positions[id.x]=q;
}

[numthreads(64,1,1)]
void DrawCloth(uint3 id : SV_DispatchThreadID)
{
    if(id.x>=Columns*Rows) return;
    int2 g=Grid(id.x);
    float4 p=SourcePositions[id.x];
    Displacement[g]=float4(p.xyz-Rest(g),1);
    SurfaceBasis[g]=float4(SurfaceNormalAt(g),1);
}
