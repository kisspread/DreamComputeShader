#pragma once

#include "CoreMinimal.h"

/** Shared 6.4 x 4 m tray. World coordinates relative to its centre are cm.
 *  One face discharge is used by both cells. Water quantity is authoritative
 *  on the CPU so drains, vessels and floating bodies never wait for the GPU.
 */
class FDreamFloodGrid
{
public:
    static constexpr int32 Width = 128;
    static constexpr int32 Height = 80;
    static constexpr double CellCm = 5.0;

    FDreamFloodGrid() { Reset(); }
    void Reset();
    // Rasterize static footprints immediately after Reset(), before adding water.
    void SetSolidDisc(FVector2D Center, double Radius);
    void Add(FVector2D Point, double Liters, FVector2D Velocity, double Radius);
    double Take(FVector2D Point, double Liters, double Radius);
    // Remove and return only the litres over the rim in perimeter cells.
    double SpillEdges(double RimCm);
    void Step(double Dt);
    bool IsStill() const;
    double Volume() const;
    void RestoreVolume(double Litres);
    double Depth(FVector2D Point) const;
    FVector2D Velocity(FVector2D Point) const;
    // Row-major float4(depth cm, horizontal velocity cm/s, foam). Solid depth = -1.
    void Pack(TArray<FVector4f>& Dest) const;

private:
    static constexpr int32 Pitch = Width + 2;
    static constexpr int32 Count = Pitch * (Height + 2);
    static constexpr double LitersPerCm = CellCm * CellCm / 1000.0;
    struct FCell
    {
        double H;
        float East, North; // signed discharge in cm²/s across the two positive faces
    };
    TArray<FCell> Cells;
    TArray<float> Foam, NewFoam;
    FIntRect Active; // half-open interior bounds, in padded coordinates

    void KeepFraction(int32 I, double Fraction);
    void Advance(double Dt);
    FVector2D CellVelocity(int32 I) const;
    static FVector2D ToGrid(FVector2D P);
    static FIntRect Footprint(FVector2D GridPoint, double R);
    static int32 NearestIndex(FVector2D P);
};
