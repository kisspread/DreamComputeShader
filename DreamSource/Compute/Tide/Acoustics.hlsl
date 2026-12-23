// One listener packet per three simulation steps. Position is in tank cells.
StructuredBuffer<float4> InputData, X, U;
StructuredBuffer<uint> Tallies;
StructuredBuffer<float4> Volume, VesselIn;
RWStructuredBuffer<uint4> Packet;
RWStructuredBuffer<uint> SizeOut;

[numthreads(1,1,1)]
void Listener(uint id : SV_DispatchThreadID)
{
    int3 c=int3(floor(InputData[1].xyz));
    float immersed=0;
    if(all(c>=0) && all(c<int3(80,40,40)))
        immersed=smoothstep(.22,.68,Volume[c.x+80*(c.y+40*c.z)].w);
    Packet[0]=0; Packet[1]=0;
    if(InputData[0].x==4)
    {
        // Match the propeller location in G2P. Sample submerged cells behind
        // the transom so the small wake is not averaged over the entire tank.
        float4 hull=VesselIn[0];
        float2 dir=float2(cos(hull.w),sin(hull.w));
        float3 stern=hull.xyz-float3(dir*5.,1.);
        float3 velocity=VesselIn[1].xyz;
        float energy=0, wet=0;
        [unroll] for(int j=0;j<9;j++)
        {
            float2 xy=stern.xy-dir*float(j/3)+float2(-dir.y,dir.x)*(float(j%3)-1.);
            int3 q=clamp(int3(xy,stern.z-.5),0,int3(79,39,39));
            float4 cell=Volume[q.x+80*(q.y+40*q.z)];
            float3 slip=velocity-cell.xyz;
            energy+=dot(slip,slip)*saturate(cell.w);
            wet+=saturate(cell.w);
        }
        float churn=(.55*length(velocity.xy)+.45*sqrt(energy/max(wet,.01)));
        Packet[1].z=asuint(saturate((churn-1.)/24.)*saturate(wet*.35));
        uint2 pos=uint2(round(saturate(stern.xy/float2(80.,40.))*65535.));
        Packet[1].w=pos.x|(pos.y<<16);
    }
    Packet[2]=uint4(Tallies[0],Tallies[1],Tallies[2],asuint(immersed));
    SizeOut[0]=3;
}

groupshared float4 Power[128];
groupshared float2 Moment[128];
groupshared float2 Walls[128];

[numthreads(128,1,1)]
void Measure(uint id : SV_DispatchThreadID, uint lane : SV_GroupIndex)
{
    // Sample 32,768 of 204,800 primary particles even with secondary foam disabled.
    uint i=(id*25u)/4u;
    float4 p=X[i], v=U[i];
    float speed=saturate((length(v.xyz)-1.5)/40.);
    float strike=v.w*v.w;
    float spray=p.w*speed;
    float weight=.12*speed*speed+strike+spray;
    Power[lane]=float4(speed*speed,strike,spray,weight);
    Moment[lane]=weight*p.xy/float2(80,40);
    // In the rocking tank, use the two unused boat lanes for the two ends.
    // Incoming momentum followed by the up-rush at a rigid boundary. Ignore
    // the outgoing backwash so a single breaker does not strike twice.
    bool rocking=InputData[0].x==2;
    if(rocking)
    {
        float2 distanceToEnd=float2(p.x,80.-p.x);
        float2 incoming=saturate((float2(-v.x,v.x)-3.)/32.);
        float lift=saturate((v.z-3.)/28.);
        float2 endWeight=saturate(1.-distanceToEnd/6.);
        Walls[lane]=endWeight*(incoming*incoming+.8*lift*lift+strike);
    }
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint jump=64;jump>0;jump>>=1)
    {
        if(lane<jump)
        {
            Power[lane]+=Power[lane+jump];
            Moment[lane]+=Moment[lane+jump];
            if(rocking) Walls[lane]+=Walls[lane+jump];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane==0)
    {
        // 12 fractional bits. Even 32768 * 2.12 * 4096 fits in uint.
        uint4 a=uint4(round(Power[0]*4096.));
        uint2 b=uint2(round(Moment[0]*4096.));
        InterlockedAdd(Packet[0].x,a.x);
        InterlockedAdd(Packet[0].y,a.y);
        InterlockedAdd(Packet[0].z,a.z);
        InterlockedAdd(Packet[0].w,a.w);
        InterlockedAdd(Packet[1].x,b.x);
        InterlockedAdd(Packet[1].y,b.y);
        if(rocking)
        {
            uint2 ends=uint2(round(Walls[0]*4096.));
            InterlockedAdd(Packet[1].z,ends.x);
            InterlockedAdd(Packet[1].w,ends.y);
        }
    }
}
