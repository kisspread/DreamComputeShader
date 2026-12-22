#include "DreamTorchProp.h"
#include "ProceduralMeshComponent.h"
#include <initializer_list>

namespace TorchFlowProp
{
// All distances in cm. Profiles run from the underside towards the crown.
struct FRing
{
    double Radius;
    double Z;
    FLinearColor Tint;
};

const FLinearColor Oak(0.102f, 0.049f, 0.024f, 0);
const FLinearColor Hide(0.073f, 0.025f, 0.015f, 0);
const FLinearColor Welt(0.205f, 0.071f, 0.029f, 0);
const FLinearColor Iron(0.050f, 0.047f, 0.043f, 0);
const FLinearColor Bronze(0.196f, 0.111f, 0.054f, 0);
const FLinearColor Brass(0.474f, 0.284f, 0.100f, 0);
const FLinearColor Char(0.031f, 0.019f, 0.014f, 0.035f);
const FLinearColor Coal(0.094f, 0.036f, 0.016f, 0.48f);
const FLinearColor Hot(0.128f, 0.069f, 0.022f, 0.96f);

struct FLathe
{
    FProcMeshSection Section;

    // A second, radial axis lets the rivets use the same bevel and normal logic.
    void Turn(std::initializer_list<FRing> Rings, int32 Sides = 32,
              FVector Origin = FVector::ZeroVector, FQuat Rotation = FQuat::Identity,
              bool bWood = false)
    {
        const FRing* Profile = Rings.begin();
        const int32 Count = static_cast<int32>(Rings.size());
        const int32 Stride = Sides + 1;
        for (int32 Row = 0; Row < Count; ++Row)
        {
            const FRing& Ring = Profile[Row];
            const FRing& Prev = Profile[FMath::Max(Row - 1, 0)];
            const FRing& Next = Profile[FMath::Min(Row + 1, Count - 1)];
            const FVector2D Before(Ring.Radius - Prev.Radius, Ring.Z - Prev.Z);
            const FVector2D After(Next.Radius - Ring.Radius, Next.Z - Ring.Z);
            const FVector2D Slope = (Before.GetSafeNormal() + After.GetSafeNormal()).GetSafeNormal();
            for (int32 Side = 0; Side <= Sides; ++Side)
            {
                const double U = double(Side) / Sides;
                const double Theta = U * UE_DOUBLE_TWO_PI;
                const FVector Radial(FMath::Cos(Theta), FMath::Sin(Theta), 0);
                const FVector P = Origin + Rotation.RotateVector(Radial * Ring.Radius + FVector::UpVector * Ring.Z);
                const FVector N = Radial * Slope.Y - FVector::UpVector * Slope.X;
                const FVector Grain = bWood ? P * FVector(2.1, 2.1, 0.071) : P * 1.23;
                const float Noise = FMath::PerlinNoise3D(Grain);
                FLinearColor Color = Ring.Tint * (1.f + Noise * (bWood ? 0.85f : 0.41f));
                Color.A = Ring.Tint.A * FMath::Clamp(0.90f + 1.25f * Noise, 0.13f, 1.1f);

                const int32 Index = Section.ProcVertexBuffer.AddDefaulted();
                FProcMeshVertex& V = Section.ProcVertexBuffer[Index];
                V.Position = P;
                V.Normal = Rotation.RotateVector(N);
                V.Tangent = FProcMeshTangent(Rotation.RotateVector(FVector(-Radial.Y, Radial.X, 0)), false);
                V.Color = Color.ToFColor(false);
                V.UV0 = FVector2D(U, double(Row) / (Count - 1));
                Section.SectionLocalBox += P;

                if (Row > 0 && Side > 0)
                {
                    // Clockwise outside faces. Emit only the fan triangle at each pole.
                    const uint32 A = Index - Stride - 1;
                    const uint32 B = Index - 1;
                    if (Prev.Radius > 0) Section.ProcIndexBuffer.Append({A, B, A + 1});
                    if (Ring.Radius > 0) Section.ProcIndexBuffer.Append({A + 1, B, B + 1});
                }
            }
        }
    }

    void Trim(double R, double Z, double H)
    {
        Turn({{R - .28, Z - H, Bronze}, {R - .04, Z - H, Brass},
              {R, Z - .58 * H, Brass}, {R, Z + .58 * H, Brass},
              {R - .04, Z + H, Brass}, {R - .28, Z + H, Bronze}});
    }

    void Grip()
    {
        Turn({{0, -65, Iron}, {1.73, -65, Iron}, {1.96, -64.85, Bronze},
              {1.99, -64.65, Iron}, {1.99, -63.5, Iron}, {1.92, -63.38, Bronze},
              {1.78, -63.38, Bronze}});
        Trim(2.0, -63.63, .085);
        Turn({{1.88, -63.85, Oak}, {1.94, -61, Oak}, {1.95, -57, Oak},
              {1.98, -54, Oak}, {2.03, -50, Oak}, {2.11, -38, Oak},
              {2.18, -35, Oak}, {2.23, -32, Oak}, {2.28, -29, Oak},
              {2.32, -25, Oak}, {2.36, -21, Oak}, {2.4, -17.8, Oak}},
             48, FVector::ZeroVector, FQuat::Identity, true);
        for (int32 I = 0; I < 6; ++I)
        {
            const double Z = -52 + I * 2.55;
            const double R = 2.17 + I * .029;
            Turn({{R - .2, Z, Hide}, {R, Z + .035, Welt}, {R + .06, Z + .17, Welt},
                  {R + .04, Z + .33, Hide}, {R + .03, Z + 2.23, Hide},
                  {R, Z + 2.43, Welt}, {R - .2, Z + 2.5, Hide}}, 24);
        }
        Trim(2.18, -52.1, .13);
        Trim(2.34, -36.58, .14);
        Turn({{2.25, -19.94, Iron}, {2.65, -19.92, Bronze}, {2.82, -19.74, Iron},
              {2.83, -19.1, Iron}, {2.72, -18.93, Iron}, {2.72, -16.35, Iron},
              {2.97, -16, Bronze}, {3.03, -15.6, Iron}, {2.98, -14, Iron}});
        Trim(2.98, -19.5, .16);
        Trim(3.17, -15.77, .22);
    }

    void Brazier()
    {
        // Glowing fuel sits behind the three hammered hoops. Vary its temperature
        // through the cross-section so the dark metal partly shades the slots.
        Turn({{4.37, -11.2, Char}, {5.29, -9.5, Char}, {5.54, -9.22, Coal},
              {5.62, -8.63, Coal}, {5.67, -8.21, Hot}, {5.68, -7.65, Coal},
              {5.69, -7.28, Char}, {5.72, -5.04, Coal}, {5.69, -4.67, Hot},
              {5.61, -3.90, Hot}, {5.43, -3.42, Coal}, {5.16, -2.83, Char},
              {4.73, -1.4, Coal}, {4.11, -.61, Hot}, {3.62, -.18, Hot},
              {3.2, .23, Coal}, {2.4, .62, Hot}, {1.6, .86, Hot}, {0, 1, Hot}}, 64);
        Turn({{2.77, -14.6, Iron}, {3.34, -14.5, Bronze}, {3.91, -13.68, Iron},
              {5.52, -12.28, Iron}, {6.03, -11.57, Bronze}, {6.13, -11.32, Iron},
              {6.13, -9.74, Iron}, {6.04, -9.52, Bronze}, {5.2, -9.44, Bronze}}, 48);
        Trim(6.22, -11.27, .11);
        Turn({{5.4, -7.5, Bronze}, {6.15, -7.48, Bronze}, {6.32, -7.29, Iron},
              {6.32, -5.1, Iron}, {6.19, -4.92, Bronze}, {5.39, -4.86, Bronze}}, 48);
        Turn({{5.08, -3.29, Iron}, {5.99, -3.26, Bronze}, {6.1, -3.02, Iron},
              {6.01, -2.53, Iron}, {5.26, -1.12, Iron}, {4.36, -.37, Bronze},
              {4.12, -.27, Brass}, {3.78, -.26, Bronze}, {3.66, -.72, Iron}}, 48);

        for (int32 I = 0; I < 6; ++I)
        {
            const double Angle = I * UE_DOUBLE_TWO_PI / 6.0 + .19;
            const FVector Axis(FMath::Cos(Angle), FMath::Sin(Angle), 0);
            const FQuat Facing = FQuat::FindBetweenNormals(FVector::UpVector, Axis);
            Turn({{.30, -10.4, Iron}, {.30, -2.68, Iron}}, 10, Axis * 5.72);
            for (const FVector2D Mount : {FVector2D(6.1, -10.47), FVector2D(6.3, -6.15), FVector2D(5.67, -2.05)})
            {
                Turn({{.34, -.29, Iron}, {.34, .03, Bronze}, {.26, .15, Brass}, {0, .20, Bronze}},
                     10, Axis * Mount.X + FVector::UpVector * Mount.Y, Facing);
            }
        }
    }
};
}

void BuildTorchProp(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface)
{
    if (!Mesh) return;
    TorchFlowProp::FLathe Torch;
    Torch.Grip();
    Torch.Brazier();
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetProcMeshSection(0, Torch.Section);
    Mesh->SetMaterial(0, Surface);
}
