// Exact unsigned counters. A station's fixed service slot covers the operations
// granted in one tick. This models a brownout queue, not electrical transients.
struct Station { uint4 Stock; uint4 Meter; };
StructuredBuffer<Station> Current;
StructuredBuffer<uint4> Routes; // next, previous, pump litres/tick, feed phase
StructuredBuffer<uint> Clock;
StructuredBuffer<uint4> Accepted;
RWStructuredBuffer<uint4> Dispatches;
RWStructuredBuffer<Station> Accounts;
cbuffer DreamGlobals : register(b0)
{
    uint4 Origin : packoffset(c0);
    uint4 Extent : packoffset(c1);
    uint Budget : packoffset(c2.x);
    uint Collect : packoffset(c3.x);
    uint Pump : packoffset(c4.x);
    uint Offline : packoffset(c5.x);
};

groupshared uint Requests;

[numthreads(32,1,1)]
void AllocateCS(uint3 id:SV_DispatchThreadID, uint lane:SV_GroupIndex)
{
    if(lane==0) Requests=0;
    GroupMemoryBarrierWithGroupSync();
    uint tick=Clock[0];
    uint rank=(lane-tick)&31u;
    uint4 order=0;
    // Never return before the group barrier, including the partial last circuit.
    if(id.x<Extent.x)
    {
        uint4 route=Routes[id.x];
        uint4 s=Current[id.x].Stock;
        uint4 d=Current[route.x].Stock;
        bool supply=((tick+route.w)&3u)!=3u;
        order.x=Pump ? min(3000u-d.x,route.z) : 0u;
        if((s.z!=0 || supply) && ((s.z&128u)==0 || d.y<8))
            order.y=1u|((s.z>>7u)<<1u);
        order.z=(s.y>0 && s.x>=20 && s.w<8) ? 1u : 0u;
        order.w=(Collect && (tick&1u)==0 && s.w>0) ? 1u : 0u;
        if(any(order!=0)) InterlockedOr(Requests,1u<<rank);
    }
    GroupMemoryBarrierWithGroupSync();
    if(id.x>=Extent.x) return;
    uint earlier=countbits(Requests&((1u<<rank)-1u));
    Dispatches[id.x]=(earlier<Budget && id.x/32u!=Offline) ? order : uint4(0,0,0,0);
}

[numthreads(64,1,1)]
void GatherCS(uint3 id:SV_DispatchThreadID)
{
    if(id.x>=Extent.x) return;
    uint4 route=Routes[id.x];
    Station n=Accounts[id.x];
    uint4 src=Accepted[route.y], op=Accepted[id.x];
    uint feed=(op.y!=0 && ((Clock[0]+route.w)&3u)!=3u) ? 1u : 0u;
    n.Stock.x=n.Stock.x+src.x-20u*op.z;
    n.Stock.y=n.Stock.y+(src.y>>1u)-op.z;
    if(op.y) n.Stock.z=((n.Stock.z<<1u)&255u)|feed;
    n.Stock.w=n.Stock.w+op.z-op.w;
    n.Meter+=uint4(op.x,feed,op.w,any(op!=0)?1u:0u);
    Accounts[id.x]=n;
}
