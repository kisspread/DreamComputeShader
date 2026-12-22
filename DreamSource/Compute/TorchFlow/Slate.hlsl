// Tumbled slate with mineral flecks and broken edges on an offset bond.
struct SlateNoise {
    float hash(float2 p) {
        float3 h = frac(float3(p.xyx) * float3(.1031,.11369,.13787));
        h += dot(h, h.yzx+19.19);
        return frac((h.x+h.y)*h.z);
    }
    float at(float2 p) {
        float2 i=floor(p), u=frac(p);
        u=u*u*(3.0-2.0*u);
        return lerp(lerp(hash(i),hash(i+float2(1,0)),u.x),
                    lerp(hash(i+float2(0,1)),hash(i+1),u.x),u.y);
    }
};
SlateNoise n;
float2 p = mul(float2x2(0.946,-0.324,0.324,0.946), Pos.xy) + float2(11,17);
float grain = n.at(p*0.81);
float stone = n.at(p*0.064 + 0.37*grain)*0.49 + n.at(p*0.17)*0.28 + grain*0.17 + n.at(p*2.3)*0.06;
float2 q = (p + grain*.41 + stone*1.15) / float2(83,56);
q.x += floor(q.y)*0.5;
float2 edge = (0.5-abs(frac(q)-0.5))*float2(83,56);
float groove = min(edge.x,edge.y);
float mortar = smoothstep(0.12,1.2,groove+grain*0.24);
float relief = lerp(0.42,1.0,mortar) * (0.79+0.35*n.hash(floor(q)));
return float3(0.155,0.130,0.125)*relief*(0.24+1.44*stone);
