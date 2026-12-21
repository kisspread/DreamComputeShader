// Visual reconstruction only. All volume, capture and buoyancy decisions use the CPU grid.
cbuffer DreamGlobals : register(b0)
{
    uint4 DcsOrigin : packoffset(c0);
    uint4 DcsExtent : packoffset(c1);
    float Delta : packoffset(c2.x);
    float Time : packoffset(c3.x);
};
StructuredBuffer<float4> Coarse;
StructuredBuffer<float4> Pots;
Texture2D<float4> History;
Texture2D<float4> Field;
Texture2D<float4> Advection;
RWTexture2D<float4> Transport;
RWTexture2D<float4> Resolved;
RWTexture2D<float4> Next;
RWTexture2D<float4> HeightOut;
RWTexture2D<float4> NormalOut;
SamplerState DcsLinearClamp : register(s0);

static const float2 Extent = float2(640,400);
static const int2 X = int2(1,0);
static const int2 Y = int2(0,1);

float4 ReadCell(int2 c)
{
    c=clamp(c,0,int2(127,79));
    return Coarse[c.y*128+c.x];
}

float4 CellData(float2 uv)
{
    float2 coord=uv*float2(128,80)-.5;
    int2 p=int2(floor(coord));
    float2 t=frac(coord);
    float4 a=ReadCell(p), b=ReadCell(p+X), c=ReadCell(p+Y), d=ReadCell(p+X+Y);
    float4 weights=float4((1-t.x)*(1-t.y),t.x*(1-t.y),(1-t.x)*t.y,t.x*t.y);
    // Solid neighbours have no data. Renormalize the remaining taps to keep
    // a calm pool level right up to a vertical container wall.
    weights*=step(0.0,float4(a.x,b.x,c.x,d.x));
    float mass=dot(weights,1.0);
    float4 data=(a*weights.x+b*weights.y+c*weights.z+d*weights.w)/max(mass,.001);
    return mass<.5 ? float4(-1,0,0,0) : data;
}

[numthreads(8,8,1)]
void DriftCS(uint3 id:SV_DispatchThreadID)
{
    if (any(id>=DcsExtent.xyz)) return;
    int2 p=id.xy;
    float2 uv=(p+.5)/DcsExtent.xy;
    float4 f=CellData(uv);
    Resolved[p]=f;
    float dt=clamp(Delta,0.0,.05);
    float wet=smoothstep(.006,.16,f.x);
    float formerStain=History[p].y;
    float stain=f.x<0 ? 0 : max(wet,max(0,formerStain-dt*.125));
    if (f.x<=.006)
    {
        Transport[p]=float4(0,stain,0,0);
        return;
    }

    // Transport only surface features. The retreat stain stays on the concrete.
    float2 origin=uv-f.yz*dt/Extent;
    float4 old=History.SampleLevel(DcsLinearClamp,origin,0);
    float2 dx=float2(1.0/DcsExtent.x,0),dy=float2(0,1.0/DcsExtent.y);
    float lap=History.SampleLevel(DcsLinearClamp,origin+dx,0).z
             +History.SampleLevel(DcsLinearClamp,origin-dx,0).z
             +History.SampleLevel(DcsLinearClamp,origin+dy,0).z
             +History.SampleLevel(DcsLinearClamp,origin-dy,0).z-4.0*old.z;
    // A bounded capillary oscillator riding on the velocity field. Visual
    // pitch is 2.5 cm, c=28 cm/s; c*dt/dx <= 0.56 at 20 Hz and higher.
    float drive=saturate(f.w*.85+length(f.yz)*.0035);
    float2 r=(uv-.5)*Extent;
    float seed=sin(dot(r,float2(.31,.14))-Time*11.9)*sin(.38*r.y+Time*8.71);
    float dz=clamp((old.w+dt*(125.44*lap-22*old.z+drive*seed*55))*exp(-dt*4),-9,9);
    float ripple=clamp(old.z+dt*dz,-.60,.60)*wet;
    float froth=max(old.x*exp(-dt*1.95),saturate(f.w)*(.66+.24*seed))*wet;
    Transport[p]=float4(froth,stain,ripple,dz*wet);
}

float HeightAt(int2 p,float center)
{
    p=clamp(p,0,int2(DcsExtent.xy)-1);
    float h=Field[p].x;
    return h<0 ? center : max(0,h+Advection[p].z);
}

[numthreads(8,8,1)]
void FinishCS(uint3 id:SV_DispatchThreadID)
{
    if (any(id>=DcsExtent.xyz)) return;
    int2 p=id.xy;
    float2 r=((p+.5)/DcsExtent.xy-.5)*Extent;
    float4 f=Field[p], history=Advection[p];
    float depth=max(f.x,0);
    float2 slope=float2(HeightAt(p+X,depth)-HeightAt(p-X,depth),HeightAt(p+Y,depth)-HeightAt(p-Y,depth))*.2;
    float wet=smoothstep(.006,.16,depth);
    float speed=length(f.yz);
    float breaking=smoothstep(.065,.40,length(slope))*smoothstep(4,75,speed);
    float energy=saturate(f.w+speed*.0055+abs(history.w)*.135+breaking)*wet;
    history.x=max(history.x,breaking*.72*wet);
    Next[p]=history;

    float t=Time;
    float2 cap=float2(cos(dot(r,float2(.32,.19))-t*5.1)+.51*sin(r.y*.54+t*8.9),
                      sin(dot(r,float2(-.26,.41))-t*7.4)+.63*cos(r.x*.42+t*6.1));
    slope+=cap*(.011+.114*energy)*wet;
    float3 n=normalize(float3(-slope,1));
    float h=max(0,depth+clamp(history.z,-.35*depth,.35*depth));
    float visibility=f.x<0 ? 0 : 1;
    [unroll] for (int i=0;i<4;++i)
    {
        float4 vessel=Pots[i];
        if(vessel.z>0 && depth<vessel.w)
            visibility*=smoothstep(vessel.z-1,vessel.z+2,distance(r,vessel.xy));
    }
    // Keep displacement continuous through the cutout to avoid a false trough at the hull.
    HeightOut[p]=float4(h,history.y,history.x,visibility);
    NormalOut[p]=float4(n.xy,energy,history.z);
}
