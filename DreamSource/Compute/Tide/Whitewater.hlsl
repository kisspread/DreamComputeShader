// Secondary water particles. Q = position, phase; W = velocity, remaining life.
// Slots have a single writer. Dead slots sample the primary FLIP stream directly.
// Keeping these tracers massless avoids feeding extra volume into the tank.
StructuredBuffer<float4> InputData,CellsIn,Force,X,U,Aerosol,Motion;
RWStructuredBuffer<float4> Q,W;
RWStructuredBuffer<uint> Totals,Bins;
StructuredBuffer<uint> CountIn,Tallies;
RWStructuredBuffer<uint4> Stats;
static const uint Spray=1, Foam=2, Bubble=3;
static const int3 GridSize=int3(80,40,40);

uint hash32(uint h)
{
    h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu;
    return h^(h>>16);
}
float random01(uint h){return (hash32(h)>>8)/16777216.;}
uint indexOf(int3 c){return c.x+80*(c.y+40*c.z);}
float3 noiseVector(uint h){return float3(random01(h),random01(h+41),random01(h+83))*2-1;}

// Interpolate the updated FLIP velocity and differentiate the same eight
// density samples. Near a crest the gradient points back into the liquid.
float4 fluid(float3 p,out float3 inward)
{
    float3 q=p-.5;
    int3 base=int3(floor(q));
    float rho=0;
    float3 v=0;
    inward=0;
    [unroll]for(int j=0;j<8;j++)
    {
        int3 bits=int3(j&1,(j>>1)&1,j>>2);
        int3 c=base+bits;
        uint id=indexOf(clamp(c,0,GridSize-1));
        float4 g=CellsIn[id];
        float3 f=1-abs(q-c);
        float m=clamp(g.w,0,1.3);
        float weight=f.x*f.y*f.z*m;
        rho+=weight;
        v+=(g.xyz+Force[id].xyz)*weight;
        inward+=m*(bits*2-1)*f.yzx*f.zxy;
    }
    return float4(v/max(.01,rho),rho);
}
void countTransition(uint n)
{
    if(InputData[2].w!=0) InterlockedAdd(Totals[n],1u);
}
[numthreads(128,1,1)]
void Evolve(uint id:SV_DispatchThreadID)
{
    if(InputData[2].y==0){Q[id]=0;W[id]=0;return;}
    float4 k=InputData[0];
    float dt=k.w;
    uint seed=hash32(id+uint(InputData[2].z)*32768u);
    float4 pos=Q[id],vel=W[id];
    uint phase=uint(pos.w);
    float3 p=pos.xyz,v=vel.xyz;
    float life=vel.w-dt;
    float3 up=float3(sin(k.y),0,cos(k.y));
    float3 jitter=noiseVector(seed);
    if(phase==0)
    {
        uint source=seed%204800u;
        float4 drop=X[source];
        v=U[source].xyz;
        float speed=length(v);
        float energy=saturate((drop.w-.045)*1.5)*smoothstep(2.,13.,speed);
        if(random01(seed+19)>.39*energy || energy==0)return;
        p=drop.xyz;
        float3 inward;
        float4 f=fluid(p,inward);
        float3 n=normalize(-inward+up*.13);
        float eject=saturate((dot(v,n)+speed*.27)*.058);
        phase=f.w>.74?Bubble:(random01(seed+17)<.16+.72*eject?Spray:Foam);
        life=.58+random01(seed+12)*1.57;
        if(phase==Spray)
        {
            p+=n*.38;
            v+=n*(4.+10.*energy)+jitter*5.+up*3.;
            countTransition(0);
        }
        else if(phase==Bubble)
        {
            v=v*.55+f.xyz*.45-up*2.8;
            life*=1.4;
        }
    }
    else if(life>0)
    {
        float3 inward;
        float4 f=fluid(p,inward);
        if(phase==Spray)
        {
            v=(v-78.*dt*up)*exp(-.55*dt);
            // Only re-enter when the relative velocity points into the fluid.
            if(f.w>.49 && (dot(v-f.xyz,inward)>0 || f.w>.83))
            {
                phase=f.w>.80 || dot(v,up)<-13.?Bubble:Foam;
                v=lerp(v,f.xyz,.73);
                countTransition(1);
            }
        }
        else if(phase==Foam)
        {
            float3 outN=normalize(-inward+up*.06);
            float3 target=f.xyz+outN*clamp((f.w-.48)*11.,-4.,4.);
            v=lerp(v,target,1.-exp(-18.*dt))+jitter*.13;
            if(f.w>.88){phase=Bubble;countTransition(3);}
            else if(f.w<.075){phase=Spray;countTransition(0);}
        }
        else
        {
            v=lerp(v,f.xyz+up*(3.+2.*random01(id)),1.-exp(-9.*dt))+jitter*.11;
            if(f.w<.58){phase=Foam;life=min(life,1.28);countTransition(2);}
        }
    }
    p+=v*dt;
    if(k.x!=4 && p.z<34.1)
    {
        [unroll]for(int a=0;a<2;a++)
        {
            float2 d=p.xy-float2(a?50:32,20);
            if(max(abs(d.x),abs(d.y))<2.07)
            {
                int axis=abs(d.x)>abs(d.y)?0:1;
                float signOut=d[axis]<0?-1.:1.;
                p[axis]+=signOut*2.07-d[axis];
                v[axis]*=-.24;
            }
        }
    }
    [unroll]for(int a=0;a<3;a++)
    {
        if(p[a]<.1 || p[a]>GridSize[a]-.1)v[a]*=-.19;
        p[a]=clamp(p[a],.1,GridSize[a]-.1);
    }
    if(life<=0)
    {
        countTransition(4);
        Q[id]=0; W[id]=0;
    }
    else
    {
        Q[id]=float4(p,phase);
        W[id]=float4(v,life);
    }
}
// Three saturating 10-bit lanes in a single compact optical field. Never carry
// a saturated foam bin into the bubbles channel. Drop contended samples after
// eight attempts instead of an unbounded retry at a collapsing wavefront.
void blendAt(uint address,uint shift,uint units)
{
    if(!units)return;
    uint expected=Bins[address];
    [loop]for(uint i=0;i<8;i++)
    {
        uint room=1023u-((expected>>shift)&1023u);
        if(!room)return;
        uint before;
        InterlockedCompareExchange(Bins[address],expected,expected+(min(room,units)<<shift),before);
        if(before==expected)return;
        expected=before;
    }
}
[numthreads(128,1,1)]
void RenderMist(uint id:SV_DispatchThreadID)
{
    float4 particle=Aerosol[id];
    if(particle.w<1)return;
    float3 p=particle.xyz*2.-.5;
    int3 base=int3(floor(p));
    uint phase=uint(particle.w);
    float opacity=saturate(Motion[id].w*4.)*(phase==Spray?66.:phase==Foam?55.:29.);
    [unroll]for(int i=0;i<8;i++)
    {
        int3 c=base+int3(i&1,(i>>1)&1,i>>2);
        float3 w=1-abs(p-c);
        c=clamp(c,0,GridSize*2-1);
        blendAt(c.x+160*(c.y+80*c.z),(phase-1)*10,uint(round(opacity*w.x*w.y*w.z)));
    }
}
// Report is populated only on an explicit diagnostic invocation.
[numthreads(128,1,1)]
void Check(uint id:SV_DispatchThreadID)
{
    if(id==0)
    {
        Stats[0].x=CountIn[0];
        Stats[2]=uint4(Tallies[0],Tallies[1],Tallies[2],Tallies[3]);
        Stats[3].x=Tallies[4];
    }
    if(id<128000 && CellsIn[id].w>=.26) InterlockedAdd(Stats[0].y,1u);
    float4 p=X[id],v=U[id];
    if(!all(isfinite(p)) || !all(isfinite(v)) || any(p.xyz<0) || any(p.xyz>=GridSize))
        InterlockedAdd(Stats[0].w,1u);
    uint h=hash32(id^asuint(p.x)^hash32(asuint(p.y))^asuint(p.z)^hash32(asuint(p.w)));
    h=hash32(h^hash32(asuint(v.x))^asuint(v.y)^hash32(asuint(v.z)));
    InterlockedXor(Stats[0].z,h);
    if(id<32768)
    {
        float4 tracer=Aerosol[id],m=Motion[id];
        if(!all(isfinite(tracer)) || !all(isfinite(m)) || tracer.w<0 || tracer.w>3 ||
            any(tracer.xyz<0) || any(tracer.xyz>=GridSize)) InterlockedAdd(Stats[0].w,1u);
        uint phase=uint(tracer.w);
        if(phase==Spray)InterlockedAdd(Stats[1].x,1u);
        if(phase==Foam)InterlockedAdd(Stats[1].y,1u);
        if(phase==Bubble)InterlockedAdd(Stats[1].z,1u);
        if(phase>0)InterlockedAdd(Stats[1].w,1u);
    }
}
