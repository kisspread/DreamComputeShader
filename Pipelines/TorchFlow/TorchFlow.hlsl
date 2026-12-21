// State = (v_right, v_up, heat, soot). Texture row zero is the bottom of
// the sheet. Velocity is in cm/s. The card moves through the world-space gas.
// The same kernels handle one torch or a whole array. There is no interpolation
// between array slices. WickData[layer] = (time, step, horizontal drift, vertical drift).
cbuffer DreamGlobals : register(b0)
{
    uint4 DcsOrigin : packoffset(c0);
    uint4 DcsExtent : packoffset(c1);
};
#define Size int2(DcsExtent.xy)
StructuredBuffer<float4> WickData;
Texture2DArray<float4> Field;
Texture2DArray<float> PressureIn;
Texture2DArray<float> DivIn;
RWTexture2DArray<float4> Result;
RWTexture2DArray<float> ScalarOut;
SamplerState DcsLinearClamp : register(s0);

static const float2 Domain = float2(96,120);
static const float2 Wick = float2(48,18);
static const int2 X = int2(1,0);
static const int2 Y = int2(0,1);

float4 Read(int2 p, uint layer) { return Field.Load(int4(clamp(p, 0, Size - 1), layer, 0)); }
float P(int2 p, uint layer) { return PressureIn.Load(int4(p, layer, 0)); } // Exterior pressure is zero.
float4 SampleField(float2 uv, uint layer)
{
    return Field.SampleLevel(DcsLinearClamp, float3(uv, layer), 0);
}

[numthreads(8,8,1)]
void AdvectCS(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(id >= DcsExtent.xyz)) return;
    uint layer = id.z;
    float Dt = WickData[layer].y;
    float2 Impulse = WickData[layer].zw;
    float2 uv = (float2(p) + 0.5) / Size;
    // Midpoint backtrace. Moving the source translates existing eddies in the
    // opposite direction, without adding spurious momentum on camera orbits.
    float2 h = Dt / Domain;
    float2 v = Read(p, layer).xy - Impulse;
    float2 mid = SampleField(uv - 0.5 * h * v, layer).xy;
    float2 from = uv - h * (mid - Impulse);
    float4 gas = SampleField(from, layer);
    // Limited anti-diffusion to preserve thin, winding filaments.
    float2 texel = 1.0 / Size;
    float2 avg = (SampleField(from+texel*X, layer).zw + SampleField(from-texel*X, layer).zw +
                  SampleField(from+texel*Y, layer).zw + SampleField(from-texel*Y, layer).zw)*0.25;
    float2 corrected = gas.zw + 0.34 * (gas.zw - avg);
    int2 q = int2(floor(from * Size - 0.5));
    float2 a = Read(q, layer).zw, b = Read(q+X, layer).zw, c = Read(q+Y, layer).zw, d = Read(q+X+Y, layer).zw;
    gas.zw = clamp(corrected,min(min(a,b),min(c,d)),max(max(a,b),max(c,d)));
    if (any(from <= 0) || any(from >= 1)) gas = 0;
    Result[id] = gas;
}

float Curl(int2 p, uint layer)
{
    return 0.5 * (Read(p+X, layer).y - Read(p-X, layer).y - Read(p+Y, layer).x + Read(p-Y, layer).x);
}

[numthreads(8,8,1)]
void ForceCS(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(id >= DcsExtent.xyz)) return;
    uint layer = id.z;
    float Dt = WickData[layer].y;
    float2 r = (float2(p)+0.5) * Domain / Size - Wick;
    float4 gas = Read(p, layer);
    float2 vel = gas.xy;
    float heat = max(0, gas.z * exp(-1.90*Dt) - 0.38*Dt);
    float soot = max(0, gas.w * exp(-1.26*Dt) - 0.15*Dt);
    // Outer cells vent to the room. Cool before reaching the finite boundary
    // so a hard sideways swing can't paint the edge of the rectangle.
    float vent = smoothstep(26,47,abs(r.x) + 3.5*sin(r.y*0.39+tanh(vel.y)));
    heat = max(0, heat - Dt * vent * (6.0 + heat*10));
    soot *= exp(-Dt * vent * 13.0);

    // Vorticity confinement cancels part of the numerical loss of rotation.
    float2 grad = float2(abs(Curl(p+X, layer))-abs(Curl(p-X, layer)), abs(Curl(p+Y, layer))-abs(Curl(p-Y, layer)));
    float2 n = grad * rsqrt(dot(grad,grad)+1.e-4);
    vel += float2(n.y,-n.x) * (Curl(p, layer) * 20.0 * Dt);
    float t = WickData[layer].x;
    float sway = 0.62*sin(6.73*t) + 0.46*sin(9.47*t+1.81) + 0.28*sin(17.17*t+0.48);
    float draft = 19*sin(t*2.41 + r.y*0.077) + 15*sin(t*5.32 - r.y*0.148);
    // Solenoidal perturbations add detail at the shear layer of the rising jet.
    float u = 0.63*r.x + 1.4*sin(5.91*t);
    float v = 0.49*r.y - 29.6*t;
    vel += Dt * (58*soot) * float2(0.78*sin(u)*cos(v),-cos(u)*sin(v));
    vel *= exp(-Dt*1.25);
    vel += Dt * float2(draft*3.95, 178*heat + 60*soot);

    // An uneven bed of hot fuel. The strongest updraft moves between coals.
    if (abs(r.x) < 10 && abs(r.y) < 9)
    {
        float coal = 0.65*sin(1.7*r.x + t*21) + 0.35*sin(3.41*r.x - t*13);
        float2 src = float2((r.x - 1.1*sway)/5.25, (r.y-1.1)/3.55);
        float mask = 1 - smoothstep(0.32,1.07,dot(src,src) + 0.18*coal);
        float jet = exp(-0.16 * pow(abs(r.x-2.25*sway),2));
        float pulse = 1+0.11*sin(12.7*t)+0.09*sin(25.43*t+1);
        float2 push = float2(47*sway + 14*coal, (50+40*jet+20*coal)*pulse);
        vel = lerp(vel,push,mask * (1-exp(-42*Dt)));
        heat = max(heat, mask * (0.40+0.74*jet+0.21*coal)*pulse);
        soot = max(soot, mask*(0.35+0.67*jet+0.20*coal));
    }
    float2 edge = min(p+0.5,Size-p-0.5);
    float open = smoothstep(0,6,min(edge.x,edge.y));
    Result[id] = float4(clamp(vel,-210,210),heat,soot)*open;
}

// A matched forward/backward difference pair avoids checkerboard pressure.
// The constant cell size is folded into the pressure impulse.
[numthreads(8,8,1)]
void DivergenceCS(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(id >= DcsExtent.xyz)) return;
    uint layer = id.z;
    float2 v = Read(p, layer).xy;
    float div = (Read(p+X, layer).x-v.x) + (Read(p+Y, layer).y-v.y);
    ScalarOut[id] = div;
}

[numthreads(8,8,1)]
void JacobiCS(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(id >= DcsExtent.xyz)) return;
    uint layer = id.z;
    float div = DivIn.Load(int4(id,0));
    float solve = (P(p+X, layer)+P(p-X, layer)+P(p+Y, layer)+P(p-Y, layer)-div)*0.25;
    ScalarOut[id] = lerp(P(p, layer),solve,0.84)*0.998;
}

[numthreads(8,8,1)]
void ProjectCS(uint3 id : SV_DispatchThreadID)
{
    int2 p = id.xy;
    if (any(id >= DcsExtent.xyz)) return;
    uint layer = id.z;
    float4 gas = Read(p, layer);
    gas.xy -= P(p, layer) - float2(P(p-X, layer),P(p-Y, layer));
    Result[id] = gas;
}
