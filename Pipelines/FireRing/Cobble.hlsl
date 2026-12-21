// Pixel material. Pos is in world cm. Return linear albedo and height in cm.
struct FSlateField
{
    float2 random2(float2 cell)
    {
        float3 h = frac(cell.xyx * float3(.1031,.1030,.0973));
        h += dot(h, h.yzx + 33.33);
        return frac((h.xx + h.yz) * h.zy);
    }

    float2 noise2(float2 p)
    {
        float2 i = floor(p), w = frac(p);
        w = w*w*(3.0-2.0*w);
        return lerp(lerp(random2(i), random2(i+float2(1,0)), w.x),
                    lerp(random2(i+float2(0,1)), random2(i+1), w.x), w.y) - .5;
    }
};
FSlateField rock;
float2 p = mul(float2x2(.918,.397,-.397,.918), Pos.xy) + float2(7.4,13.1);
float pixel = max(.001, max(length(ddx(p)), length(ddy(p))));
float2 cloud = rock.noise2(p*.055);
float2 fracture = rock.noise2(p*.241 + cloud*.62);
float2 flake = rock.noise2(p*.83 + fracture*.45);
float2 grit = rock.noise2(p*3.17) * (1.0-smoothstep(.11,.49,pixel));

// A warped, lightly stretched Voronoi network. The distance difference
// stays continuous even where the second-nearest site changes.
float2 q = (p + 3.4*cloud + 1.22*fracture + .42*flake + .14*grit) / float2(34,28);
float2 tile = floor(q), f = frac(q);
float first = 8, second = 8;
float2 id = 0, local = 0;
[unroll] for (int y=-1; y<=1; ++y)
{
    [unroll] for (int x=-1; x<=1; ++x)
    {
        float2 stepXY = float2(x,y);
        float2 offset = stepXY + .5 + .76*(rock.random2(tile+stepXY)-.5) - f;
        float d = dot(offset,offset);
        bool closer = d < first;
        second = min(second, max(first,d));
        first = min(first,d);
        id = closer ? tile+stepXY : id;
        local = closer ? offset : local;
    }
}
float2 variety = rock.random2(id + float2(67,23)) - .5;
float edge = 15.4*(sqrt(second)-sqrt(first));
float chips = smoothstep(.09,.47, flake.y + .48*fracture.x + .21*grit.x);
float gap = .26 + .18*fracture.y + .12*flake.x + .54*chips;
float aa = min(.6,.43*pixel);
float stone = smoothstep(gap-.11-aa, gap+.21+aa, edge);
float bevel = smoothstep(.0,1.55+.55*fracture.x, edge-gap);
float shoulder = 4.0*bevel*(1.0-bevel);

// Cleavage and pale mineral inclusions vary in direction from slab to slab.
float2 strata = rock.noise2(float2(p.x*.078, (p.y+p.x*variety.x)*.39)
                            + fracture*.8 + flake*.29 + variety*13);
float vein = 1.0-smoothstep(.008,.042+.035*pixel,
    abs(strata.y + .33*cloud.x + .15*flake.x + .052*grit.y - .14));
vein *= smoothstep(-.24,.25,cloud.y+fracture.y*.42);
float mineral = .28*cloud.y + .22*fracture.x + .19*strata.x + .18*flake.y + .21*grit.x;
float3 slab = float3(.164,.153,.139) + variety.y*float3(.047,.012,-.035);
slab *= (1.0 + .37*variety.x + mineral + .22*vein) * (.63+.37*bevel);
slab += float3(.025,.022,.017)*shoulder*(.60+flake.x);

// Small rounded inclusions sit in the darker soil between stones.
float2 pebbleCell = p*1.18;
float2 scatter = rock.random2(floor(pebbleCell) + 17.0);
float2 delta = frac(pebbleCell) - (.23 + .54*scatter);
float pebble = saturate(1.0-dot(delta,delta)*(18.0+32.0*scatter.y));
pebble *= smoothstep(.31,.61,scatter.x)*(1.0-smoothstep(.15,.68,pixel));
float3 earth = float3(.046,.036,.029)*(1.0 + .68*flake.x + .54*grit.y)
             + pebble*float3(.084,.073,.064);
float h = .73 + .17*variety.y + .09*dot(local,variety) + .11*cloud.y
        + .064*fracture.x + .046*strata.x + .023*flake.y + .009*grit.x;
h -= (1.0-bevel)*(.36+.09*chips);
float soil = .085 + .065*flake.x + .024*grit.y + .13*pebble;
// Soft occlusion beneath the centered drum, confined to this example level.
float radius=length(Pos.xy);
float occlusion=.029+.97*smoothstep(64,114,radius+grit.x*5.5+cloud.x*8);
float farFade=1.-smoothstep(290,970,radius);
return float4(lerp(earth,slab,stone)*occlusion*farFade,saturate(lerp(soil,h,stone)));
