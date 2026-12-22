// Hybrid FLIP / PIC with free-surface pressure projection.
// State in grid units. xyz are position and velocity, w is aeration or age.
StructuredBuffer<float4> InputData, X, U, CellsIn, A, Force, BoatPose;
StructuredBuffer<uint4> Mass;
StructuredBuffer<float> Pressure;
RWStructuredBuffer<float4> P, V, GridOut, Eq, Change, Helm;
RWStructuredBuffer<float> NewPressure;
RWStructuredBuffer<uint4> Acc;
RWStructuredBuffer<float4> Q,W;
RWStructuredBuffer<uint> Totals,Cursor,Jobs;
RWStructuredBuffer<float> Initial;
StructuredBuffer<uint> Tiles,SprayField;
static const int3 Size=int3(80,40,40);
static const int3 Axis[3]={int3(1,0,0),int3(0,1,0),int3(0,0,1)};
uint idx(int3 c){return c.x+80*(c.y+40*c.z);}
int3 coord(uint i){return int3(i%80,(i/80)%40,i/3200);}
uint rnd(uint h){h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; return h^(h>>16);}
float unit(uint h){return (rnd(h)>>8)/16777216.;}
bool post(int3 c)
{
    return c.z<34 && c.y>=18 && c.y<22 && ((c.x>=30 && c.x<34)||(c.x>=48 && c.x<52));
}
[numthreads(128,1,1)]
void Start(uint i:SV_DispatchThreadID)
{
    int mode=int(InputData[0].x);
    int w=mode==1?40:mode==3?20:160;
    uint j=i%(w*80*(mode==3?64:256));
    float3 p=(float3(j%w,(j/w)%80,j/(80*w))+.5)*.5;
    if(mode==3 && i>=102400) p.x+=70;
    p+=(float3(unit(i),unit(i+3967),unit(i+1001))-.5)*.11;
    if(mode==2 && post(int3(p))) p.y+=p.y<20?-4:4;
    P[i]=float4(p,0);
    V[i]=0;
    if(i<128000) NewPressure[i]=0;
    if(i<32768){Q[i]=0; W[i]=0;}
    if(i<5) Totals[i]=0;
    if(i==0){Helm[0]=float4(23,14,8.5,.25); Helm[1]=0;}
}
[numthreads(128,1,1)]
void P2G(uint i:SV_DispatchThreadID)
{
    float3 p=X[i].xyz-.5,v=U[i].xyz;
    int3 base=int3(floor(p));
    [unroll] for(int j=0;j<8;j++)
    {
        int3 c=base+int3(j&1,(j>>1)&1,j>>2);
        if(all(c>=0)&&all(c<Size))
        {
            float3 f=1-abs(p-c);
            uint addr=idx(c);
            int k=int(round(f.x*f.y*f.z*4096));
            int3 momentum=int3(round(v*k));
            InterlockedAdd(Acc[addr].x,asuint(momentum.x));
            InterlockedAdd(Acc[addr].y,asuint(momentum.y));
            InterlockedAdd(Acc[addr].z,asuint(momentum.z));
            InterlockedAdd(Acc[addr].w,uint(k));
        }
    }
}
[numthreads(128,1,1)]
void GridCS(uint i:SV_DispatchThreadID)
{
    uint4 m=Mass[i];
    GridOut[i]=float4(float3(asint(m.xyz))/max(1.,float(m.w)),(InputData[0].x!=4 && post(coord(i)))?-1.:m.w/32768.);
}
float3 bodyForce(float3 p)
{
    float4 k=InputData[0];
    float2 d=p.xy-InputData[1].xy;
    float r=dot(d,d)/19.;
    return k.w*78.*float3(-sin(k.y),0,-cos(k.y))+float3(d*3.6,33.-r*17.)*exp(-r);
}
float4 cell(int3 c)
{
    if(any(c<0)||any(c>=Size))return float4(0,0,0,-1);
    return CellsIn[idx(c)];
}
float face(float3 u,float4 neighbor,int n)
{
    return neighbor.w<0?0:neighbor.w<.26?u[n]:.5*(neighbor[n]+u[n]);
}
// One 64-lane workgroup per 8 x 4 x 2 brick. Store a dense offset so
// neighbour fetches across brick boundaries remain a single integer add.
uint offsetFor(uint lane)
{
    return (lane&7u)+80u*((lane>>3u)&3u)+3200u*(lane>>5u);
}
groupshared uint Live;
[numthreads(64,1,1)]
void Divergence(uint block:SV_GroupID,uint lane:SV_GroupIndex)
{
    uint start=8u*(block%10u)+320u*((block/10u)%10u)+6400u*(block/100u);
    uint i=start+offsetFor(lane);
    float4 g=CellsIn[i];
    if(lane==0) Live=0;
    GroupMemoryBarrierWithGroupSync();
    if(g.w>=.26) InterlockedOr(Live,1);
    GroupMemoryBarrierWithGroupSync();
    if(lane==0 && (Live!=0 || InputData[2].x!=0))
    {
        uint slot;
        InterlockedAdd(Cursor[0],1,slot);
        Jobs[slot]=start;
    }
    // Clear last frame's stale velocity corrections and warm-start values
    // when a brick dries out. No subsequent indirect pass will visit it.
    Change[i]=0;
    if(g.w<.26){Eq[i]=0; Initial[i]=0; return;}
    int3 c=coord(i);
    float3 ext=bodyForce(c+.5);
    float d=0,count=0;
    uint mask=0;
    [unroll]for(int n=0;n<3;n++)
    {
        float4 a=cell(c-Axis[n]),b=cell(c+Axis[n]);
        a.xyz+=ext;b.xyz+=ext;
        d+=face(g.xyz+ext,b,n)-face(g.xyz+ext,a,n);
        count+=float(a.w>=0)+float(b.w>=0);
        mask|=(uint(a.w>=.26)+2u*uint(b.w>=.26))<<(2*n);
    }
    float excess=max(0,g.w-1.04);
    Eq[i]=float4(-d+min(8.,excess*7),rcp(max(1.,count)),float(mask),1);
}
[numthreads(64,1,1)]
void RelaxCS(uint group:SV_GroupID,uint lane:SV_GroupIndex)
{
    uint i=Tiles[group]+offsetFor(lane);
    float4 a=A[i];
    if(!a.w){NewPressure[i]=0;return;}
    // A dry neighbour has zero pressure. A solid neighbour was excluded
    // from the diagonal. Do not read uninitialised Jacobi storage in air.
    uint mask=uint(a.z);
    float s=a.x;
    if(mask&1u) s+=Pressure[i-1];
    if(mask&2u) s+=Pressure[i+1];
    if(mask&4u) s+=Pressure[i-80];
    if(mask&8u) s+=Pressure[i+80];
    if(mask&16u)s+=Pressure[i-3200];
    if(mask&32u)s+=Pressure[i+3200];
    NewPressure[i]=clamp(lerp(Pressure[i],s*a.y,.89),-1.,180.);
}
[numthreads(64,1,1)]
void Project(uint group:SV_GroupID,uint lane:SV_GroupIndex)
{
    uint i=Tiles[group]+offsetFor(lane);
    int3 c=coord(i);
    float4 g=CellsIn[i];
    if(g.w<.26){Change[i]=0;return;}
    float center=Pressure[i];
    float3 u=g.xyz+bodyForce(c+.5);
    float3 projected=0;
    [unroll]for(int n=0;n<3;n++)
    {
        int3 a=c-Axis[n],b=c+Axis[n];
        float4 lo=cell(a),hi=cell(b);
        float pl=lo.w<0?center:Pressure[idx(clamp(a,0,Size-1))];
        float ph=hi.w<0?center:Pressure[idx(clamp(b,0,Size-1))];
        float l=lo.w<0?0:u[n]+pl-center;
        float h=hi.w<0?0:u[n]+center-ph;
        projected[n]=(l+h)*.5;
    }
    Change[i]=float4(projected-g.xyz,1);
}
// A light powered hull samples the weight and horizontal momentum of displaced water.
// Four probes keep their own waterline estimate as the craft crosses the wake.
[numthreads(1,1,1)]
void Drive(uint i:SV_DispatchThreadID)
{
    if(InputData[0].x!=4) return;
    float4 p=Helm[0],v=Helm[1],k=InputData[1];
    float t=InputData[0].z,dt=InputData[0].w;
    float2 axis=float2(cos(p.w),sin(p.w)),side=float2(-axis.y,axis.x);
    float depth=0;float2 flow=0;
    for(int m=0;m<4;m++)
    {
        int2 q=clamp(int2(p.xy+axis*((m&1)?3:-3)+side*((m&2)?2:-2)),0,int2(79,39));
        for(int h=0;h<17;h++)
        {
            float4 f=CellsIn[idx(int3(q,h))];
            depth+=saturate(f.w*1.3)*.25;
            flow+=f.xy*saturate(f.w)*.03125;
        }
    }
    float2 aim=float2(40+25*sin(t*1.1),20+10*sin(t*2.2)) - p.xy;
    float yaw=atan2(dot(aim,side),dot(aim,axis));
    bool manual=abs(k.z)+abs(k.w)>.01;
    v.w=lerp(v.w,manual?k.z*2.6:clamp(yaw*3,-3.2,3.2),dt*8);
    p.w+=v.w*dt;
    v.xy+=dt*((flow-v.xy)*1.8+axis*(manual?k.w*49.:min(46.,length(aim)*3.2)));
    v.z+=dt*clamp((depth+.55-p.z)*32-v.z*7,-70.,70.);
    p.xyz+=v.xyz*dt;
    p.xyz=clamp(p.xyz,float3(6,6,2),float3(74,34,30));
    Helm[0]=p; Helm[1]=v;
}
[numthreads(128,1,1)]
void G2P(uint i:SV_DispatchThreadID)
{
    float4 part=P[i],vel=V[i],k=InputData[0];
    float3 p=part.xyz,v=vel.xyz,prev=p;
    float3 q=p-.5;
    int3 base=int3(floor(q));
    float3 pic=0,dv=0;
    float sum=0,rho=0;
    [unroll]for(int j=0;j<8;j++)
    {
        int3 c=base+int3(j&1,(j>>1)&1,j>>2);
        if(all(c>=0)&&all(c<Size))
        {
            float3 f=1-abs(q-c);
            float w=f.x*f.y*f.z;
            uint a=idx(c);
            float4 d=Force[a],g=CellsIn[a];
            pic+=g.xyz*(w*d.w);
            dv+=d.xyz*w;
            sum+=w*d.w; rho+=max(0,g.w)*w;
        }
    }
    float3 old=v;
    float wake=0;
    if(sum>.12)
    {
        v=lerp(v,pic/sum,.085)+dv/sum;
    }
    else v+=bodyForce(p);
    if(k.x==4)
    {
        float4 b=BoatPose[0],motor=BoatPose[1];
        float2 forward=float2(cos(b.w),sin(b.w)),right=float2(-forward.y,forward.x);
        float3 rel=p-b.xyz;
        float3 local=float3(dot(rel.xy,forward),dot(rel.xy,right),rel.z);
        float3 radii=float3(5.5,2.25,1.67);
        float dist=length(local/radii);
        if(dist<1.1)
        {
            float3 n=local/(radii*radii);
            n=normalize(float3(forward*n.x+right*n.y,n.z)+.00001);
            v+=n*max(0,dot(motor.xyz-v,n)+(1.1-dist)*28.);
            v.z+=max(0,1.-abs(local.z))*3.;
        }
        float prop=exp(-dot(local+float3(5,0,1),local+float3(5,0,1))/4.);
        v.xy-=forward*(length(motor.xy)*.31*prop);
        wake=saturate(length(motor.xy)*.061)*(prop*1.7+saturate(1.6-dist)*.51);
        v.z+=prop*(1.6+unit(i)*2.);
        // Incoming swell along the windward wall.
        float wave=exp(-p.y*.44)*saturate((p.z-3.)/5.);
        float crest=sin(4.6*k.z+p.x*.063+.31*sin(p.x*.59)+.12*sin(p.x*1.4));
        v.y+=wave*max(0.,crest)*2.2;
        v.z+=wave*crest*1.65;
        wake+=.33*wave*max(0.,crest);
    }
    v*=min(.9996,64./max(.01,length(v)));
    p+=v*k.w;
    if(k.x!=4)
    {
        [unroll]for(int m=0;m<2;m++)
        {
            float3 center=float3(m?50:32,20,17),r=float3(2.12,2.12,17.12);
            float3 d=p-center,pen=r-abs(d);
            if(all(pen>0))
            {
                int n=pen.z<min(pen.x,pen.y)?2:pen.x<pen.y?0:1;
                p[n]=center[n]+sign(d[n])*r[n];
                v[n]*=-.2;
            }
        }
    }
    [unroll]for(int a=0;a<3;a++)
    {
        if(p[a]<.13||p[a]>Size[a]-.13) v[a]*=-.14;
        p[a]=clamp(p[a],.13,Size[a]-.13);
    }
    float aeration=saturate((.89-rho)*2.8)*smoothstep(7.,29.,length(v));
    float crash=smoothstep(5.,23.,length(old-v));
    float bubbles=saturate(part.w*exp(-k.w*1.26)+k.w*3.4*aeration+.39*crash+wake*.134);
    P[i]=float4(p,bubbles);
    // Unused velocity lane holds a short peak between acoustic samples.
    // Never feed this value back into mass, momentum or whitewater.
    V[i]=float4(v,max(crash,vel.w*.65));
}
// Filter the 2x density field into an atlas of 80 horizontal slices.
// One atomic accumulates two 16-bit lanes (density, entrained air).
RWStructuredBuffer<uint> Vox, Lens;
StructuredBuffer<uint> Packed, Lights;
// Intermediate blur needs only two channels. Caustics read density alone.
RWStructuredBuffer<float2> TempField;
StructuredBuffer<float2> TempIn;
RWStructuredBuffer<float> FieldOut;
StructuredBuffer<float> FieldIn;
RWTexture2D<float4> Atlas,Projector;
static const int3 Hi=int3(160,80,80);
uint addr3(int3 c){return c.x+160*(c.y+80*c.z);}
int3 fine(uint i){return int3(i%160,(i/160)%80,i/12800);}
[numthreads(128,1,1)]
void Splat(uint i:SV_DispatchThreadID)
{
    float4 pos=X[i];
    float3 p=pos.xyz*2.-.5;
    int3 base=int3(floor(p));
    [unroll]for(int j=0;j<8;j++)
    {
        int3 c=base+int3(j&1,(j>>1)&1,j>>2);
        float3 f=1-abs(p-c);
        uint k=uint(round(f.x*f.y*f.z*512.));
        InterlockedAdd(Vox[addr3(clamp(c,0,Hi-1))],k+(uint(round(k*pos.w))<<16));
    }
}
float2 unpackAt(int3 c)
{
    uint v=Packed[addr3(clamp(c,0,Hi-1))];
    return float2(v&65535,v>>16)/512.;
}
[numthreads(128,1,1)]
void XY(uint i:SV_DispatchThreadID)
{
    int3 c=fine(i);
    float2 f=0;
    [unroll]for(int y=-2;y<=2;y++)
    [unroll]for(int x=-2;x<=2;x++)
    {
        f+=unpackAt(c+int3(x,y,0))*float((3-abs(x))*(3-abs(y)))/81.;
    }
    TempField[i]=f;
}
[numthreads(128,1,1)]
void ZBlur(uint i:SV_DispatchThreadID)
{
    int3 c=fine(i);
    float4 f=float4(TempIn[i],unpackAt(c));
    float2 d=f.xy*3;
    [unroll]for(int a=1;a<=2;a++)
    {
        d+=(3-a)*(TempIn[addr3(clamp(c+int3(0,0,a),0,Hi-1))].xy+TempIn[addr3(clamp(c-int3(0,0,a),0,Hi-1))].xy);
    }
    f.xy=d/9.;
    f.y/=max(.08,f.x);
    // Read the separately transported spray, foam and submerged bubbles.
    uint fog=SprayField[i];
    float3 white=float3(fog&1023u,(fog>>10)&1023u,(fog>>20)&1023u)/64.;
    f.y=saturate(f.y*.64+white.z*1.55);
    f.z=saturate(f.z*.57+white.x*1.7);
    f.w=saturate(f.w*.54+white.y*1.46);
    FieldOut[i]=f.x;
    Atlas[c.xy+int2(c.z%10,c.z/10)*Hi.xy]=f;
}
float massAt(int3 c){return FieldIn[addr3(clamp(c,0,Hi-1))];}
float3 slope(int3 c)
{
    float3 s;
    [unroll]for(int a=0;a<3;a++) s[a]=massAt(c-Axis[a])-massAt(c+Axis[a]);
    return s;
}
[numthreads(8,8,1)]
void PhotonsCS(uint3 id:SV_DispatchThreadID)
{
    float2 xy=(id.xy+.5)/3.-.5;
    int2 q=int2(floor(xy));
    float2 f=frac(xy);
    int z=79;
    [loop]while(z>0 && massAt(int3(q,z))<.45) z--;
    if(z<1)return;
    float3 grad=0;
    [unroll]for(int i=0;i<4;i++)
    {
        int2 off=int2(i&1,i>>1);
        float2 w=1-abs(f-off);
        grad+=w.x*w.y*slope(int3(q+off,z));
    }
    float3 n=normalize(grad+float3(0,0,.25));
    float3 sun=normalize(float3(-.53,-.33,1.));
    float3 dir=refract(-sun,n,.7502);
    float2 hit=id.xy+dir.xy/max(.34,-dir.z)*(z*3.);
    int2 base=int2(floor(hit));
    [unroll]for(int j=0;j<4;j++)
    {
        int2 dest=base+int2(j&1,j>>1);
        float2 w=1-abs(hit-dest);
        if(all(dest>=0)&&all(dest<int2(480,240)))
            InterlockedAdd(Lens[dest.x+480*dest.y],uint(w.x*w.y*2048*saturate(dot(n,sun))));
    }
}
[numthreads(8,8,1)]
void LightCS(uint3 id:SV_DispatchThreadID)
{
    float energy=0;
    [unroll]for(int y=-1;y<=1;y++)
    [unroll]for(int x=-1;x<=1;x++)
    {
        int2 q=clamp(int2(id.xy)+int2(x,y),0,int2(479,239));
        energy+=Lights[q.x+q.y*480]*(2-abs(x))*(2-abs(y))/(2048.*16.);
    }
    Projector[id.xy]=id.y==0 && id.x<2?BoatPose[id.x]:float4(energy,0,0,1);
}
