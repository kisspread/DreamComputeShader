// Two-dimensional finite-volume Saint-Venant equations with hydrostatic reconstruction.
// All distances here are centimetres. Fluxes across the two sides of a face carry the same water mass.
static const uint Width = 64;
static const float CellWidth = 10.0;
static const float Gravity = 981.0;

StructuredBuffer<float4> Control;
StructuredBuffer<float4> Previous;
RWStructuredBuffer<float4> Current;
RWStructuredBuffer<float4> Next;
RWTexture2D<float4> Offset;
RWTexture2D<float4> Normal;

bool InBasin(int2 p) { return all(p >= 0) && all(p < int(Width)); }
bool Solid(int2 p) { return (p.x == 31 || p.x == 32) && (p.y < 26 || p.y > 37); }
uint address(int2 p) { return uint(p.x) + Width * uint(p.y); }

[numthreads(8,8,1)]
void FillStillWater(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= Width)) return;
    int2 p = int2(id.xy);
    float2 xy = (float2(p) - 31.5) * CellWidth;
    float bed = -27.0 + 3.2*sin(xy.x/125.0) + 2.0*cos(xy.y/87.0);
    Next[address(p)] = Solid(p) ? float4(-1,0,0,0) : float4(-bed,0,0,bed);
}

[numthreads(8,8,1)]
void KickWater(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= Width)) return;
    float4 cmd = Control[0];
    if (cmd.w <= 0 || Solid(int2(round(cmd.yz)))) return;
    int2 p = int2(id.xy);
    float2 delta = float2(p) - cmd.yz;
    float radius = length(delta);
    if (radius >= 7.0) return;
    float4 s = Current[address(p)];
    if (s.x <= 0) return;
    // Move water radially without changing its mass. The smooth, compact impulse decays to zero at its boundary.
    float2 velocity = s.yz/s.x + cmd.w*(delta/2.2)*exp(-0.5*dot(delta,delta)/(2.2*2.2))*(1-smoothstep(5.0,7.0,radius));
    velocity *= min(1.0,160.0/max(length(velocity),0.001));
    Current[address(p)] = float4(s.x, s.x*velocity, s.w);
}

float4 Neighbor(int2 q, float4 center, float2 normal)
{
    float4 adjacent = center;
    if (InBasin(q))
    {
        adjacent = Previous[address(q)];
        if (adjacent.x >= 0) return adjacent;
    }
    // Ghost state of a sealed wall: reflect the normal discharge, preserve the tangential component.
    return float4(center.x, center.yz-2.0*normal*dot(center.yz,normal), center.w);
}

float3 OutgoingFlux(float4 left, float4 right, float2 normal)
{
    float faceBed = max(left.w,right.w);
    float hl = max(0.0,(left.x + left.w) - faceBed);
    float hr = max(0.0,(right.x + right.w) - faceBed);
    float2 ul = left.yz / max(left.x,0.001);
    float2 ur = right.yz / max(right.x,0.001);
    float vl = dot(ul,normal), vr = dot(ur,normal);
    float a = max(abs(vl)+sqrt(Gravity*hl), abs(vr)+sqrt(Gravity*hr));
    float mass = 0.5*(hl*vl+hr*vr-a*(hr-hl));
    float2 transport = 0.5*(hl*ul*vl+hr*ur*vr-a*(hr*ur-hl*ul));
    // The hydrostatic bed-source correction cancels the cell's reference pressure when faces are summed.
    // Writing the remaining pressure as a difference gives exactly zero in a quiescent lake over uneven ground.
    float pressure = 0.25*Gravity*(hr-hl)*(hr+hl);
    return float3(mass, transport + pressure*normal);
}

[numthreads(8,8,1)]
void AdvanceWater(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= Width)) return;
    int2 p = int2(id.xy);
    float4 c = Previous[address(p)];
    if (c.x < 0) { Next[address(p)]=c; return; }
    float3 flux = OutgoingFlux(c,Neighbor(p+int2(1,0),c,float2(1,0)),float2(1,0))
                + OutgoingFlux(c,Neighbor(p-int2(1,0),c,float2(-1,0)),float2(-1,0))
                + OutgoingFlux(c,Neighbor(p+int2(0,1),c,float2(0,1)),float2(0,1))
                + OutgoingFlux(c,Neighbor(p-int2(0,1),c,float2(0,-1)),float2(0,-1));
    float dt = Control[0].x;
    float3 state = c.xyz-(dt/CellWidth)*flux;
    state.yz *= 1.0/(1.0+0.19*dt); // bottom friction
    Next[address(p)] = float4(state,c.w);
}

float SurfaceAt(int2 q, float4 center)
{
    if (!InBasin(q)) return center.x+center.w;
    float4 s = Previous[address(q)];
    return s.x < 0 ? center.x+center.w : s.x+s.w;
}

[numthreads(8,8,1)]
void WriteWaterSurface(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= Width)) return;
    int2 p = int2(id.xy);
    float4 c = Previous[address(p)];
    if (c.x < 0) { Offset[p]=0; Normal[p]=float4(0,0,1,0); return; }
    float z = c.x+c.w;
    float2 slope = float2(SurfaceAt(p+int2(1,0),c)-SurfaceAt(p-int2(1,0),c),
                           SurfaceAt(p+int2(0,1),c)-SurfaceAt(p-int2(0,1),c))/(2.0*CellWidth);
    float2 velocity = c.yz/max(c.x,0.001);
    float ripple = saturate(0.18*abs(z) + 1.3*length(slope) + 0.009*length(velocity));
    Offset[p] = float4(0,0,z,1);
    Normal[p] = float4(normalize(float3(-slope,1.0)),ripple);
}
