#pragma once

#include "CoreMinimal.h"

class FDreamPipelineGPU;

// Fixed-point gameplay state. No world, component, render target or camera lifetime here.
namespace DreamLogistics
{
constexpr int32 MaxSites=65536;
constexpr int32 CircuitWidth=32;
constexpr uint32 CapacityL=3000;
constexpr uint32 DoseL=20;
constexpr uint32 BinCapacity=8;
constexpr double Quantum=0.25;

struct FSite
{
    uint32 Water, Empty, Belt, Full;
    uint32 Drawn, Blanks, Shipped, Powered;
};
struct FRoute
{
    uint32 Next, Previous, PumpLiters, Phase;
};
struct FOrder
{
    uint32 Pump, Advance, Fill, Ship;
    bool Any() const { return (Pump|Advance|Fill|Ship)!=0; }
};
static_assert(sizeof(FSite)==32 && sizeof(FRoute)==16 && sizeof(FOrder)==16);

struct FBalance
{
    int64 Liters=0, Cans=0;
    uint64 Collected=0, PowerTicks=0;
};

class FNetwork
{
public:
    void Reset(int32 Sites);
    void Step();
    // Global test controls. Power is an instantaneous slot budget per circuit,
    // not storable energy. Collection is an external customer taking full cans.
    uint32 Slots=24;
    uint32 CutCircuit=MaxSites; // sentinel beyond the last circuit
    bool bCollect=true;
    bool bPump=true;
    uint32 Tick() const { return Phase; }
    int32 Num() const { return Stock.Num(); }
    const FSite& Read(int32 Index) const { return Stock[Index]; }
    const FRoute& Link(int32 Index) const { return Routes[Index]; }
    bool IsPowered(int32 Index) const { return Orders[Index].Any(); }
    FBalance Balance() const;
    uint64 Checksum() const;
    bool InitGPU(FDreamPipelineGPU& GPU,FString& Error) const;
    bool StepGPU(FDreamPipelineGPU& GPU,FString& Error) const;
    // Explicit test fence. Never call this in the steady-state update.
    bool MatchesGPU(FDreamPipelineGPU& GPU,FString& Error) const;
private:
    uint32 Phase=0;
    TArray<FSite> Stock;
    TArray<FRoute> Routes;
    TArray<FOrder> Orders;
};
}
