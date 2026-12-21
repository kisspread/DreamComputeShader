// Premultiplied reflection, shallow tint and white water. The transparent
// fraction lets the actual tray, floor markings and submerged props show through.
struct FCisternFilmNoise
{
    float hash(float2 p)
    {
        float3 q=frac(p.xyx*float3(.1031,.1030,.0973));
        q+=dot(q,q.yzx+33.33);
        return frac((q.x+q.y)*q.z);
    }
    float noise(float2 p)
    {
        float2 i=floor(p), u=frac(p);
        u=u*u*(3-2*u);
        return lerp(lerp(hash(i),hash(i+float2(1,0)),u.x),
                    lerp(hash(i+float2(0,1)),hash(i+1),u.x),u.y);
    }
};
FCisternFilmNoise water;
float4 sheet=Texture2DSampleLevel(HeightMap,HeightMapSampler,UV,0);
if (sheet.a<.001 || (sheet.r<.004 && sheet.g<.002)) return float4(0,0,0,0);
float4 shape=Texture2DSampleLevel(NormalMap,NormalMapSampler,UV,0);
float2 p=Pos.xy;
float t=Clock;
float depth=max(0,sheet.r);
float wet=smoothstep(.014,.18,depth);
float strength=saturate(shape.b);
float2 turbulence=float2(.19*t,-.47*t)+1.8*shape.xy+.4*shape.a;
float swirl=water.noise(p*.068+turbulence);
float bubbles=water.noise(p*.39+swirl*2.1-turbulence);
float2 fine=float2(sin(dot(p,float2(.44,.62))+t*3.9+swirl*3.5),
                   sin(dot(p,float2(.93,-.27))+t*4.2+bubbles*1.35));
float2 tangent=shape.xy+fine*(.009+.042*strength);
float3 n=normalize(float3(tangent,sqrt(saturate(1-dot(shape.xy,shape.xy)))));
float3 v=normalize(Eye);
float3 reflected=reflect(-v,n);
float facing=saturate(dot(v,n));
float fresnel=.022+.978*pow(1-facing,5.0);
// Broken reflections from two long skylights and a hard directional source.
float2 roof=reflected.xy/(.31+abs(reflected.z));
float pane=abs(frac(.93*roof.x+.32*roof.y+.16)-.5);
float strips=(1-smoothstep(.055,.14,pane))*smoothstep(.04,.28,reflected.z);
float shaft=pow(saturate(dot(reflected,normalize(float3(-.39,-.81,.43)))),95);
float sun=pow(saturate(dot(reflected,normalize(float3(-.39,-.81,.43)))),820);
float3 sky=lerp(float3(.065,.17,.20),float3(.52,.75,.91),saturate(.18+reflected.z));
sky+=strips*float3(.50,.62,.69)+shaft*float3(.72,.76,.74)+sun*float3(3.0,2.8,2.5);
float path=depth/max(.32,facing);
float absorb=1-exp(-.082*path);
float3 body=lerp(float3(.008,.26,.345),float3(.005,.10,.178),absorb);
float streak=1-smoothstep(.03,.25,abs(swirl+bubbles*.26-.69));
body+=float3(.043,.075,.071)*streak*(1-absorb);
float shore=(1-smoothstep(.08,.53,depth))*smoothstep(.01,.18,depth);
float edgeFoam=shore*strength*.58;
float air=saturate(sheet.b*.81+edgeFoam*.35);
float foam=smoothstep(.41,1.12,air*(.28+.74*swirl+.91*bubbles));
float3 white=float3(.94,1.26,1.36)*(.66+.55*bubbles);
float spec=saturate(.125+fresnel*.84+.075*strength);
float opacity=saturate(.24+.44*absorb+.36*fresnel);
float3 col=body*opacity+sky*spec*.48;
col+=float3(.22,.34,.35)*shore*(.28+.45*swirl);
float4 pool=lerp(float4(col,opacity),float4(white,.96),foam);
// A drying film primarily attenuates the underlying concrete.
float stain=sheet.g*saturate(.41+.22*(swirl-.5));
float4 damp=float4(float3(.008,.026,.029)*stain,stain);
return lerp(damp,pool,wet)*saturate(sheet.a);
