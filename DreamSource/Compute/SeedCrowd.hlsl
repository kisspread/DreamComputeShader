// Full HLSL entry. The DCS runtime reflects this group's layout.
RWStructuredBuffer<float4> AgentsOut;

[numthreads(64, 1, 1)]
void SeedAgents(uint3 id : SV_DispatchThreadID)
{
    uint count, stride;
    AgentsOut.GetDimensions(count, stride);
    if (id.x >= count) return;
    const float angle = float(id.x % 32) * 0.19634954 + float(id.x / 32) * 2.39996323;
    const float radius = 380.0 + 45.0 * (id.x / 32);
    AgentsOut[id.x] = float4(angle, radius, float(id.x), 0);
}
