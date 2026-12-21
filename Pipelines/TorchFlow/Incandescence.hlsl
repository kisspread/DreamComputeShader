// AlphaComposite uses premultiplied emission + background * (1-opacity).
// Coordinates increase from the base. Sample LOD zero on the linear flow RT.
float4 gas = Flow.SampleLevel(FlowSampler, float3(UV, SliceIndex), 0);
float heat = saturate(gas.z);
float soot = saturate(gas.w);
float border = smoothstep(0.0,0.16,min(UV.x,1.0-UV.x)) * smoothstep(0.0,0.14,1.0-UV.y);
float visible = saturate(border*SoftContact);

// Thin soot stays visible as the gases cool. Dark smoke absorbs scene light,
// while its lower curls scatter warm light from the flame underneath.
float hotMask = smoothstep(0.028,0.13,heat);
float haze = smoothstep(0.075,0.5,soot) * (1-hotMask) * 0.73;
float3 scatter = lerp(float3(0.033,0.032,0.040), float3(0.235,0.129,0.091),
                      saturate(1.17-UV.y+heat*2.5));
float3 fire = float3(0.84,0.106,0.009)*smoothstep(0.014,0.21,heat);
fire += float3(6.5,1.94,0.093) * pow(heat,1.83);
fire += float3(48.0,26.1,4.75) * pow(heat,4.1);
fire += float3(13.0,12.0,6.8) * pow(heat,7.0);
float4 beauty = float4(fire + scatter*haze, haze + hotMask*0.78) * visible;

// Display the same evolving data on an opaque-looking black rectangle.
float3 palette = float3(0.095,0.003,0.23)*smoothstep(0.03,0.39,soot);
palette = lerp(palette, float3(0.61,0.028,0.063), smoothstep(0.015,0.27,heat));
palette = lerp(palette, float3(2.9,0.51,0.019), smoothstep(0.2,0.57,heat));
palette += float3(4,3,0.75)*smoothstep(0.52,0.99,heat);
return lerp(beauty, float4(palette,1), Inspect);
