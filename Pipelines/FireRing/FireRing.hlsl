// Sheet coordinates in cm. +x = right, +y = up the sheet, +z = sheet normal.
// The torus lives in 3D. Only points near its intersection with z=0 repel gas.
cbuffer DreamGlobals : register(b0)
{
    uint4 DcsOrigin : packoffset(c0);
    uint4 DcsExtent : packoffset(c1);
};
StructuredBuffer<float4> Controls;
Texture2D<float4> Field;
Texture2D<float4> Wall;
Texture2D<float> PIn;
Texture2D<float> DivIn;
RWTexture2D<float4> Surface;
RWTexture2D<float4> Result;
RWTexture2D<float> ScalarOut;
SamplerState DcsLinearClamp : register(s0);
#define Size int2(DcsExtent.xy)
static const int2 X = int2(1,0);
static const int2 Y = int2(0,1);
float2 Position(int2 p) { return (float2(p)+0.5)*0.5-float2(88,13); }
float4 Gas(int2 p) { return Field.Load(int3(clamp(p,0,Size-1),0)); }
float4 Solid(int2 p) { return Wall.Load(int3(clamp(p,0,Size-1),0)); }
float P(int2 p) { return PIn.Load(int3(p,0)); }

[numthreads(8,8,1)]
void SliceCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= DcsExtent.xyz)) return;
    float3 q = float3(Position(id.xy),0) - Controls[0].xyz;
    float3 axis = Controls[1].xyz;
    float h = dot(q,axis);
    float dist = length(float2(length(q-axis*h)-27.0,h))-7.5;
    float3 v = Controls[2].xyz + cross(Controls[3].xyz,q);
    Surface[id.xy] = Controls[0].w > 0.5 ? float4(dist,v.xy,0) : float4(1000,0,0,0);
}

float2 BoundaryVelocity(int2 p, float2 v)
{
    float4 w = Solid(p);
    if (w.x > 3.0) return v;
    if (w.x < 0) return w.yz;
    float2 normal = float2(Solid(p+X).x-Solid(p-X).x, Solid(p+Y).x-Solid(p-Y).x);
    normal *= rsqrt(dot(normal,normal)+1.e-6);
    float2 rel = v - w.yz;
    float weight = 1.0-smoothstep(0,3,w.x);
    // Slip along the metal. Match its normal velocity and entrain some gas.
    rel -= weight*min(0,dot(rel,normal))*normal;
    return w.yz + rel*(1.0-0.14*weight);
}

[numthreads(8,8,1)]
void AdvectCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= DcsExtent.xyz)) return;
    int2 p = id.xy;
    float4 w = Solid(p);
    if (w.x<0) { Result[p] = float4(w.yz,0,0); return; }
    float2 uv = (p+0.5)/Size;
    float2 h = (2.0*Controls[3].w)/Size;
    float2 mid = Field.SampleLevel(DcsLinearClamp,uv-0.5*h*Gas(p).xy,0).xy;
    float2 delta = h * BoundaryVelocity(p,mid);
    // Stop the characteristic at the first wall hit instead of sampling through metal.
    if (w.x < 10)
    {
        [unroll] for (int k=1; k<=5; ++k)
        {
            if (Wall.SampleLevel(DcsLinearClamp,uv-delta*(k*0.2),0).x < 0)
            {
                delta *= (k-1)*0.2;
                break;
            }
        }
    }
    float2 from = uv-delta;
    float4 g = Field.SampleLevel(DcsLinearClamp,from,0);
    float2 dx = float2(1.0/Size.x,0), dy=float2(0,1.0/Size.y);
    float2 avg = (Field.SampleLevel(DcsLinearClamp,from+dx,0).zw + Field.SampleLevel(DcsLinearClamp,from-dx,0).zw +
                  Field.SampleLevel(DcsLinearClamp,from+dy,0).zw + Field.SampleLevel(DcsLinearClamp,from-dy,0).zw)*0.25;
    int2 q = int2(floor(from*Size-0.5));
    float2 a=Gas(q).zw, b=Gas(q+X).zw, c=Gas(q+Y).zw, d=Gas(q+X+Y).zw;
    g.zw=clamp(g.zw+0.32*(g.zw-avg),min(min(a,b),min(c,d)),max(max(a,b),max(c,d)));
    Result[p] = (any(from<=0) || any(from>=1)) ? 0 : g;
}

float Curl(int2 p)
{
    return 0.5*(Gas(p+X).y-Gas(p-X).y-Gas(p+Y).x+Gas(p-Y).x);
}

[numthreads(8,8,1)]
void BurnCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= DcsExtent.xyz)) return;
    int2 p = id.xy;
    float4 w = Solid(p);
    if (w.x < 0) { Result[p]=float4(w.yz,0,0); return; }
    float t=Controls[1].w, dt=Controls[3].w;
    float2 r=Position(p);
    float4 gas=Gas(p);
    float heat=max(0,gas.z*exp(-2.18*dt)-0.40*dt);
    float smoke=max(0,gas.w*exp(-0.91*dt)-0.085*dt);
    float2 v=gas.xy*exp(-1.14*dt);
    float2 grad=float2(abs(Curl(p+X))-abs(Curl(p-X)),abs(Curl(p+Y))-abs(Curl(p-Y)));
    float2 n=grad*rsqrt(dot(grad,grad)+1.e-4);
    v+=dt*float2(n.y,-n.x)*(Curl(p)*15.5);
    float breeze=28*sin(t*3.11+0.074*r.y)+26*cos(t*4.15-0.16*r.y);
    v+=dt*float2(2.6*breeze+Controls[2].w,260*heat+78*smoke);
    // Three separate burning regions at the lip. The outer jets lean inward.
    if (abs(r.x)<28 && abs(r.y)<12)
    {
        float x=r.x+2.8*sin(6.47*t+0.19*r.x)+1.7*sin(t*12.05);
        float jet=exp(-0.033*pow(abs(x),2))+
            exp(-0.052*pow(abs(abs(x)-15),2))*(0.63+0.25*sin(t*8.3+r.x*0.14));
        float noise=sin(r.x*0.79+17*t)*0.5+sin(r.x*1.49-t*9.3)*0.5;
        float bed=(1-smoothstep(19,25,abs(r.x)))*(1-smoothstep(2,8,abs(r.y-0.4)));
        float feed=saturate(0.13+jet+0.20*noise);
        float2 push=float2(-2.25*r.x+26*sin(t*9.3+r.x*0.16), 42+90*feed+18*noise);
        v=lerp(v,push,bed*(1-exp(-40*dt)));
        heat=max(heat,bed*(0.25+0.82*feed)*(1+0.14*sin(12*t+0.28*r.x)));
        smoke=max(smoke,bed*(0.27+0.78*feed));
    }
    float2 edge=min(p+0.5,Size-p-0.5);
    float vent=smoothstep(0,10,min(edge.x,edge.y));
    Result[p]=float4(clamp(BoundaryVelocity(p,v),-265,265),heat,smoke)*vent;
}

[numthreads(8,8,1)]
void DivergenceCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= DcsExtent.xyz)) return;
    int2 p=id.xy;
    float2 v=Gas(p).xy;
    ScalarOut[p] = Solid(p).x < 0 ? 0 : (Gas(p+X).x-v.x)+(Gas(p+Y).y-v.y);
}

float Neighbor(int2 p,float center) { return Solid(p).x<0 ? center : P(p); }
[numthreads(8,8,1)]
void JacobiCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= DcsExtent.xyz)) return;
    int2 p=id.xy;
    // Homogeneous Neumann boundary at solid cells.
    float s=P(p);
    float pressure=0.25*(Neighbor(p+X,s)+Neighbor(p-X,s)+Neighbor(p+Y,s)+Neighbor(p-Y,s)-DivIn[p]);
    ScalarOut[p]=Solid(p).x<0 ? 0 : lerp(s,pressure,0.83)*0.998;
}

[numthreads(8,8,1)]
void ProjectCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= DcsExtent.xyz)) return;
    int2 p=id.xy;
    float4 g=Gas(p);
    float s=P(p);
    g.xy-=s-float2(Neighbor(p-X,s),Neighbor(p-Y,s));
    g.xy=clamp(BoundaryVelocity(p,g.xy),-265,265);
    g.zw*=smoothstep(-0.15,0.65,Solid(p).x);
    Result[p]=g;
}
