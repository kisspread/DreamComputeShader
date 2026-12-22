// Cloud Surfing (Lumaris, MIT), upstream FS_TRANS, FS_MS and FS_SKY.
// See LICENSE.CloudSurfing.txt for the upstream MIT terms.
// All lengths in this file are kilometers. Each entry is dispatched by CloudSurfing.dcomp.
Texture2D<float4> TransLut;
Texture2D<float4> MultiLut;
StructuredBuffer<float4> Camera;
RWTexture2D<float4> OutLut;
SamplerState DcsLinearWrap;

static const float GroundRadius = 6360.0;
static const float AtmosphereRadius = 6460.0;
static const float Pi = 3.14159265359;

void Atmosphere(float h, out float3 ray, out float mie, out float3 extinction)
{
    float dr = exp(-h / 8.0), dm = exp(-h / 1.2);
    ray = float3(5.802, 13.558, 33.1) * 1e-3 * dr;
    mie = 3.996e-3 * dm;
    float ozone = max(0.0, 1.0 - abs(h - 25.0) / 15.0);
    extinction = ray + (3.996e-3 + 4.4e-3) * dm + float3(.650, 1.881, .085) * 1e-3 * ozone;
}

bool SphereRoots(float a, float mu, float s, float radius, out float nearT, out float farT)
{
    float disc = (radius - a * s) * (radius + a * s);
    nearT = farT = 0.0;
    if (disc < 0.0) return false;
    float sq = sqrt(disc), b = a * mu, c = (a - radius) * (a + radius);
    if (b > 0.0)
    {
        nearT = -b - sq;
        farT = c / nearT;
    }
    else
    {
        farT = -b + sq;
        nearT = abs(farT) > 1e-9 ? c / farT : 0.0;
    }
    return true;
}

float3 Transmittance(float h, float cz)
{
    float2 edge = 0.5 / float2(256, 64);
    float2 uv = clamp(float2(0.5 + 0.5 * cz, h / 100.0), edge, 1.0 - edge);
    return TransLut.SampleLevel(DcsLinearWrap, uv, 0).rgb;
}

float RayPhase(float c) { return 3.0 / (16.0 * Pi) * (1.0 + c * c); }
float MiePhase(float c)
{
    const float g = .8;
    return 3.0 / (8.0 * Pi) * (1.0 - g * g) * (1.0 + c * c)
        / ((2.0 + g * g) * pow(1.0 + g * g - 2.0 * g * c, 1.5));
}

[numthreads(8, 8, 1)]
void BakeTransCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(256, 64))) return;
    float2 uv = (float2(id.xy) + .5) / float2(256, 64);
    float cz = uv.x * 2.0 - 1.0, a = GroundRadius + uv.y * 100.0;
    float s = sqrt(max(0.0, 1.0 - cz * cz)), t1, t2;
    if (SphereRoots(a, cz, s, GroundRadius, t1, t2) && t1 > 0.0)
    {
        OutLut[id.xy] = float4(0, 0, 0, 1);
        return;
    }
    SphereRoots(a, cz, s, AtmosphereRadius, t1, t2);
    float tMax = max(t2, 0.0), prev = 0;
    float3 od = 0;
    [loop] for (int i = 0; i < 48; ++i)
    {
        float t = tMax * pow((i+.5)/48.0, 1.5);
        float end = tMax * pow((i+1.0)/48.0, 1.5);
        float3 ray, ext;
        float mie;
        Atmosphere(length(float2(s*t, a+cz*t))-GroundRadius, ray, mie, ext);
        od += ext * (end-prev);
        prev = end;
    }
    OutLut[id.xy] = float4(exp(-od), 1);
}

[numthreads(8, 8, 1)]
void BakeMSCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(32, 32))) return;
    float2 uv = (float2(id.xy) + .5) / 32.0;
    float cz = uv.x * 2.0 - 1.0, a = GroundRadius + max(uv.y * 100.0, .01);
    float3 sun = float3(sqrt(max(0.0, 1.0-cz*cz)), cz, 0);
    float3 lumT = 0, fms = 0;
    [loop] for (int i=0; i<8; ++i)
    {
        [loop] for (int j=0; j<8; ++j)
        {
            float theta = Pi*(i+.5)/8.0, phi = acos(1.0-2.0*(j+.5)/8.0);
            float3 rd = float3(cos(theta)*sin(phi), cos(phi), sin(theta)*sin(phi));
            float s = length(rd.xz), t1, t2;
            bool ground = SphereRoots(a, rd.y, s, GroundRadius, t1, t2) && t1 > 0;
            float tMax = t1;
            if (!ground) { SphereRoots(a, rd.y, s, AtmosphereRadius, t1, t2); tMax = t2; }
            float c = dot(rd, sun), prev = 0;
            float3 tr = 1, lum = 0, lf = 0;
            [loop] for (int k=0; k<20; ++k)
            {
                float t = tMax*(k+.3)/20.0, dt = t-prev; prev=t;
                float3 pos = float3(0,a,0) + rd*t, ray, ext;
                float h=length(pos)-GroundRadius, mie;
                Atmosphere(h, ray, mie, ext);
                float3 st=exp(-dt*ext);
                lf += tr * ((ray+mie)*(1.0-st)) / ext;
                float3 ins=(ray*RayPhase(c)+mie*MiePhase(c))*Transmittance(h,dot(normalize(pos),sun));
                lum += tr * ins*(1.0-st)/ext; tr *= st;
            }
            if (ground) {
                float groundCz = dot(normalize(float3(0,a,0)+rd*tMax),sun);
                lum += tr*.3/Pi*Transmittance(0,groundCz)*max(0.0,groundCz);
            }
            fms += lf/64.0; lumT += lum/64.0;
        }
    }
    OutLut[id.xy] = float4(lumT/(1.0-fms), 1);
}

[numthreads(8, 8, 1)]
void BakeSkyCS(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(256, 160))) return;
    float2 uv = (float2(id.xy)+.5) / float2(256,160);
    float3 localKm = Camera[0].xyz * .001;
    float3 centerToCamera = localKm + float3(0, 0, GroundRadius);
    float alt = max(.001, localKm.z + dot(localKm.xy, localKm.xy)/(length(centerToCamera)+centerToCamera.z));
    float cz = clamp(dot(normalize(centerToCamera), Camera[4].xyz), -1.0, 1.0);
    float c = uv.y * 2.0 - 1.0;
    float dip = atan2(sqrt(alt * (2.0*GroundRadius + alt)), GroundRadius);
    float elevation = clamp(sign(c)*c*c*.5*Pi - dip, -.5*Pi, .5*Pi);
    float az = uv.x*2.0*Pi;
    float3 rd = float3(cos(elevation)*cos(az), sin(elevation), cos(elevation)*sin(az));
    float3 sun = float3(sqrt(max(0.0,1.0-cz*cz)), cz, 0);
    float a = GroundRadius+alt, s=length(rd.xz), t1,t2;
    bool ground=SphereRoots(a,rd.y,s,GroundRadius,t1,t2) && t1>0;
    float tMax=t1;
    if (!ground) { SphereRoots(a,rd.y,s,AtmosphereRadius,t1,t2); tMax=max(t2,0.0); }
    float cs=dot(rd,sun), pr=RayPhase(cs), pm=MiePhase(cs), prev=0;
    float3 lum=0,tr=1;
    [loop] for (int i=0; i<40; ++i)
    {
        float x=(i+.4)/40.0, t=tMax*x*x;
        float end=tMax*pow((i+1.0)/40.0,2.0), dt=end-prev; prev=end;
        float3 pos=float3(0,a,0)+rd*t,ray,ext;
        float h=max(length(pos)-GroundRadius,0.0),mie;
        Atmosphere(h,ray,mie,ext);
        float3 st=exp(-dt*ext);
        float localCz=dot(normalize(pos),sun);
        float2 msUV=clamp(float2(.5+.5*localCz,h/100.0),.5/32.0,1.0-.5/32.0);
        float3 ins=(ray*pr+mie*pm)*Transmittance(h,localCz)
            + MultiLut.SampleLevel(DcsLinearWrap,msUV,0).rgb*(ray+mie);
        lum+=tr*ins*(1.0-st)/ext; tr*=st;
    }
    OutLut[id.xy]=float4(lum,1);
}
