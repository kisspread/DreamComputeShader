// Brushed concrete and a dark non-slip maintenance apron. All lengths in cm.
struct FIndustrialGrain {
    float hash(float2 p) {
        float3 q=frac(p.xyx*float3(.1031,.1030,.0973));
        q+=dot(q,q.yzx+33.33);
        return frac((q.x+q.y)*q.z);
    }
    float noise(float2 p) {
        float2 i=floor(p),u=frac(p);u=u*u*(3-2*u);
        return lerp(lerp(hash(i),hash(i+float2(1,0)),u.x),
                    lerp(hash(i+float2(0,1)),hash(i+1),u.x),u.y);
    }
};
FIndustrialGrain g;
float2 p=Pos.xy;
float2 a=abs(p);
float grain=g.noise(p*1.5);
float fine=g.noise(p*.57+.2*grain);
float base=g.noise(p*.039+fine*.05);
float cloud=g.noise(p*.009+.6*base);
float wear=saturate(.44*cloud+.26*base+.10*fine+.2*grain);
float2 dims=float2(80,80);
float2 q=(p+float2(0,40))/dims;
float2 edge=abs(frac(q+.5)-.5)*dims;
float grout=1-smoothstep(.20,.87,min(edge.x,edge.y)+.26*grain);
float shade=.69+.58*wear+.12*g.hash(floor(q));
float3 col=float3(.26,.29,.295)*shade*(1-.43*grout);
float2 inset=float2(320,200)-a;
float nearest=min(inset.x,inset.y);
float mark=smoothstep(16,17,nearest)*(1-smoothstep(18.5,19.5,nearest));
float scale=step(.5,frac((p.x+4.)/20))*step(183,a.y)*step(a.y,188);
float hazard=saturate(mark+scale)*saturate(1.6*wear+.1);
col=lerp(col,float3(.93,.60,.095),hazard);
col*=.63+.37*smoothstep(0,22,nearest);
float2 outside=abs(frac(p/180+.5)-.5)*180;
float3 surround=float3(.065,.086,.101)*shade*(.67+.33*smoothstep(.5,1.6,min(outside.x,outside.y)));
surround*=.4+.6*smoothstep(5,90,-nearest);
return lerp(surround,col,smoothstep(-3,1,nearest));
