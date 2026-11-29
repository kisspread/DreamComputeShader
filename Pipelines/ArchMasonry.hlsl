// Build contiguous wall sections. The two ends, top, plinth, jambs and segmented
// barrel close the solid. Edges meeting at the arch shoulders use identical points.
StructuredBuffer<uint4> Plan;
RWStructuredBuffer<float4> RestOut;
RWStructuredBuffer<uint> IndicesOut;
cbuffer DreamGlobals { float Aperture : packoffset(c2); float Midpoint : packoffset(c3); };

static const float HalfWidth=560, HalfDepth=57.5, Height=465, Spring=155;

void Quad(uint q,float3 a,float3 b,float3 c,float3 d,float3 outward)
{
    uint i=4*q, t=6*q;
    // UV.x is in arch radii around the movable crown, so the voussoir pattern follows the cut.
    float radius=clamp(Aperture,70.,190.);
    float center=clamp(Midpoint,-HalfWidth+radius+60,HalfWidth-radius-60);
    RestOut[i]=float4(a,(a.x-center)/radius); RestOut[i+1]=float4(b,(b.x-center)/radius);
    RestOut[i+2]=float4(c,(c.x-center)/radius); RestOut[i+3]=float4(d,(d.x-center)/radius);
    bool flip=dot(cross(b-a,c-a),outward)>0;
    IndicesOut[t]=i;
    IndicesOut[t+1]=i+(flip?2u:1u); IndicesOut[t+2]=i+(flip?1u:2u);
    IndicesOut[t+3]=i;
    IndicesOut[t+4]=i+(flip?3u:2u); IndicesOut[t+5]=i+(flip?2u:3u);
}
void Panel(uint q,float y,float2 lo,float2 hi,float2 topHi,float2 topLo)
{
    Quad(q,float3(lo.x,y,lo.y),float3(hi.x,y,hi.y),float3(topHi.x,y,topHi.y),float3(topLo.x,y,topLo.y),float3(0,sign(y),0));
}
void Across(uint q,float2 a,float2 b,float2 outward)
{
    Quad(q,float3(a.x,-HalfDepth,a.y),float3(b.x,-HalfDepth,b.y),
           float3(b.x,HalfDepth,b.y),float3(a.x,HalfDepth,a.y),float3(outward.x,0,outward.y));
}
float2 ArchPoint(uint k,uint n,float center,float r)
{
    if(k==0) return float2(center-r,Spring);
    if(k==n) return float2(center+r,Spring);
    float s,c; sincos(3.14159265359*k/n,s,c);
    return float2(center-r*c,Spring+r*s);
}

[numthreads(32,1,1)]
void CarveWall(uint3 id:SV_DispatchThreadID)
{
    uint q=id.x;
    uint4 layout=Plan[0];
    if(q*6>=layout.y) return;
    float l=-HalfWidth, r=HalfWidth;
    if(layout.w==0) {
        if(q<2) Panel(q,q==0?-HalfDepth:HalfDepth,float2(l,0),float2(r,0),float2(r,Height),float2(l,Height));
        else if(q==2) Across(q,float2(l,Height),float2(r,Height),float2(0,1));
        else if(q==3) Across(q,float2(l,0),float2(r,0),float2(0,-1));
        else {
            float x=q==4?l:r;
            Across(q,float2(x,0),float2(x,Height),float2(sign(x),0));
        }
        return;
    }
    float radius=clamp(Aperture,70.,190.);
    float center=clamp(Midpoint,l+radius+60,r-radius-60);
    float left=center-radius, right=center+radius;
    uint n=layout.z, faceCount=n+4;
    if(q<2*faceCount) {
        uint j=q%faceCount; float y=q<faceCount?-HalfDepth:HalfDepth;
        if(j<n) {
            float2 a=ArchPoint(j,n,center,radius), b=ArchPoint(j+1,n,center,radius);
            Panel(q,y,a,b,float2(b.x,Height),float2(a.x,Height));
        } else {
            uint wing=j-n;
            float x0=wing<2?l:right, x1=wing<2?left:r;
            float z0=(wing%2)==0?0:Spring, z1=(wing%2)==0?Spring:Height;
            Panel(q,y,float2(x0,z0),float2(x1,z0),float2(x1,z1),float2(x0,z1));
        }
        return;
    }
    uint j=q-2*faceCount;
    if(j<n+2) {
        float x0=(j==0)?l:ArchPoint(j-1,n,center,radius).x;
        float x1=(j==n+1)?r:ArchPoint(j,n,center,radius).x;
        Across(q,float2(x0,Height),float2(x1,Height),float2(0,1));
        return;
    }
    j-=n+2;
    if(j<n) {
        float2 a=ArchPoint(j,n,center,radius),b=ArchPoint(j+1,n,center,radius);
        Across(q,a,b,float2(b.y-a.y,a.x-b.x));
        return;
    }
    j-=n;
    if(j<2) {
        float x=j==0?left:right;
        Across(q,float2(x,0),float2(x,Spring),float2(j==0?1:-1,0));
    } else if(j<6) {
        uint k=j-2; float x=k<2?l:r;
        Across(q,float2(x,k%2==0?0:Spring),float2(x,k%2==0?Spring:Height),float2(sign(x),0));
    } else {
        Across(q,float2(j==6?l:right,0),float2(j==6?left:r,0),float2(0,-1));
    }
}

StructuredBuffer<float4> Surface;
StructuredBuffer<uint> Faces;
StructuredBuffer<uint> Used;
RWStructuredBuffer<float4> Summary;
RWStructuredBuffer<uint> Reports;
groupshared float2 Partial[64];

[numthreads(64,1,1)]
void MeasureWall(uint lane:SV_GroupIndex)
{
    uint capacity, stride;
    Faces.GetDimensions(capacity,stride);
    uint triangles=min(Used[0],capacity)/3;
    float2 tally=0;
    for (uint f=lane; f<triangles; f+=64) {
        // Metres here, so the reductions directly yield square and cubic metres.
        float3 a=.01*Surface[Faces[3*f]].xyz;
        float3 b=.01*Surface[Faces[3*f+1]].xyz;
        float3 c=.01*Surface[Faces[3*f+2]].xyz;
        float3 doubledNormal=cross(c-a,b-a);
        tally+=float2(.5*length(doubledNormal),dot(a,doubledNormal)/6.);
    }
    Partial[lane]=tally;
    GroupMemoryBarrierWithGroupSync();
    for (uint offset=32; offset>0; offset>>=1) {
        if (lane<offset) Partial[lane]+=Partial[lane+offset];
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane==0) {Summary[0]=float4(Partial[0].x,abs(Partial[0].y),triangles,0); Reports[0]=1;}
}
