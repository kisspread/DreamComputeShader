#include "DreamFireProps.h"

#include "Math/RandomStream.h"
#include "ProceduralMeshComponent.h"

namespace DreamFireProps
{
struct FProfile
{
    double Radius;
    double Z;
    FLinearColor Color;
};

const FLinearColor Steel(.070f, .096f, .128f, 0);
const FLinearColor Shadow(.030f, .038f, .046f, 0);
const FLinearColor Edge(.205f, .228f, .235f, 0);
const FLinearColor Oxide(.147f, .052f, .020f, 0);
const FLinearColor Charcoal(.021f, .015f, .013f, 0);
const FLinearColor Ember(.14f, .043f, .008f, .92f);

FLinearColor Weather(const FVector& P, FLinearColor Color)
{
    const float Grain = FMath::PerlinNoise3D(P * .91);
    const float Streak = FMath::PerlinNoise3D(P * FVector(.39, .39, .037));
    const float Soot = FMath::PerlinNoise3D(P * .089);
    const float Heat = Color.A;
    if (Heat <= 0.f)
    {
        const float Patina = FMath::Clamp(1.7f * Soot + .45f * Grain + .5f * Streak - .39f, 0.f, .85f);
        Color = FMath::Lerp(Color, Oxide, Patina);
    }
    Color *= FMath::Clamp(1.f + .43f * Grain + .35f * Streak + .19f * Soot, .4f, 1.6f);
    Color.A = Heat * FMath::Clamp(.9f + .92f * Grain + .72f * Soot, .22f, 1.15f);
    return Color;
}

struct FBuilder
{
    FProcMeshSection Section;

    uint32 Vertex(const FVector& P, const FVector& Normal, const FVector& Tangent,
                  const FLinearColor& Color, const FVector2D& UV)
    {
        const uint32 Index = Section.ProcVertexBuffer.AddDefaulted();
        auto& V = Section.ProcVertexBuffer[Index];
        V.Position = P;
        V.Normal = Normal;
        V.Tangent = FProcMeshTangent(Tangent, false);
        V.Color = Color.ToFColor(false);
        V.UV0 = UV;
        Section.SectionLocalBox += P;
        return Index;
    }

    // Profiles run up the outside then down the inside. A closed profile has
    // a duplicated last point for UVs, but the same normal on both seam rows.
    void Turn(const TArray<FProfile>& Rows, int32 Sides, bool bWeather, bool bClosed = false,
              const FVector& Centre = FVector::ZeroVector, const FQuat& Rotation = FQuat::Identity)
    {
        const int32 Last = Rows.Num() - 1;
        const uint32 Stride = Sides + 1;
        for (int32 Row = 0; Row <= Last; ++Row)
        {
            const FProfile& R = Rows[Row];
            const FProfile& Prev = Rows[Row ? Row - 1 : (bClosed ? Last - 1 : 0)];
            const FProfile& Next = Rows[Row < Last ? Row + 1 : (bClosed ? 1 : Last)];
            const FVector2D Before(R.Radius - Prev.Radius, R.Z - Prev.Z);
            const FVector2D After(Next.Radius - R.Radius, Next.Z - R.Z);
            const FVector2D Slope = (Before.GetSafeNormal() + After.GetSafeNormal()).GetSafeNormal();
            for (int32 Side = 0; Side <= Sides; ++Side)
            {
                const double A = UE_DOUBLE_TWO_PI * (Side % Sides) / Sides;
                const FVector Axis(FMath::Cos(A), FMath::Sin(A), 0);
                const FVector P = Centre + Rotation.RotateVector(Axis * R.Radius + FVector::UpVector * R.Z);
                const FVector N = Rotation.RotateVector(Axis * Slope.Y - FVector::UpVector * Slope.X);
                const FVector T = Rotation.RotateVector(FVector(-Axis.Y, Axis.X, 0));
                const uint32 I = Vertex(P, N, T, bWeather ? Weather(P, R.Color) : R.Color,
                                        FVector2D(double(Side) / Sides, double(Row) / Last));
                if (!Row || !Side) continue;
                // Unreal uses clockwise fronts. Skip the collapsed triangle at a pole.
                const uint32 L = I - Stride - 1;
                if (Prev.Radius > 0) Section.ProcIndexBuffer.Append({L, I - 1, L + 1});
                if (R.Radius > 0) Section.ProcIndexBuffer.Append({L + 1, I - 1, I});
            }
        }
    }

    void Drum()
    {
        TArray<FProfile> Rows = {
            {0, -85.4, Shadow}, {25.93, -85.4, Shadow}, {26.41, -85.92, Oxide},
            {27.18, -86, Shadow}, {27.75, -85.75, Steel}, {27.97, -85.17, Edge},
            {27.97, -84.38, Steel}, {27.68, -84.08, Oxide}, {26.88, -83.90, Shadow}
        };
        auto ShellTo = [&Rows](double End)
        {
            for (double Z = Rows.Last().Z + 1.35; Z < End - .4; Z += 1.35)
            {
                // Broad, lightly crowned steel panels with a heat-stained shoulder.
                const float Scorch = float(FMath::SmoothStep(-14., -2., Z));
                Rows.Add({26.8, Z, FMath::Lerp(Steel, Shadow, Scorch)});
            }
            Rows.Add({26.8, End, Shadow});
        };
        for (double Z : {-57., -28.})
        {
            ShellTo(Z - 2.06);
            Rows.Append({
                {26.87, Z - 1.57, Shadow}, {27.37, Z - 1.13, Steel}, {27.82, Z - .87, Steel},
                {28, Z - .43, Edge}, {28, Z + .42, Steel}, {27.81, Z + .86, Edge},
                {27.29, Z + 1.16, Steel}, {26.89, Z + 1.51, Shadow}, {26.8, Z + 2., Steel}
            });
        }
        ShellTo(-2.42);
        // The rolled mouth folds over the wall. The opening stays clear down
        // to the fuel bed, with increasing incandescence toward the coals.
        Rows.Append({
            {26.89, -2.01, Shadow}, {27.57, -1.81, Oxide}, {27.93, -1.47, Steel},
            {28, -.97, Edge}, {27.87, -.41, Edge}, {27.49, -.09, Steel}, {27, 0, Edge},
            {26.46, -.11, Steel}, {26.10, -.45, Shadow}, {25.99, -.91, Charcoal},
            {26.14, -1.61, FLinearColor(.061f, .027f, .011f, .022f)},
            {26.3, -3.07, FLinearColor(.081f, .033f, .009f, .065f)},
            {26.3, -5.30, FLinearColor(.093f, .037f, .009f, .17f)},
            {26.3, -7.28, FLinearColor(.102f, .038f, .010f, .33f)},
            {26.27, -9.52, FLinearColor(.11f, .04f, .012f, .53f)},
            {24, -9.6, Ember}, {21, -9.16, Ember}, {17, -8.60, Ember},
            {13, -8.38, Ember}, {9, -8.25, Ember}, {5, -8.2, Ember}, {0, -8.19, Ember}
        });
        Turn(Rows, 128, true);

        // Shallow punched edges shade the glints at the bottom of the drum.
        const TArray<FProfile> Vent = {
            {.94, -.06, Steel}, {.78, .14, Oxide}, {.61, .19, Shadow},
            {.48, .13, Charcoal}, {.39, .05, Ember}, {0, .05, Ember}
        };
        for (int32 I = 0; I < 12; ++I)
        {
            const double A = UE_DOUBLE_TWO_PI * I / 12 + .12;
            const FVector N(FMath::Cos(A), FMath::Sin(A), 0);
            Turn(Vent, 16, false, false, N * 26.8 - FVector::UpVector * 76.5,
                 FQuat::FindBetweenNormals(FVector::UpVector, N));
        }
    }

    void Facet(const FVector& A, const FVector& B, const FVector& C,
               const FLinearColor& Ca, const FLinearColor& Cb, const FLinearColor& Cc)
    {
        const FVector N = (C - A).Cross(B - A).GetSafeNormal();
        const FVector T = (B - A).GetSafeNormal();
        const uint32 I = Vertex(A, N, T, Ca, {0, 0});
        Vertex(B, N, T, Cb, {1, 0});
        Vertex(C, N, T, Cc, {0, 1});
        Section.ProcIndexBuffer.Append({I, I + 1, I + 2});
    }

    void FuelBed()
    {
        // Offset hexagonal packing. Dark crusts stand above hotter fractured
        // sides, leaving narrow gaps where the incandescent base shows through.
        FRandomStream Random(721);
        for (int32 Row = -5; Row <= 5; ++Row)
        for (int32 Col = -5; Col <= 5; ++Col)
        {
            const double X = (Col + .5 * (Row & 1)) * 5.3 + Random.FRandRange(-.65, .65);
            const double Y = Row * 4.6 + Random.FRandRange(-.65, .65);
            const double R = FMath::Sqrt(X * X + Y * Y);
            if (R > 23.6) continue;
            const double Base = -8.35 - R * R * .0027;
            const FVector Centre(X, Y, Base);
            const double Radius = FMath::Min(Random.FRandRange(2.55, 3.55), 25.9 - R);
            const double Height = Random.FRandRange(1.63, 4.2);
            const double Start = Random.FRandRange(0., UE_DOUBLE_TWO_PI);
            const FVector Crown = Centre + FVector(.31, -.24, Height);
            FLinearColor Ash = Charcoal * float(Random.FRandRange(.85, 2.05));
            if (Random.FRand() < .15f) Ash.A = .09f;
            FVector Lower[6], Upper[6];
            for (int32 I = 0; I < 6; ++I)
            {
                const double A = Start + UE_DOUBLE_TWO_PI * I / 6 + Random.FRandRange(-.19, .19);
                const FVector D = FVector(FMath::Cos(A), FMath::Sin(A), 0) * Radius * Random.FRandRange(.78, 1.);
                Lower[I] = Centre + D - FVector::UpVector;
                Upper[I] = Centre + D * .83 + FVector::UpVector * Height * Random.FRandRange(.36, .90);
            }
            for (int32 I = 0; I < 6; ++I)
            {
                const int32 J = (I + 1) % 6;
                FLinearColor Crust = Ash;
                Crust.A += Random.FRand() < .18f ? .32f : .017f;
                Facet(Lower[I], Upper[I], Lower[J], Ember, Crust, Ember);
                Facet(Lower[J], Upper[I], Upper[J], Ember, Crust, Ash);
                Facet(Crown, Upper[J], Upper[I], Ash, Ash, Crust);
            }
        }
    }

    void Submit(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface)
    {
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetProcMeshSection(0, Section);
        Mesh->SetMaterial(0, Surface);
    }
};
}

void BuildDreamBarrel(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface)
{
    if (!Mesh) return;
    DreamFireProps::FBuilder Drum;
    Drum.Drum();
    Drum.FuelBed();
    Drum.Submit(Mesh, Surface);
}

void BuildDreamRing(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface)
{
    if (!Mesh) return;
    DreamFireProps::FBuilder Ring;
    TArray<DreamFireProps::FProfile> Tube;
    constexpr int32 TubeSteps = 40;
    for (int32 Row = 0; Row <= TubeSteps; ++Row)
    {
        const double A = UE_DOUBLE_TWO_PI * (Row % TubeSteps) / TubeSteps;
        Tube.Add({27 + 7.5 * FMath::Cos(A), 7.5 * FMath::Sin(A), FLinearColor(.64f, .73f, .83f, 0)});
    }
    Ring.Turn(Tube, 128, false, true);
    Ring.Submit(Mesh, Surface);
}
