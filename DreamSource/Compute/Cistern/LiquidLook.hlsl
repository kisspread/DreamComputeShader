// Shape-aware premultiplied water for the tank, catching vessels and moving jet.
// Kind 0 = side, 1 = free surface, 2 = pot, 3 = jet/overflow, 4 = spray.
struct FCisternGlints
{
    float hash(float2 p)
    {
        float3 h=frac(p.xyx*float3(.1031,.1030,.0973));
        h+=dot(h,h.yzx+33.33);
        return frac((h.x+h.y)*h.z);
    }
    float noise(float2 p)
    {
        float2 i=floor(p), u=frac(p);
        u=u*u*(3-2*u);
        return lerp(lerp(hash(i),hash(i+float2(1,0)),u.x),
                    lerp(hash(i+float2(0,1)),hash(i+1),u.x),u.y);
    }
};
FCisternGlints fluid;
float t=Clock;
float3 v=normalize(Eye);
float3 n=Norm*rsqrt(max(dot(Norm,Norm),.00001));
if (dot(v,n)<0) n=-n;
if (Kind>3.5)
{
    // Droplets reflect the brightest patches of sky even away from the main pool.
    float rim=pow(1-saturate(dot(n,v)),2);
    float spot=pow(saturate(dot(reflect(-v,n),normalize(float3(-.32,-.68,.65)))),8);
    return float4(float3(.28,.79,1.04)+float3(1.12,1.23,1.29)*(rim+spot*2),.69+.24*rim);
}
float3 aqua;
float alpha;
float froth=0;
float extra=0;
float3 perturb=0;
if (Kind<.5)
{
    // The meniscus tracks UV.y=1, even as the reservoir drains.
    float h=saturate(UV.y);
    float2 q=float2(dot(Pos.xy,float2(.052,.063)),Pos.z*.042);
    float d=fluid.noise(q+float2(.16*t,-.22*t));
    float fleck=fluid.noise(q*2.4+float2(-.12*t,.31*t)+d);
    float distortion=sin(q.x*2.31+fleck*2.6+t*.83);
    float lip=1-smoothstep(.001,.017,1-h);
    float penumbra=smoothstep(.58,1,h);
    float caustic=1-smoothstep(.01,.13,abs(d+.37*fleck-.58));
    perturb=float3(distortion,.6*sin(q.x*1.73-t),2*fleck-1)*(.024+.052*penumbra);
    aqua=lerp(float3(.005,.098,.169),float3(.025,.473,.555),.09+.89*h);
    aqua+=float3(.033,.107,.101)*(caustic*.57+fleck*.27);
    aqua+=float3(.022,.075,.081)*penumbra*distortion*.35;
    alpha=.56-.17*h;
    extra=lip*(.35+.24*fleck);
}
else if (Kind<2.5)
{
    float2 p=Pos.xy;
    float shape=Kind>1.5 ? 1.0 : 0.0;
    float scale=lerp(.042,.098,shape);
    float d=fluid.noise(p*scale+float2(.33*t,-.17*t));
    float rays=fluid.noise(p*(scale*2.74)+float2(-.27*t,.23*t)+d);
    float2 radial=UV-.5;
    float radius=length(radial);
    float2 rel=UV-Hit.xy;
    float r=length(rel);
    float phase=r*49-12*t+d*2;
    float agitation=shape*Hit.z;
    froth=agitation*smoothstep(.34,.80,d*.63+rays*.57+.49-r*1.8);
    extra=agitation*pow(.5+.5*cos(phase),8)*.29*exp(-r*3.1);
    float2 g=float2(cos(dot(p,float2(.16,.083))+t*2.9+rays*3.2),
                    sin(dot(p,float2(.061,-.21))-t*2.1+d*4.2));
    g+=agitation*rel/max(r,.05)*cos(phase)*1.7;
    perturb=float3(g*lerp(.034,.092,shape),0);
    float edge=shape>0 ? smoothstep(.455,.50,radius) : smoothstep(.45,.50,max(abs(radial.x),abs(radial.y)));
    float facet=1-smoothstep(.022,.16,abs(d+.42*rays-.63));
    aqua=lerp(float3(.005,.226,.296),float3(.042,.48,.555),rays);
    aqua+=float3(.044,.108,.092)*facet;
    alpha=.62;
    extra+=.19*edge+.035*facet;
}
else
{
    // The advected phase flows downstream. Sine/cosine keep the wrapped seam continuous.
    float a=6.2831853*UV.x;
    float flow=UV.y*8-t*8.1;
    float2 cyl=float2(cos(a),sin(a));
    float d=fluid.noise(cyl*2.7+float2(flow*.31,flow));
    float grit=fluid.noise(cyl*6+float2(flow*1.66,-flow*.54)+d);
    float strand=.5+.5*cos(a*6+d*3.7+.7*sin(flow*1.4));
    float fold=.5+.5*cos(a*3+flow*.84+grit*2.8);
    float turbulent=smoothstep(.12,1,UV.y);
    perturb=(float3(cyl,d-.5)*(.077+.18*turbulent)+float3(grit-.5,fold-.5,strand-.5)*.24);
    aqua=lerp(float3(.008,.118,.20),float3(.085,.556,.661),saturate(.16+.45*strand+.38*d));
    alpha=.48+.22*fold;
    froth=smoothstep(.69,.99,grit*.56+d*.35+strand*.14+.18*turbulent);
    extra=.29*pow(strand,9)+.15*pow(fold,12);
}
n=normalize(n+perturb);
float facing=saturate(abs(dot(v,n)));
float3 ray=reflect(-v,n);
float fresnel=.02+.98*pow(1-facing,4);
float stripe=abs(frac(.94*ray.x+.3*ray.y+.18*ray.z)-.5);
float reflection=(1-smoothstep(.021,.116,stripe))*smoothstep(-.4,.25,ray.z);
float white=pow(saturate(dot(ray,normalize(float3(-.4,-.83,.44)))),160);
float3 sky=lerp(float3(.072,.16,.204),float3(.53,.76,.98),saturate(.34+ray.z*.7));
sky+=reflection*float3(.72,.85,.94)+white*float3(2.1,2.05,1.9);
float3 result=alpha*aqua+sky*(.068+.69*fresnel)+float3(.67,1.02,1.12)*extra;
float opacity=saturate(alpha+fresnel*(1-alpha)+extra*.48);
return lerp(float4(result,opacity),float4(.91,1.34,1.43,.93),froth);
