// SPDX-License-Identifier: MIT
// XYZ is terrain-local in cm. The XY components of UV0 are measured in
// metres and travel in Positions.w and Normals.w in the DCS mesh format.
struct RoadPiece {
    float4 A, B, C, D;  // .w = kind, signed kerb width, kerb rise, unused
    float4 UV01, UV23;
};
struct RoadCut {
    uint4 Work;           // piece, arc interval, interval count, cross-section face
    float4 Grid;          // cell lower corner, +step lower half / -step upper half / 0 flat span
    float4 Plane;         // bed height at cell corner, x and y derivatives
};
struct Vtx {
    float3 Pos;
    float2 UV;
};

StructuredBuffer<RoadPiece> Parts;
StructuredBuffer<RoadCut> Jobs;
StructuredBuffer<uint> Used;
RWStructuredBuffer<float4> P, N;
RWStructuredBuffer<uint2> Rolls;
RWStructuredBuffer<uint> Bins;

Vtx Vertex(float3 p, float2 uv)
{
    Vtx v;
    v.Pos=p;
    v.UV=uv;
    return v;
}
Vtx Between(Vtx a, Vtx b, float t)
{
    return Vertex(lerp(a.Pos,b.Pos,t),lerp(a.UV,b.UV,t));
}
Vtx Raised(Vtx v, float dz)
{
    v.Pos.z+=dz;
    return v;
}

Vtx Arc(Vtx a, Vtx control, Vtx b, uint j, uint steps)
{
    // Reversing the curve for a neighbouring strip must sample the same
    // locations, including the first and last vertices of the fan.
    if (j==0u) return a;
    if (j>=steps) return b;
    float u=float(steps-j)/steps,t=float(j)/steps;
    float aa=u*u,ab=2.*u*t,bb=t*t;
    return Vertex((aa*a.Pos+bb*b.Pos)+ab*control.Pos,(aa*a.UV+bb*b.UV)+ab*control.UV);
}

Vtx Rim(Vtx v,float2 start,float2 end,uint j,uint steps,float width)
{
    float2 tangent=start*(float(steps-j)/steps)+end*(float(j)/steps);
    float len=length(tangent);
    if (len<.0001) { tangent=start+end; len=length(tangent); }
    float turn=start.x*end.y-start.y*end.x;
    if (turn*width>0.) {
        // For a quadratic the two normals from mirrored points meet on
        // its symmetry axis. The distance along either normal is
        // 2 |start x end| |tangent| / |end - start|^2. Stop short of that
        // axis: a local radius alone misses overlap between opposite arms.
        float2 delta=end-start;
        float limit=1.72*abs(turn)*len/max(1.e-12,dot(delta,delta));
        width=sign(width)*min(abs(width),limit);
    }
    v.Pos.xy+=float2(-tangent.y,tangent.x)*(width/max(.0001,len));
    v.UV.y+=abs(width)*.01;
    return v;
}

// Build a section between the two submitted edges. Faces 1+2 chamfer the
// sides and 3+4 sink into the ground. The ends are intentionally left open
// so a straight and an arc share an unobstructed end section.
void CrossSection(Vtx a,Vtx b,float rise,uint face,out Vtx l,out Vtx r)
{
    if (face==5u) {
        l=Raised(a,-5.);
        r=a;
        l.UV.y-=.05;
        return;
    }
    float width=length(b.Pos.xy-a.Pos.xy);
    float trim=min(min(2.5,rise*.38),width*.19);
    float f=trim/max(width,.0001);
    Vtx left=Raised(Between(a,b,f),rise);
    Vtx right=Raised(Between(b,a,f),rise);
    Vtx al=Raised(a,rise-trim),br=Raised(b,rise-trim);
    if (face==1u) { l=al; r=left; }
    else if (face==2u) { l=right; r=br; }
    else if (face==3u) { l=Raised(a,-5.); r=al; l.UV.y-=(5.+rise-trim)*.01; }
    else if (face==4u) { l=br; r=Raised(b,-5.); r.UV.y+=(5.+rise-trim)*.01; }
    else { l=left; r=right; }
}

uint Footprint(RoadPiece p,uint4 job,out Vtx poly[8],out float3 desired)
{
    [unroll] for (uint i=0;i<8u;i++) poly[i]=(Vtx)0;
    uint kind=uint(p.A.w),j=job.y,n=job.z,face=job.w;
    Vtx a=Vertex(p.A.xyz,p.UV01.xy),b=Vertex(p.B.xyz,p.UV01.zw);
    Vtx c=Vertex(p.C.xyz,p.UV23.xy),d=Vertex(p.D.xyz,p.UV23.zw);
    desired=float3(0,0,1);
    if (kind==3u) {
        poly[0]=a;
        poly[1]=Arc(b,c,d,j,n);
        poly[2]=Arc(b,c,d,j+1u,n);
        return 3u;
    }
    if (kind==4u) {
        float2 from=b.Pos.xy-a.Pos.xy,to=c.Pos.xy-b.Pos.xy;
        Vtx l=Arc(a,b,c,j,n);
        Vtx r=Arc(a,b,c,j+1u,n);
        a=l; b=Rim(l,from,to,j,n,p.B.w);
        d=r; c=Rim(r,from,to,j+1u,n,p.B.w);
    }
    if (kind==2u || kind==4u || face==5u) {
        CrossSection(a,b,p.C.w,face,poly[0],poly[1]);
        CrossSection(d,c,p.C.w,face,poly[3],poly[2]);
        if (face>=3u) {
            float2 across=(b.Pos.xy-a.Pos.xy)+(c.Pos.xy-d.Pos.xy);
            desired=float3(face==4u?across:-across,0);
        }
    } else {
        poly[0]=a; poly[1]=b; poly[2]=c; poly[3]=d;
    }
    return kind==0u?3u:4u;
}

// All intersections are evaluated in XY before the slope is applied.
// Sutherland-Hodgman adds at most one corner per plane of the cell triangle.
void Slice(in Vtx src[8],uint size,out Vtx dst[8],out uint count,float2 origin,float3 edge)
{
    [unroll] for (uint k=0;k<8u;k++) dst[k]=(Vtx)0;
    count=0u;
    if (size<3u) return;
    Vtx a=src[size-1u];
    float da=dot(a.Pos.xy-origin,edge.xy)+edge.z;
    [loop] for (uint i=0;i<size;i++) {
        Vtx b=src[i];
        float db=dot(b.Pos.xy-origin,edge.xy)+edge.z;
        if ((da<0. && db>0.) || (da>0. && db<0.)) {
            if (count<8u) dst[count++]=Between(a,b,saturate(da/(da-db)));
        }
        if (db>=0. && count<8u) dst[count++]=b;
        a=b; da=db;
    }
}

uint EmitCut(uint id)
{
    if (id>=Used[0]) return 0u;
    RoadCut cut=Jobs[id];
    Vtx a[8],b[8];
    float3 desired;
    uint size=Footprint(Parts[cut.Work.x],cut.Work,a,desired);
    float stepCM=abs(cut.Grid.z);
    bool flipped=cut.Grid.z<0.;
    if (stepCM>0.) {
        float s=flipped?-1.:1.,w=flipped?stepCM:0.;
        uint count;
        Slice(a,size,b,count,cut.Grid.xy,float3(s,0,w));
        Slice(b,count,a,size,cut.Grid.xy,float3(0,s,w));
        Slice(a,size,b,count,cut.Grid.xy,float3(-s,-s,s*stepCM));
        size=count;
        [unroll] for (uint j=0;j<7u;j++) a[j]=b[j];
    }
    if (size<3u || size>7u) return 0u;
    // Give adjacent charts the same terrain height, even where one edge is
    // much longer than the next. The dry bed owns collision and navigation.
    [loop] for(uint j=0;j<size;j++)
        a[j].Pos.z+=cut.Plane.x+dot(a[j].Pos.xy-cut.Grid.xy,cut.Plane.yz)+1.5;
    float3 area=0.;
    [loop] for(uint j=2u;j<size;j++)
        area+=cross(a[j-1u].Pos-a[0].Pos,a[j].Pos-a[0].Pos);
    float direction=dot(area,desired);
    if(abs(direction)<.00005 || dot(area,area)<1.e-9) return 0u;
    float3 normal=normalize(area)*(direction>0.?1.:-1.);
    [loop] for(uint j=0;j<size;j++) {
        P[7u*id+j]=float4(a[j].Pos,a[j].UV.x);
        N[7u*id+j]=float4(normal,a[j].UV.y);
    }
    // The high bit marks a counter-clockwise footprint. UE's draw uses
    // clockwise winding, so the index stage swaps its two trailing indices.
    return ((size-2u)*3u) | (direction>0.?0x80000000u:0u);
}

groupshared uint Scan[64];

[numthreads(64,1,1)]
void LayRoad(uint tid:SV_DispatchThreadID,uint lane:SV_GroupIndex,uint3 gid:SV_GroupID)
{
    uint info=EmitCut(tid);
    uint count=info&0x7fffffffu;
    Scan[lane]=count;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint s=1u;s<64u;s<<=1u) {
        uint carry=lane>=s?Scan[lane-s]:0u;
        GroupMemoryBarrierWithGroupSync();
        Scan[lane]+=carry;
        GroupMemoryBarrierWithGroupSync();
    }
    Rolls[tid]=uint2(Scan[lane]-count,info);
    if(lane==63u)Bins[gid.x]=Scan[lane];
}

StructuredBuffer<uint> Partial;
RWStructuredBuffer<uint> Roots;
RWStructuredBuffer<uint> Count;

[numthreads(32,1,1)]
void SumRows(uint lane:SV_GroupIndex)
{
    uint n=Partial[lane];
    Scan[lane]=n;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint s=1u;s<32u;s<<=1u) {
        uint carry=lane>=s?Scan[lane-s]:0u;
        GroupMemoryBarrierWithGroupSync();
        Scan[lane]+=carry;
        GroupMemoryBarrierWithGroupSync();
    }
    Roots[lane]=Scan[lane]-n;
    if(lane==31u) Count[0]=Scan[lane];
}

StructuredBuffer<uint2> Spans;
StructuredBuffer<uint> Bases;
RWStructuredBuffer<uint> Faces;

[numthreads(64,1,1)]
void ConnectRoad(uint tid:SV_DispatchThreadID,uint3 gid:SV_GroupID)
{
    uint2 info=Spans[tid];
    uint start=Bases[gid.x]+info.x;
    bool swap=(info.y&0x80000000u)!=0u;
    uint count=info.y&0x7fffffffu;
    uint first=7u*tid;
    [loop] for(uint i=0;i<count;i+=3u) {
        uint v=first+1u+i/3u;
        Faces[start+i]=first;
        Faces[start+i+1u]=swap?v+1u:v;
        Faces[start+i+2u]=swap?v:v+1u;
    }
}
