// Adapted from Lumaris Cloud Surfing's FS_TEMPORAL. See LICENSE.CloudSurfing.txt.

StructuredBuffer<float4> ViewData;
Texture2D<float4> CloudRaw;
Texture2D<float> CloudDepth;
Texture2D<float4> PreviousCloud;
Texture2D<float> PreviousDepth;
RWTexture2D<float4> CloudFrame;

// Filter the current frame even when history is unavailable. Keep the local
// variance and extrema for clamping an otherwise valid reprojected sample.
float4 FilterCurrent(int2 Pixel, int2 LastPixel, float4 Center, out float4 Lower, out float4 Upper)
{
    const float3 Luma = float3(0.3, 0.5, 0.2);
    float CenterLuma = dot(Center.rgb, Luma);
    float4 MinColor = Center;
    float4 MaxColor = Center;
    float4 Sum = Center;
    float4 SumSquared = Center * Center;
    float4 Filtered = Center;
    float FilterWeight = 1.0;
    [unroll]
    for (int Y = -1; Y <= 1; ++Y)
    {
        [unroll]
        for (int X = -1; X <= 1; ++X)
        {
            if (X == 0 && Y == 0)
                continue;
            int2 Neighbor = clamp(Pixel + int2(X, Y), 0, LastPixel);
            float4 Sample = CloudRaw.Load(int3(Neighbor, 0));
            MinColor = min(MinColor, Sample);
            MaxColor = max(MaxColor, Sample);
            Sum += Sample;
            SumSquared += Sample * Sample;

            float SampleLuma = dot(Sample.rgb, Luma);
            float LumaChange = abs(SampleLuma - CenterLuma) / (0.35 * max(SampleLuma, CenterLuma) + 1.0e-4);
            float TransmittanceChange = abs(Sample.a - Center.a) * 10.0;
            float Weight = exp(-TransmittanceChange - LumaChange) * ((X == 0 || Y == 0) ? 1.0 : 0.6);
            Filtered += Sample * Weight;
            FilterWeight += Weight;
        }
    }
    float4 Mean = Sum / 9.0;
    float4 Deviation = sqrt(max(SumSquared / 9.0 - Mean * Mean, 0.0));
    Lower = max(MinColor, Mean - 1.6 * Deviation);
    Upper = min(MaxColor, Mean + 1.6 * Deviation);
    return Filtered / FilterWeight;
}

float ReadHistory(float2 CurrentUV, float2 Size, float CurrentDepth, out float4 Color, out float MotionPixels)
{
    Color = 0.0;
    MotionPixels = 0.0;
    float4 PreviousPosition = ViewData[5];
    float Elapsed = ViewData[3].w - ViewData[10].x;
    if (CurrentDepth <= 0.0 || PreviousPosition.w < 0.5 || Elapsed < 0.0 || Elapsed > 0.5)
        return 0.0;

    float4 Forward = ViewData[1];
    float4 Right = ViewData[2];
    float4 ProjectionOffsets = ViewData[9];
    float2 Screen = CurrentUV * float2(2.0, -2.0) + float2(-1.0, 1.0) - ProjectionOffsets.xy;
    float3 Ray = normalize(Forward.xyz + Right.xyz * (Screen.x * Forward.w) + ViewData[3].xyz * (Screen.y * Right.w));

    // Express the current cloud point relative to the previous camera. The
    // weather phase includes (9, 3.15) m/s in the source's XZ coordinate order.
    float3 PreviousPoint = ViewData[0].xyz - PreviousPosition.xyz + Ray * CurrentDepth + Elapsed * float3(3.15, 9.0, 0.0);
    float4 PreviousForward = ViewData[6];
    float4 PreviousRight = ViewData[7];
    float3 PreviousUp = ViewData[8].xyz;
    float ViewZ = dot(PreviousPoint, PreviousForward.xyz);
    if (ViewZ <= 1.0e-3 || PreviousForward.w <= 0.0 || PreviousRight.w <= 0.0)
        return 0.0;

    float2 PreviousScreen = float2(dot(PreviousPoint, PreviousRight.xyz), dot(PreviousPoint, PreviousUp))
        / (ViewZ * float2(PreviousForward.w, PreviousRight.w)) + ProjectionOffsets.zw;
    float2 PreviousUV = PreviousScreen * float2(0.5, -0.5) + 0.5;
    if (any(PreviousUV <= 0.0) || any(PreviousUV >= 1.0))
        return 0.0;

    // Reject disoccluded taps before reconstructing the history. A weighted
    // mean depth for a volume needs tolerance for view jitter and march steps.
    MotionPixels = length((PreviousUV - CurrentUV) * Size);
    float ExpectedDepth = length(PreviousPoint);
    float Tolerance = clamp(0.035 * ExpectedDepth, 40.0, 3000.0);
    float2 Texel = PreviousUV * Size - 0.5;
    int2 Base = int2(floor(Texel));
    int2 LastPixel = int2(Size) - 1;
    float2 Fraction = frac(Texel);
    float SumWeight = 0.0;
    [unroll]
    for (int Y = 0; Y < 2; ++Y)
    {
        [unroll]
        for (int X = 0; X < 2; ++X)
        {
            int2 Pixel = clamp(Base + int2(X, Y), 0, LastPixel);
            float Depth = PreviousDepth.Load(int3(Pixel, 0));
            float Agreement = Depth > 0.0 ? 1.0 - smoothstep(Tolerance * 0.45, Tolerance, abs(Depth - ExpectedDepth)) : 0.0;
            float2 Bilinear = lerp(1.0 - Fraction, Fraction, float2(X, Y));
            float Weight = Agreement * Bilinear.x * Bilinear.y;
            Color += PreviousCloud.Load(int3(Pixel, 0)) * Weight;
            SumWeight += Weight;
        }
    }
    Color /= max(SumWeight, 1.0e-4);
    return saturate(SumWeight);
}

[numthreads(8, 8, 1)]
void ResolveCloudCS(uint3 Id : SV_DispatchThreadID)
{
    uint2 Size;
    CloudFrame.GetDimensions(Size.x, Size.y);
    if (any(Id.xy >= Size))
        return;

    int2 Pixel = int2(Id.xy);
    float4 Current = CloudRaw.Load(int3(Pixel, 0));
    float4 Lower, Upper;
    float4 Filtered = FilterCurrent(Pixel, int2(Size) - 1, Current, Lower, Upper);
    float Depth = CloudDepth.Load(int3(Pixel, 0));
    float2 CurrentUV = (float2(Id.xy) + 0.5) / float2(Size);
    float4 History;
    float MotionPixels;
    float Validity = ReadHistory(CurrentUV, float2(Size), Depth, History, MotionPixels);
    History = clamp(History, Lower, Upper);

    float CurrentBlend = max(0.06, rcp(max(ViewData[10].y + 1.0, 1.0)));
    CurrentBlend = max(CurrentBlend, lerp(0.06, 0.25, smoothstep(2.0, 24.0, MotionPixels)));
    float SpatialBlend = lerp(0.9, lerp(0.5, 0.8, CurrentBlend), Validity);
    Current = lerp(Current, Filtered, SpatialBlend);
    CloudFrame[Id.xy] = lerp(Current, History, (1.0 - CurrentBlend) * Validity);
}
