// AlphaComposite uses premultiplied emission + background * (1-opacity).
// Coordinates increase from the base. Sample LOD zero on the linear flow RT.
float4 gas = Texture2DSampleLevel(Flow, FlowSampler, UV, 0);
float heat = saturate(gas.z);
float soot = saturate(gas.w);
float border = smoothstep(0.0,0.16,min(UV.x,1.0-UV.x)) * smoothstep(0.0,0.14,1.0-UV.y);
float visible = saturate(border*SoftContact);

// Thin soot stays visible as the gases cool. Dark smoke absorbs scene light,
// while its lower curls scatter warm light from the flame underneath.
float hotMask = smoothstep(0.028,0.13,heat);
float haze = smoothstep(0.06,0.4,soot) * (1-hotMask) * 0.73;
float3 scatter = lerp(float3(0.052,0.044,0.045), float3(0.28,0.175,0.14),
                      saturate(0.98-UV.y+heat*2.5));
float3 fire = float3(0.84,0.106,0.009)*smoothstep(0.014,0.21,heat);
fire += float3(6.5,1.94,0.093) * pow(heat,1.83);
fire += float3(28.0,14.1,2.75) * pow(heat,4.1);
fire += float3(8.0,7.0,3.8) * pow(heat,7.0);
float4 beauty = float4(fire + scatter*haze, haze + hotMask*0.78) * visible;

// Display the same evolving data on an opaque-looking black rectangle.
float3 palette = float3(0.095,0.003,0.23)*smoothstep(0.03,0.39,soot);
palette = lerp(palette, float3(0.61,0.028,0.063), smoothstep(0.015,0.27,heat));
palette = lerp(palette, float3(2.9,0.51,0.019), smoothstep(0.2,0.57,heat));
palette += float3(4,3,0.75)*smoothstep(0.52,0.99,heat);
return lerp(beauty, float4(palette,1), Inspect);
