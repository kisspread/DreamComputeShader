// One listener packet per three simulation steps. Position is in tank cells.
StructuredBuffer<float4> InputData, X, U;
StructuredBuffer<uint> Tallies;
StructuredBuffer<float4> Volume;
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
    Packet[2]=uint4(Tallies[0],Tallies[1],Tallies[2],asuint(immersed));
    SizeOut[0]=3;
}

groupshared float4 Power[128];
groupshared float2 Moment[128];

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
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint jump=64;jump>0;jump>>=1)
    {
        if(lane<jump)
        {
            Power[lane]+=Power[lane+jump];
            Moment[lane]+=Moment[lane+jump];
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
    }
}
