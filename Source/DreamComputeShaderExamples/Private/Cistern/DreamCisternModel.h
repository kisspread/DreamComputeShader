#pragma once
#include "CoreMinimal.h"
#include "DreamFloodGrid.h"

namespace DreamCistern
{
constexpr double Gravity = 981.; // cm/s²
constexpr double Dt = 1.0/60.;
constexpr int32 VesselCount = 4;
constexpr int32 MaxTanks = 20;
constexpr int32 Weirs = 4;
constexpr int32 Lanes = MaxTanks + Weirs*VesselCount;

struct FTank
{
    FVector2D Center;
    double Yaw = 0;
    double Scale = 1;
    double Water = 0; // litres
    double Rate = 0;
    double ExitSpeed = 0;
    double Opening = 0;
    double MaxWater() const { return 130.*156.*148.*Scale*Scale*Scale/1000.; }
    double Surface() const { return 45.*Scale+1000.*Water/(130.*156.*Scale*Scale); }
    FVector2D Axis() const { return FVector2D(FMath::Cos(Yaw),FMath::Sin(Yaw)); }
    FVector Nozzle() const { return FVector(Center+Axis()*(112.*Scale),64.*Scale); }
    double Discharge(double TargetOpening, bool bMains, double& Added);
};

struct FVessel
{
    FVector2D Pos, Velocity = FVector2D::ZeroVector;
    double Radius, Height, MassKg;
    double Bottom = 0, Water = 0, Pending = 0, SpillRate = 0;
    double Bob = 0, Heading = 0, Agitation = 0;
    FVector2D Hit = FVector2D::ZeroVector;
    bool bFixed = false;
    double Capacity() const;
    double Level() const;
    double Draft() const;
};

struct FParcel
{
    FVector Point, Speed;
    double Liters, Radius, Age;
    int32 Lane;
    int32 Inside = INDEX_NONE;
};

struct FImpact
{
    FVector Point;
    FVector2D Horizontal;
    double Liters, Speed;
    int32 Lane;
    int32 Receiver=INDEX_NONE;
};

// CPU gameplay model. Only the presentation layer consumes packed float snapshots.
class FModel
{
public:
    TArray<FTank> Tanks;
    TArray<FParcel> Flight;
    TArray<FImpact> Impacts;
    FVessel Pots[VesselCount];
    FDreamFloodGrid Grid;
    double Initial = 0, Added = 0, Drained = 0, OverEdge = 0, Caught = 0, Spilled = 0;
    double Target = 0, Time = 0;
    int32 Held = INDEX_NONE;
    bool bMains = false, bDrain = false, bFloorActive = false;
    // When the tray is outside the detailed simulation radius only its
    // volume is integrated. Keep the frozen grid as the last spatial sample.
    bool bRemote=false;
    double Bulk=0;
    void ChangeResolution(bool Remote);
    void Reset(int32 Count=1, bool bBypass=false);
    void Step();
    void MovePot(int32 Index, FVector2D Point);
    double AirLiters() const;
    double Accounted() const;
    double Error() const { return Accounted() - Initial - Added; }
    static FVector2D WeirAxis(int32 Port);
private:
    void Land(FParcel Parcel);
    void VesselStep(int32 Index);
    void Bound(int32 Index);
};
}
