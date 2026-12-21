// Local FLIP / PIC detail, cm and seconds. Pressure uses a 5 cm cell width.
// This domain is a dissipative spray cache. Crossing its open faces retires
// the tracer, without changing the conserved water budget on the CPU.
StructuredBuffer<float4> Emit,X,U,G,Change;
RWStructuredBuffer<float4> Pos,Vel,Field,DeltaV;
StructuredBuffer<uint4> Total;
RWStructuredBuffer<uint4> Acc;
StructuredBuffer<float> Last;
StructuredBuffer<float2> D;
RWStructuredBuffer<float2> Divergence;
RWStructuredBuffer<float> Next;
RWTexture2D<float4> OutImage;

static const float3 Corner=float3(-36,-60,0);
static const int3 Size=int3(32,24,16);
static const int3 Axis[3]={int3(1,0,0),int3(0,1,0),int3(0,0,1)};
uint addr(int3 q){return q.x+32*(q.y+24*q.z);}
int3 xyz(uint i){return int3(i%32,(i/32)%24,i/768);}
bool inside(int3 c){return all(c>=0)&&all(c<Size);}
uint hash32(uint h){h^=h>>16;h*=0x7feb352du;h^=h>>15;h*=0x846ca68bu;return h^(h>>16);}
float unit(uint h){return (hash32(h)>>8)/16777216.;}
float weight(float3 p,int3 q)
{
    float3 f=1.-abs(p-q);
    return f.x*f.y*f.z;
}
int3 bits(int j){return int3(j&1,(j>>1)&1,j>>2);}

[numthreads(128,1,1)]
void Deposit(uint i:SV_DispatchThreadID)
{
    float4 s=X[i];
    if(s.w<=0)return;
    float3 q=(s.xyz-Corner)*.2-.5;
    float3 v=U[i].xyz;
    [unroll]for(int j=0;j<8;j++)
    {
        int3 c=int3(floor(q))+bits(j);
        if(!inside(c))continue;
        int k=int(round(weight(q,c)*256.));
        uint a=addr(c); int3 m=int3(round(v*k));
        InterlockedAdd(Acc[a].x,asuint(m.x)); InterlockedAdd(Acc[a].y,asuint(m.y));
        InterlockedAdd(Acc[a].z,asuint(m.z)); InterlockedAdd(Acc[a].w,uint(k));
    }
}
[numthreads(128,1,1)]
void AverageCS(uint i:SV_DispatchThreadID)
{
    uint4 m=Total[i];
    Field[i]=float4(float3(asint(m.xyz))/max(1.,float(m.w)),m.w/256.);
}
float3 face(int3 c,float3 center)
{
    if(!inside(c))return center;
    float4 f=G[addr(c)];
    return f.w>.58?f.xyz:center;
}
[numthreads(128,1,1)]
void DivCS(uint i:SV_DispatchThreadID)
{
    float4 f=G[i]; int3 c=xyz(i);
    if(f.w<.58){Divergence[i]=0;return;}
    float div=0;
    [unroll]for(int a=0;a<3;a++)
        div+=.5*(face(c+Axis[a],f.xyz)[a]-face(c-Axis[a],f.xyz)[a]);
    Divergence[i]=float2(min(14.,max(0.,f.w-5.)*2.)-div,1.);
}
float pressure(int3 c){return inside(c)?Last[addr(clamp(c,0,Size-1))]:0.;}
[numthreads(128,1,1)]
void PressureCS(uint i:SV_DispatchThreadID)
{
    float2 a=D[i];
    if(a.y==0){Next[i]=0;return;}
    int3 c=xyz(i);
    float s=a.x;
    [unroll]for(int j=0;j<3;j++)s+=pressure(c-Axis[j])+pressure(c+Axis[j]);
    Next[i]=clamp(s/6.,-6.,100.);
}
[numthreads(128,1,1)]
void GradientCS(uint i:SV_DispatchThreadID)
{
    if(G[i].w<.58){DeltaV[i]=0;return;}
    int3 c=xyz(i);float3 dv=0;
    [unroll]for(int j=0;j<3;j++)dv[j]=.5*(pressure(c-Axis[j])-pressure(c+Axis[j]));
    DeltaV[i]=float4(dv,1);
}
[numthreads(128,1,1)]
void Update(uint i:SV_DispatchThreadID)
{
    float4 a=Pos[i],b=Vel[i],ctl=Emit[0];
    float dt=ctl.y;
    float3 p=a.xyz,v=b.xyz;
    float age=a.w-dt,r=b.w;
    if(age>0)
    {
        float3 q=(p-Corner)*.2-.5;
        float3 pic=0,dv=0;
        float sum=0;
        [unroll]for(int j=0;j<8;j++)
        {
            int3 c=int3(floor(q))+bits(j);
            if(!inside(c))continue;
            uint slot=addr(c);
            float w=weight(q,c)*Change[slot].w;
            sum+=w;
            pic+=w*G[slot].xyz;
            dv+=w*Change[slot].xyz;
        }
        if(sum>.15)v=lerp(v,pic/sum,.13)+dv/sum;
        v*=exp(-dt*.73);
        p+=v*dt;
        p.z-=490.5*dt*dt;
        v.z-=981.*dt;
        if(p.z<ctl.w || !inside(int3(floor((p-Corner)*.2))))age=0;
    }
    if(age<=0 && ctl.x>0)
    {
        uint seed=hash32(i+8192u*uint(ctl.z));
        uint slot=1+2*(seed%uint(ctl.x));
        float4 site=Emit[slot],impulse=Emit[slot+1];
        float power=saturate(site.w/60.)*saturate(impulse.z/400.);
        if(unit(seed+1)<(.006+.057*power))
        {
            float theta=unit(seed+2)*6.283185;
            float2 axis=float2(cos(theta),sin(theta));
            p=site.xyz+float3(axis*(1.+unit(seed+3)*4.),1.);
            float jet=unit(seed+4);
            v=float3(axis*(28.+unit(seed+5)*74.)+impulse.xy*.095,
                     (64.+jet*jet*211.)*(.58+.42*sqrt(power)));
            age=.12+unit(seed+6)*.43;
            r=.22+unit(seed+7)*.69;
        }
    }
    age=max(0.,age);
    Pos[i]=float4(p,age);
    Vel[i]=float4(v,r);
    OutImage[uint2(i%128,i/128)]=age>0?float4(p,r*saturate(age*18.)):0;
}
