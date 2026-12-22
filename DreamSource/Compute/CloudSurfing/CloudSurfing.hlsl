// Adapted from Lumaris Cloud Surfing, index.html at 3a86fb1 (classic renderer).
// See LICENSE.CloudSurfing.txt for the upstream MIT terms.

StructuredBuffer<float4> ViewData;
Texture2D<float4> Weather;
Texture3D<float4> Shape;
Texture3D<float4> Worley;
Texture3D<float4> Detail;
Texture2D<float4> AtmosphereTrans;
Texture2D<float4> AtmosphereSky;
RWTexture2D<float4> CloudRaw;
RWTexture2D<float> CloudDepth;
SamplerState DcsLinearWrap;

static const float Pi = 3.14159265359;
static const float PlanetRadius = 6360000.0;
static const float CloudBase = 1400.0;
static const float CloudTop = 9400.0;
static const float CirrusBase = 10400.0;
static const float CirrusTop = 11300.0;
static const float WeatherTile = 120000.0;
static const float DetailTile = 820.0;
static const float Extinction = 0.06;
static const float SunIntensity = 22.0;
static const float MinDensity = 0.0005;
static const float3 LuminanceWeights = float3(0.2126, 0.7152, 0.0722);

// Measured from the actual Weather, Shape, Worley and Detail bake used by CloudDrift.
static const float ShapeMean = 0.58037132;
static const float2 WorleyMeans = float2(0.53312564, 0.52680665);
static const float DetailMean = 0.24781145;
static const float DetailGain = 0.55 * 0.24403438 / 0.15012747;

struct FCloudField
{
    float Time;
    float Coverage;
    float3 SunDirection;
    float LightDetailBias;
};

struct FCoverage
{
    float Amount;
    float HeightFraction;
    float Tower;
    float TowerProfile;
    float4 WeatherTexel;
};

struct FSampleFootprint
{
    float Distance;
    float Step;
    float Pixel;
    float RenderPixel;
    float Near;
    float NearDeck;
    float ShapeMip;
    float Gradient;
};

struct FViewRay
{
    float3 Camera;
    float3 Direction;
    float3 PlanetPosition;
    float2 WeatherOrigin;
    float Radius;
    float Altitude;
    float Projection;
    float PixelAngle;
};

// Upstream lowCw. Closed-cell stratocumulus fills the base of the layer and
// the convective envelope tapers into turrets toward the top.
FCoverage LowCoverageFromWeather(float4 WeatherTexel, float Altitude, float Coverage)
{
    FCoverage Result = (FCoverage)0;
    Result.WeatherTexel = WeatherTexel;
    float Hf = (Altitude - CloudBase) / (CloudTop - CloudBase);
    Result.HeightFraction = Hf;
    if (Hf <= 0.0 || Hf >= 1.0)
        return Result;

    float Cd = saturate((WeatherTexel.r - (1.02 - Coverage * 1.05)) * 4.5);
    float DeckTop = (0.06 + 0.1 * Cd) * lerp(0.45, 1.0, WeatherTexel.b);
    float DeckProfile = smoothstep(0.0, 0.012, Hf) * saturate((1.0 - Hf / DeckTop) * 1.3);
    float CellOn = smoothstep(-0.16, 0.2, WeatherTexel.b - 1.0 + Cd * 1.12);
    float Deck = CellOn * DeckProfile * 0.8 * lerp(0.9, 1.3, smoothstep(0.3, 0.8, WeatherTexel.b));

    float Blob = saturate(WeatherTexel.g * (0.35 + Coverage * 1.3));
    float TowerTop = min(0.94 * pow(saturate((Blob - 0.03) / 0.85), 0.8)
        * lerp(0.85, 1.15, smoothstep(0.2, 0.85, WeatherTexel.b)), 0.93);
    float TowerDepth = 1.0 - Hf / max(TowerTop, 0.001);
    Result.TowerProfile = smoothstep(0.0, 0.02, Hf)
        * pow(min(saturate(TowerDepth * 1.35), saturate(TowerDepth * 6.0)), 0.6);
    float Tower = smoothstep(0.03, 0.5, Blob) * Result.TowerProfile * 0.9;
    Result.Tower = saturate((Tower - Deck) * 6.0 + 0.5);
    Result.Amount = max(Deck, Tower);
    return Result;
}

// Upstream lowC adds a laterally offset copy that shares the tower's height profile.
FCoverage LowCoverage(float2 Xz, float Altitude, float Coverage)
{
    if (Altitude <= CloudBase || Altitude >= CloudTop)
        return (FCoverage)0;

    float4 WeatherTexel = Weather.SampleLevel(DcsLinearWrap, Xz / WeatherTile, 0.0);
    FCoverage Result = LowCoverageFromWeather(WeatherTexel, Altitude, Coverage);
    float Hf = Result.HeightFraction;
    float Stagger = smoothstep(0.0, 0.3, Hf) * (1.0 - smoothstep(0.45, 0.85, Hf));
    if (Stagger > 0.01 && WeatherTexel.g * (0.35 + Coverage * 1.3) > 0.005)
    {
        float HeightAboveBase = Altitude - CloudBase;
        float2 Offset = 550.0 * Stagger * float2(sin(HeightAboveBase * 0.0029 + 1.7), cos(HeightAboveBase * 0.0023 + 0.4));
        float Copy = Weather.SampleLevel(DcsLinearWrap, (Xz + Offset) / WeatherTile, 0.0).g;
        float Blob = saturate(Copy * (0.35 + Coverage * 1.3));
        float Lobe = min(smoothstep(0.03, 0.5, Blob) * 0.9 * Result.TowerProfile * 0.9, Result.Amount * 1.5 + 0.25);
        if (Lobe > Result.Amount)
        {
            Result.Amount = Lobe;
            Result.Tower = 1.0;
        }
    }
    return Result;
}

float CirrusCoverage(float2 Xz, float Altitude, float Coverage)
{
    float HeightFraction = (Altitude - CirrusBase) / (CirrusTop - CirrusBase);
    if (HeightFraction <= 0.0 || HeightFraction >= 1.0)
        return 0.0;
    float Field = Weather.SampleLevel(DcsLinearWrap, Xz * (0.53 / WeatherTile) + float2(0.37, 0.11), 0.0).a;
    float Threshold = 1.02 - Coverage * 0.72;
    float Profile = 4.0 * HeightFraction * (1.0 - HeightFraction);
    return smoothstep(Threshold, Threshold + 0.75, Field) * Profile * Profile;
}

float NormalizeShape(float4 Texel)
{
    float Lower = dot(Texel.gba, float3(0.625, 0.25, 0.125)) - 1.0;
    return max(((Texel.r - Lower) / (1.0 - Lower) - 0.64) * 3.3, 0.0);
}

float2 EvaluateShape(float2 Xz, float Height, float Mip, float Time)
{
    float3 ShapeUv = float3(Xz.x, Height + Time * 1.5, Xz.y) / 6000.0;
    float Fine = NormalizeShape(Shape.SampleLevel(DcsLinearWrap, ShapeUv, Mip));
    float MipLoss = max(Mip - 1.0, 0.0);
    float MipLossSquared = MipLoss * MipLoss;
    float Contrast = min(1.0 + MipLossSquared * (0.06 + 0.0035 * MipLossSquared), 3.0);
    Fine = max(ShapeMean + (Fine - ShapeMean) * Contrast, 0.0);

    float3 BroadUv = float3(Xz.y, Height * 1.15 + 900.0, Xz.x) * (0.27 / 6000.0) + float3(0.31, 0.0, 0.67);
    float Broad = NormalizeShape(Shape.SampleLevel(DcsLinearWrap, BroadUv, max(Mip - 1.5, 0.0)));
    return float2(max((lerp(Fine, Broad, 0.45) - 0.5) * 1.3 + 0.5, 0.0), Broad);
}

FSampleFootprint MakeFootprint(float Distance, float StepM, float PixelAngle, float Tower)
{
    FSampleFootprint Result;
    Result.Distance = Distance;
    Result.Step = StepM;
    Result.Pixel = max(Distance * PixelAngle, 0.001);
    Result.RenderPixel = Result.Pixel * 1.6;
    Result.Near = 1.0 - smoothstep(2000.0, 3500.0, Distance);
    Result.NearDeck = Result.Near * (1.0 - Tower);
    float ScreenMip = lerp(log2(max(Result.RenderPixel * 5.0 / 94.0, 0.001)), -9.0, Result.Near);
    float FarMipBias = 0.5 * max(smoothstep(45.0, 150.0, Result.Pixel), smoothstep(4000.0, 14000.0, Distance));
    Result.ShapeMip = clamp(max(log2(Result.Pixel / 47.0) + 0.5, ScreenMip) + FarMipBias, 0.0, 4.5);
    Result.Gradient = lerp(clamp(3.0 * min(65.0 / max(StepM, 0.001), Result.RenderPixel / 10.0), 1.0, 3.0), 1.0, Result.NearDeck);
    return Result;
}

float CoverageWeight(FCoverage Sample)
{
    return smoothstep(0.04 + 0.2 * Sample.Tower * saturate((Sample.HeightFraction - 0.15) * 2.0), 0.55, Sample.Amount);
}

float SharpenDensity(float Density, float HeightFraction)
{
    return saturate(Density * lerp(2.2, 4.0, saturate(HeightFraction * 4.0)));
}

float NormalizeWorley(float3 Value, float3 Weights)
{
    return saturate((dot(Value, Weights) - 0.5) * 2.6);
}

// Upstream erode: replace subpixel Worley octaves with measured means and
// switch gradually to the irregular detail volume beyond the near deck.
float Erode(float Density, float2 Xz, float Height, FCoverage Sample, FSampleFootprint Footprint, float Broad, float Time, float MipBias)
{
    float Fade = saturate(1.0 - Footprint.Distance / 100000.0);
    if (Fade <= 0.0)
        return SharpenDensity(saturate(Density - 0.12), Sample.HeightFraction);

    float2 Warp = Sample.WeatherTexel.ar - 0.5;
    float3 DetailPosition = float3(Xz.x, Height, Xz.y) / DetailTile + Time * float3(0.012, -0.02, 0.0)
        + 1.5 * float3(Warp, Warp.x - Warp.y);
    float2 Octaves = WorleyMeans;
    if (Footprint.NearDeck >= 0.001)
    {
        float Octave1Weight = min(1.0 - smoothstep(35.0, 100.0, Footprint.Pixel),
            max(smoothstep(5.0, 10.0, 250.0 / Footprint.RenderPixel), Footprint.Near))
            * (1.0 - 0.75 * smoothstep(3000.0, 12000.0, Footprint.Distance));
        float Octave2Weight = min(1.0 - smoothstep(12.0, 30.0, Footprint.Pixel),
            max(smoothstep(5.0, 10.0, 30.0 / Footprint.RenderPixel), Footprint.Near));
        float LogPixel = log2(max(Footprint.Pixel, 1.0));
        if (Octave1Weight > 0.002)
        {
            float Mip = max(Footprint.ShapeMip, LogPixel - 4.68);
            float3 Texel = Worley.SampleLevel(DcsLinearWrap, DetailPosition, Mip).rgb;
            Octaves.x = lerp(Octaves.x, NormalizeWorley(Texel, float3(0.625, 0.25, 0.125)), Octave1Weight);
        }
        if (Octave2Weight > 0.002)
        {
            float Mip = max(clamp(log2(max(Footprint.Distance, 1.0) / 1100.0), 0.0, 5.0), LogPixel - 2.76);
            if (Mip < 4.5)
            {
                float3 Rotated = float3(dot(DetailPosition, float3(0.8, -0.28, 0.53)),
                    dot(DetailPosition, float3(0.36, 0.93, -0.07)), dot(DetailPosition, float3(-0.48, 0.24, 0.84)));
                float3 Texel = Worley.SampleLevel(DcsLinearWrap, Rotated * 5.3 + 0.37, Mip).rgb;
                Octaves.y = lerp(Octaves.y, NormalizeWorley(Texel, float3(0.5, 0.3, 0.2)), Octave2Weight);
            }
            else
            {
                Octaves.y = Octaves.x;
            }
        }
    }

    float DetailValue = 0.5 * (Octaves.x + Octaves.y);
    if (Footprint.NearDeck < 0.999)
    {
        float FilterWidth = max(Footprint.RenderPixel, 0.5 * Footprint.Step * (1.0 - smoothstep(150.0, 600.0, Footprint.Distance)));
        float Mip = log2(max(FilterWidth, 0.001) / 6.4) + 0.8 + MipBias;
        float First = Detail.SampleLevel(DcsLinearWrap, DetailPosition, max(0.0, Mip)).r;
        float Second = DetailMean;
        if (Mip + 2.2 < 6.5)
        {
            float3 Rotated = float3(dot(DetailPosition, float3(0.36, 0.93, -0.07)),
                dot(DetailPosition, float3(-0.48, 0.24, 0.84)), dot(DetailPosition, float3(0.8, -0.28, 0.53)));
            Second = Detail.SampleLevel(DcsLinearWrap, Rotated * 4.6 + 0.61, max(0.0, Mip + 2.2)).r;
        }
        float Irregular = 0.5 * (WorleyMeans.x + WorleyMeans.y)
            + ((First - DetailMean) + 0.25 * (Second - DetailMean)) * DetailGain;
        DetailValue = lerp(Irregular, DetailValue, Footprint.NearDeck);
    }

    float Carve = lerp(DetailValue, 1.0 - DetailValue, saturate(Sample.HeightFraction * 9.0)) * 0.48 * Fade
        * lerp(lerp(0.55, 1.0, saturate(Density * 2.5)), 1.0, 1.0 - Footprint.NearDeck)
        * lerp(1.0, lerp(0.5, 1.3, smoothstep(0.15, 0.85, Broad)), smoothstep(2500.0, 6000.0, Footprint.Distance));
    return SharpenDensity(saturate((Density - Carve) / max(1.0 - Carve, 0.01)), Sample.HeightFraction);
}

// Upstream densF. The shape margin also gives the empty-space march a step bound.
float FullDensity(float2 Xz, float Height, FCoverage Sample, FSampleFootprint Footprint, FCloudField Field, float DetailBias, out float Margin)
{
    Margin = 1.0;
    if (Sample.Amount <= 0.04)
        return 0.0;
    float2 BaseShape = EvaluateShape(Xz, Height, Footprint.ShapeMip, Field.Time);
    Margin = 1.0 - Sample.Amount - BaseShape.x;
    if (Margin >= 0.0)
        return 0.0;

    float Density = saturate(-Margin * 1.7 * lerp(1.0, Footprint.Gradient, Sample.Tower)) * CoverageWeight(Sample);
    float Connectivity = smoothstep(0.18, 0.3, Sample.HeightFraction) * smoothstep(0.4, 0.7, Sample.Tower)
        * (1.0 - Footprint.Near) * (1.0 - smoothstep(0.45, 0.75, Sample.Amount));
    if (Connectivity > 0.01)
    {
        float Below = EvaluateShape(Xz, Height - 700.0, Footprint.ShapeMip + 1.0, Field.Time).x;
        Density *= lerp(1.0, smoothstep(-0.3, 0.05, Below - 1.0 + Sample.Amount), Connectivity);
    }
    return Density > 0.0 ? Erode(Density, Xz, Height, Sample, Footprint, BaseShape.y, Field.Time, DetailBias) : 0.0;
}

// Upstream densL: long sun taps keep the coarse shape and the mean erosion.
float CoarseDensity(float2 Xz, float Height, float Mip, float Gradient, FCloudField Field)
{
    if (Height >= CirrusBase)
    {
        float Cirrus = CirrusCoverage(Xz, Height, Field.Coverage);
        return Cirrus * Cirrus * 0.022;
    }
    FCoverage Sample = LowCoverage(Xz, Height, Field.Coverage);
    if (Sample.Amount <= 0.04)
        return 0.0;
    float BaseShape = EvaluateShape(Xz, Height, Mip, Field.Time).x;
    float Density = saturate((BaseShape - 1.0 + Sample.Amount) * 1.7 * lerp(1.0, Gradient, Sample.Tower)) * CoverageWeight(Sample);
    return SharpenDensity(saturate(Density - 0.12), Sample.HeightFraction);
}

float CirrusDensity(float2 Xz, float Height, float Coverage, float Mip)
{
    float3 Uvw = float3(Xz.x * 0.25, Height * 0.6, Xz.y) * (0.22 / DetailTile);
    float Streak = NormalizeWorley(Worley.SampleLevel(DcsLinearWrap, Uvw, Mip).rgb, float3(0.5, 0.3, 0.2));
    return Coverage * Coverage * lerp(0.25, 1.6, Streak * Streak) * 0.022;
}

// Sphere intersections use the altitude difference to avoid subtracting nearly
// equal squared radii. Projection is dot(Camera - PlanetCenter, RayDirection).
bool SphereRoots(FViewRay Ray, float Height, out float2 Roots)
{
    float C = (Ray.Altitude - Height) * (2.0 * PlanetRadius + Ray.Altitude + Height);
    float Discriminant = Ray.Projection * Ray.Projection - C;
    Roots = 0.0;
    if (Discriminant < 0.0)
        return false;
    float Root = sqrt(Discriminant);
    if (Ray.Projection > 0.0)
    {
        Roots.x = -Ray.Projection - Root;
        Roots.y = C / Roots.x;
    }
    else
    {
        Roots.y = -Ray.Projection + Root;
        Roots.x = Roots.y > 0.0 ? C / Roots.y : 0.0;
    }
    return true;
}

bool CloudSegment(FViewRay Ray, float Base, float Top, float Limit, out float2 Segment)
{
    Segment = 0.0;
    float2 Outer;
    if (!SphereRoots(Ray, Top, Outer) || Outer.y <= 0.0)
        return false;
    float2 Inner;
    bool HasInner = SphereRoots(Ray, Base, Inner);
    if (Ray.Altitude < Base)
    {
        if (!HasInner || Inner.y < 0.0)
            return false;
        Segment = float2(Inner.y, Outer.y);
    }
    else
    {
        Segment = float2(max(Outer.x, 0.0), HasInner && Inner.x > 0.0 ? Inner.x : Outer.y);
    }
    Segment.y = min(Segment.y, Limit);
    return Segment.y > Segment.x;
}

float AltitudeAtDistance(FViewRay Ray, float Distance)
{
    float Delta = Distance * (2.0 * Ray.Projection + Distance);
    return Ray.Altitude + Delta / (sqrt(Ray.Radius * Ray.Radius + Delta) + Ray.Radius);
}

float3 AirExtinction(float Height)
{
    Height = max(Height, 0.0);
    const float3 Rayleigh = float3(5.802, 13.558, 33.1) * 1.0e-6;
    return Rayleigh * exp(-Height / 8000.0) + 8.396e-6 * exp(-Height / 1200.0);
}

float3 IntegrateAir(FViewRay Ray, float NearDistance, float FarDistance, uint Steps)
{
    float StepM = max(FarDistance - NearDistance, 0.0) / float(Steps);
    float3 Depth = 0.0;
    [loop]
    for (uint Tap = 0; Tap < Steps; ++Tap)
        Depth += AirExtinction(AltitudeAtDistance(Ray, NearDistance + (float(Tap) + 0.5) * StepM));
    return Depth * StepM;
}

float3 SkyRadiance(float3 Direction, float3 Up, float Altitude, float3 Sun)
{
    float Mu = clamp(dot(Direction, Up), -1.0, 1.0);
    float Dip = atan2(sqrt(max(Altitude, 0.0) * (2.0 * PlanetRadius + max(Altitude, 0.0))), PlanetRadius);
    float Elevation = asin(Mu) + Dip;
    float V = 0.5 + 0.5 * sign(Elevation) * sqrt(saturate(abs(Elevation) / (0.5 * Pi)));
    float CosAzimuth = dot(Direction, Sun) - Mu * dot(Sun, Up);
    float SinAzimuth = dot(cross(Sun, Direction), Up);
    float U = abs(CosAzimuth) + abs(SinAzimuth) > 1.0e-6 ? atan2(SinAzimuth, CosAzimuth) / (2.0 * Pi) : 0.0;
    return AtmosphereSky.SampleLevel(DcsLinearWrap, float2(U, clamp(V, 0.004, 0.996)), 0.0).rgb * SunIntensity;
}

float3 DirectSun(float Height, float SunCosine)
{
    const float2 HalfTexel = 0.5 / float2(256.0, 64.0);
    float2 Uv = float2(0.5 + 0.5 * SunCosine, Height / 100000.0);
    return AtmosphereTrans.SampleLevel(DcsLinearWrap, clamp(Uv, HalfTexel, 1.0 - HalfTexel), 0.0).rgb * SunIntensity;
}

float4 HenyeyGreenstein(float Cosine, float4 Anisotropy)
{
    float4 G2 = Anisotropy * Anisotropy;
    return (1.0 - G2) / (4.0 * Pi * pow(1.0 + G2 - 2.0 * Anisotropy * Cosine, 1.5));
}

float InterleavedGradientNoise(float2 Pixel)
{
    return frac(52.9829189 * frac(dot(Pixel, float2(0.06711056, 0.00583715))));
}

float CameraAirLight(FViewRay Ray, float SunCosine, FCloudField Field)
{
    if (Ray.Altitude >= CloudTop || SunCosine <= 0.02)
        return 1.0;

    const float4 Heights = CloudBase + float4(250.0, 700.0, 1600.0, 3600.0);
    const float4 Lengths = float4(450.0, 600.0, 1500.0, 1500.0);
    float OpticalDepth = 0.0;
    [loop]
    for (uint Tap = 0; Tap < 4; ++Tap)
    {
        float Height = Heights[Tap];
        if (Height >= Ray.Altitude)
        {
            float2 Xz = Ray.WeatherOrigin + Field.SunDirection.yx * ((Height - Ray.Altitude) / SunCosine);
            OpticalDepth += CoarseDensity(Xz, Height, 2.5, 1.0, Field) * Lengths[Tap];
        }
    }
    return lerp(0.22, 1.0, exp(-OpticalDepth * Extinction * 0.6));
}

float3 ShadeCloud(float2 Xz, float Height, float Density, FCoverage Sample, FSampleFootprint Footprint,
    float3 Radial, float3 ViewDirection, float4 Phase, float3 SkyAmbient, float SunJitter, FCloudField Field, bool Cirrus)
{
    float SunCosine = dot(Radial, Field.SunDirection);
    float FarLight = max(smoothstep(3000.0, 9000.0, Footprint.Distance), smoothstep(40.0, 110.0, Footprint.Pixel));
    float LightStep = lerp(38.0, max(60.0, Footprint.Pixel * 1.5), FarLight);
    float Growth = lerp(2.1, 4.0, FarLight);
    float Travel = 0.0;
    float FirstTap = 0.0;
    float Tau = 0.0;
    uint TapCount = FarLight > 0.98 ? 3 : 6;
    [loop]
    for (uint Tap = 0; Tap < TapCount; ++Tap)
    {
        bool Eroded = Tap < 2 && (FarLight < 0.5 || Field.LightDetailBias > 0.5) && !Cirrus;
        float Jitter = frac(SunJitter + float(Tap) * 0.618);
        Jitter = (Eroded && FarLight < 0.5 && (Footprint.NearDeck > 0.5 || Field.LightDetailBias < 0.5))
            ? Jitter : 0.5 + (Jitter - 0.5) * 0.3;
        float LightDistance = Travel + LightStep * Jitter;
        float2 LightXz = Xz + Field.SunDirection.yx * LightDistance;
        float LightHeight = Height + SunCosine * LightDistance;
        float LightDensity;
        if (Eroded)
        {
            FCoverage LightSample = LowCoverage(LightXz, LightHeight, Field.Coverage);
            float Margin;
            LightDensity = FullDensity(LightXz, LightHeight, LightSample, Footprint, Field, Field.LightDetailBias, Margin);
        }
        else
        {
            float LightMip = Footprint.ShapeMip + float(Tap) * lerp(0.6, 1.2, FarLight) + FarLight;
            LightDensity = CoarseDensity(LightXz, LightHeight, LightMip, Footprint.Gradient, Field);
        }
        if (Tap == 0)
            FirstTap = LightDensity;
        Tau += LightDensity * LightStep * (Tap < 3 ? 1.0 : 1.0 - FarLight);
        Travel += LightStep;
        LightStep = min(LightStep * Growth, 2500.0);
    }

    Tau *= Extinction;
    float HighSun = smoothstep(0.25, 0.75, SunCosine);
    float Fill = lerp(1.0, 0.3, HighSun);
    float4 Attenuation = exp(-Tau * float4(1.0, 0.45, 0.2025, 0.091125));
    float Scatter = dot(Attenuation * Phase, float4(1.0, 0.56, 0.3136, 0.175616));
    float Diffusion = 1.0 / (1.0 + 0.11 * Tau);
    Scatter += Fill * (0.25 * 0.08 * Diffusion + 0.12 * max(0.0, Diffusion - exp(-Tau * 0.091)));
    float Orientation = saturate(0.5 + 1.8 * (Density - FirstTap));
    float Edge = lerp(1.0, saturate(0.3 + pow(Density, 0.55) * 1.35), 0.5);
    float3 Sun = DirectSun(Height, SunCosine);
    float3 Direct = Sun * (Scatter * Edge * 2.6 * lerp(1.0, lerp(0.3, 1.4, Orientation), FarLight));

    float HeightLight = Cirrus ? 0.7 : saturate(Sample.HeightFraction * 2.2);
    float SkyVisibility = 1.0;
    float Occlusion = lerp(0.4, 1.0, exp(-Density * 0.9));
    if (!Cirrus)
    {
        float AboveCoverage = LowCoverageFromWeather(Sample.WeatherTexel, Height + 300.0, Field.Coverage).Amount
            + 0.7 * LowCoverageFromWeather(Sample.WeatherTexel, Height + 1000.0, Field.Coverage).Amount;
        SkyVisibility = exp(-1.5 * AboveCoverage);
        float ProbeStep = lerp(60.0, max(60.0, Footprint.Pixel * 1.2), FarLight) * lerp(1.0, 4.0, 1.0 - Footprint.NearDeck);
        float3 ProbeOffset = (Radial - ViewDirection) * (0.7 * ProbeStep);
        float ProbeDensity = CoarseDensity(Xz + ProbeOffset.yx, Height + dot(ProbeOffset, Radial),
            Footprint.ShapeMip + 2.5, Footprint.Gradient, Field);
        Occlusion *= max(exp(-0.8 * lerp(1.0, 0.4, Sample.Tower) * ProbeDensity * 3.0),
            lerp(lerp(0.35, 0.7, FarLight), 0.6, Sample.Tower));
    }
    float3 Ambient = SkyAmbient * (1.4 * 4.0 * lerp(1.0, 0.75, HighSun) * lerp(1.0, 1.2, FarLight)
        * lerp(0.4, 1.0, SkyVisibility) * lerp(0.7, 1.0, HeightLight) * Occlusion);
    float Bounce = max(SunCosine, 0.0) * (0.028 * (1.0 - HeightLight * 0.5) * Occlusion + 0.012 + 0.04 * (1.0 - HeightLight));
    return Direct + Ambient + dot(Sun, LuminanceWeights) * (Bounce * Fill * Occlusion);
}

// The interval after an empty step can span hundreds of metres. Refine the
// first hit before integrating the light so the edge follows the density field.
float RefineSurface(FViewRay Ray, float2 Interval, float StepM, FSampleFootprint Footprint, FCloudField Field)
{
    uint Refinements = uint(clamp(ceil(log2(max(Interval.y - Interval.x, StepM) / StepM)) + 3.0, 3.0, 8.0));
    [loop]
    for (uint Pass = 0; Pass < Refinements; ++Pass)
    {
        float Distance = (Interval.x + Interval.y) * 0.5;
        float Height = AltitudeAtDistance(Ray, Distance);
        float2 Xz = Ray.WeatherOrigin + Ray.Direction.yx * Distance;
        FCoverage Sample = LowCoverage(Xz, Height, Field.Coverage);
        float Margin;
        if (FullDensity(Xz, Height, Sample, Footprint, Field, 0.0, Margin) > MinDensity)
            Interval.y = Distance;
        else
            Interval.x = Distance;
    }
    return Interval.y;
}

void MarchSegment(FViewRay Ray, float2 Segment, bool Cirrus, FCloudField Field, float2 Jitter,
    float3 AirRadiance, float3 SkyAmbient, float4 Phase,
    inout float3 Scattering, inout float Transmittance, inout float DepthMoment)
{
    float Distance = Segment.x;
    float PreviousAirDistance = Segment.x;
    float3 AirDepth = IntegrateAir(Ray, 0.0, Segment.x, 4);
    float LastEmptyDistance = Segment.x;
    float LastLeap = 0.0;
    uint FineSteps = 0;
    uint DenseSamples = 0;
    bool Inside = true;
    bool Leaped = false;
    uint IterationLimit = Cirrus ? 40 : 160;
    [loop]
    for (uint Iteration = 0; Iteration < IterationLimit && Distance < Segment.y; ++Iteration)
    {
        bool Coarse = !Cirrus && Iteration >= 128;
        float StepM = clamp(Distance * Ray.PixelAngle * 1.4, min(max(22.0, Distance * 0.0035), 700.0), 700.0)
            * (1.0 + float(Iteration) * 0.012);
        if (Coarse)
            StepM = max(StepM, Distance * 0.02);
        StepM = min(StepM, Segment.y - Distance);
        float EmptyStep = max(StepM, Distance * 0.01);
        float SampleDistance = Distance + Jitter.x * StepM;
        float Height = AltitudeAtDistance(Ray, SampleDistance);
        float2 Xz = Ray.WeatherOrigin + Ray.Direction.yx * SampleDistance;
        FCoverage Sample = (FCoverage)0;
        if (Cirrus)
            Sample.Amount = CirrusCoverage(Xz, Height, Field.Coverage);
        else
            Sample = LowCoverage(Xz, Height, Field.Coverage);

        if (Sample.Amount <= 0.01)
        {
            Inside = false;
            LastEmptyDistance = SampleDistance;
            if (FineSteps > 0)
            {
                --FineSteps;
                Distance += StepM;
            }
            else
            {
                LastLeap = EmptyStep * 3.5;
                Distance += LastLeap;
                Leaped = true;
            }
            continue;
        }
        if (Leaped && !Coarse)
        {
            Leaped = false;
            FineSteps = 4;
            Distance = max(Distance - LastLeap + StepM, Segment.x);
            continue;
        }
        FineSteps = 3;
        FSampleFootprint Footprint = MakeFootprint(SampleDistance, StepM, Ray.PixelAngle, Sample.Tower);
        float Margin = 0.0;
        float Density;
        if (Cirrus)
            Density = CirrusDensity(Xz, Height, Sample.Amount, Footprint.ShapeMip);
        else
            Density = FullDensity(Xz, Height, Sample, Footprint, Field, 0.0, Margin);

        if (Density <= MinDensity)
        {
            Inside = false;
            LastEmptyDistance = SampleDistance;
            float MarginStep = min(Margin * 400.0 * exp2(0.3 * Footprint.ShapeMip), min(1500.0, EmptyStep * 6.0));
            Distance += max(EmptyStep, MarginStep);
            continue;
        }
        if (!Inside && !Cirrus && !Coarse && SampleDistance > LastEmptyDistance)
        {
            Inside = true;
            float Surface = RefineSurface(Ray, float2(LastEmptyDistance, SampleDistance), StepM, Footprint, Field);
            Distance = clamp(Surface + (0.5 - Jitter.x) * StepM * 0.6, Segment.x, Segment.y);
            continue;
        }
        Inside = true;

        float3 Radial = normalize(Ray.PlanetPosition + SampleDistance * Ray.Direction);
        float3 Light = ShadeCloud(Xz, Height, Density, Sample, Footprint, Radial, Ray.Direction, Phase, SkyAmbient, Jitter.y, Field, Cirrus);
        float AirStep = max(SampleDistance - PreviousAirDistance, 0.0);
        if (AirStep > 0.0)
            AirDepth += IntegrateAir(Ray, PreviousAirDistance, SampleDistance, AirStep > 1600.0 ? 4 : 1);
        PreviousAirDistance = SampleDistance;
        float3 AirTransmittance = exp(-AirDepth);
        float3 Radiance = Light * AirTransmittance + AirRadiance * (1.0 - AirTransmittance);
        float StepTransmittance = exp(-Density * Extinction * StepM);
        float Weight = Transmittance * (1.0 - StepTransmittance);
        Scattering += Weight * Radiance;
        DepthMoment += Weight * SampleDistance;
        Transmittance *= StepTransmittance;

        ++DenseSamples;
        float FarCutoff = smoothstep(5000.0, 25000.0, SampleDistance);
        if (Transmittance < lerp(0.008, 0.12, FarCutoff) || (float(DenseSamples) >= lerp(48.0, 6.0, FarCutoff) && Transmittance < 0.4))
        {
            // Close the residual opaque tail with the last sample's radiance.
            Scattering += Transmittance * Radiance;
            DepthMoment += Transmittance * SampleDistance;
            Transmittance = 0.0;
            break;
        }
        Distance += StepM;
    }
}

[numthreads(8, 8, 1)]
void MarchCloudCS(uint3 Id : SV_DispatchThreadID)
{
    uint2 OutputSize;
    CloudRaw.GetDimensions(OutputSize.x, OutputSize.y);
    if (any(Id.xy >= OutputSize))
        return;

    float4 PositionAndCoverage = ViewData[0];
    float4 ForwardAndTanX = ViewData[1];
    float4 RightAndTanY = ViewData[2];
    float4 UpAndTime = ViewData[3];
    float2 Screen = (float2(Id.xy) + 0.5) / float2(OutputSize) * float2(2.0, -2.0) + float2(-1.0, 1.0);
    Screen -= ViewData[9].xy;
    FCloudField Field;
    Field.Time = UpAndTime.w;
    Field.Coverage = saturate(PositionAndCoverage.w);
    Field.SunDirection = normalize(ViewData[4].xyz);

    FViewRay Ray;
    Ray.Camera = PositionAndCoverage.xyz;
    Ray.Direction = normalize(ForwardAndTanX.xyz + RightAndTanY.xyz * (Screen.x * ForwardAndTanX.w)
        + UpAndTime.xyz * (Screen.y * RightAndTanY.w));
    Ray.PlanetPosition = Ray.Camera + float3(0.0, 0.0, PlanetRadius);
    Ray.Radius = length(Ray.PlanetPosition);
    Ray.Altitude = Ray.Camera.z + dot(Ray.Camera.xy, Ray.Camera.xy) / (Ray.Radius + Ray.PlanetPosition.z);
    Ray.Projection = dot(Ray.PlanetPosition, Ray.Direction);
    Ray.PixelAngle = 2.0 * RightAndTanY.w / float(OutputSize.y);
    Ray.WeatherOrigin = Ray.Camera.yx + float2(21000.0, 7750.0) + Field.Time * float2(9.0, 3.15);

    float2 Ground;
    bool HitsGround = SphereRoots(Ray, 0.0, Ground) && Ground.x > 0.0;
    float End = HitsGround ? min(Ground.x, 380000.0) : 380000.0;
    // CloudDrift's distant ocean is a plane at -150 cm in UE world space.
    if (Ray.Direction.z < -1.0e-6 && Ray.Camera.z > -1.5)
        End = min(End, (-1.5 - Ray.Camera.z) / Ray.Direction.z);

    float2 LowSegment, HighSegment;
    bool Low = CloudSegment(Ray, CloudBase, CloudTop, End, LowSegment);
    bool High = CloudSegment(Ray, CirrusBase, CirrusTop, End, HighSegment);
    if (!Low && !High)
    {
        CloudRaw[Id.xy] = float4(0.0, 0.0, 0.0, 1.0);
        CloudDepth[Id.xy] = 0.0;
        return;
    }

    float3 Radial = Ray.PlanetPosition / Ray.Radius;
    float SunCosine = dot(Radial, Field.SunDirection);
    Field.LightDetailBias = 1.5 * smoothstep(0.2, 0.45, SunCosine);
    float3 Sunward = Field.SunDirection - SunCosine * Radial;
    float3 Ambient = (SkyRadiance(Radial, Radial, Ray.Altitude, Field.SunDirection)
        + 0.6 * SkyRadiance(normalize(0.5 * Radial + Sunward), Radial, Ray.Altitude, Field.SunDirection)
        + 0.8 * SkyRadiance(normalize(0.5 * Radial - Sunward), Radial, Ray.Altitude, Field.SunDirection)) / 2.4;
    Ambient = lerp(Ambient, dot(Ambient, LuminanceWeights), 0.5 * smoothstep(0.25, 0.75, SunCosine));

    float2 Atmo;
    SphereRoots(Ray, 60000.0, Atmo);
    float AirEnd = HitsGround ? Ground.x : max(Atmo.y, 1.0);
    float3 FullAirTransmittance = exp(-IntegrateAir(Ray, 0.0, AirEnd, 8));
    float3 AirRadiance = SkyRadiance(Ray.Direction, Radial, Ray.Altitude, Field.SunDirection)
        * CameraAirLight(Ray, SunCosine, Field) / max(1.0 - FullAirTransmittance, 1.0e-4);
    float4 Orders = float4(1.0, 0.5, 0.25, 0.125);
    float SunViewCosine = clamp(dot(Ray.Direction, Field.SunDirection), -1.0, 1.0);
    float4 Phase = lerp(HenyeyGreenstein(SunViewCosine, -0.28 * Orders), HenyeyGreenstein(SunViewCosine, 0.82 * Orders), 0.62);

    // Upstream frame-varying IGN decorrelates samples for the temporal resolve.
    float2 Pixel = float2(Id.xy) + 0.5;
    uint Frame = uint(ViewData[8].w) & 63u;
    float2 Jitter = float2(InterleavedGradientNoise(Pixel + 5.588238 * float(Frame)),
        InterleavedGradientNoise(Pixel.yx + float2(31.0, 77.0) + 5.588238 * float((Frame + 29u) & 63u)));
    bool HighFirst = High && (!Low || HighSegment.x < LowSegment.x);
    float3 Scattering = 0.0;
    float Transmittance = 1.0;
    float DepthMoment = 0.0;
    [loop]
    for (uint Segment = 0; Segment < 2 && Transmittance > 0.01; ++Segment)
    {
        bool Cirrus = (Segment == 0) == HighFirst;
        if (Cirrus ? High : Low)
            MarchSegment(Ray, Cirrus ? HighSegment : LowSegment, Cirrus, Field, Jitter,
                AirRadiance, Ambient, Phase, Scattering, Transmittance, DepthMoment);
    }
    CloudRaw[Id.xy] = float4(Scattering, Transmittance);
    // The extinction-weighted distance represents the cloud for reprojection.
    float Opacity = 1.0 - Transmittance;
    CloudDepth[Id.xy] = Opacity > 1.0e-4 ? DepthMoment / Opacity : 0.0;
}
