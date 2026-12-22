#pragma once
#include "DreamCisternWater.h"
#include "DreamPipelineGPU.h"

struct FCisternTankParts
{
    UProceduralMeshComponent* Water;
    UProceduralMeshComponent* Wheel;
};
struct FCisternRuntime
{
    DreamCistern::FModel Model;
    DreamCistern::FWaterEffects Effects;
    TArray<FCisternTankParts> Tanks;
    UProceduralMeshComponent* Pots[DreamCistern::VesselCount]{};
    UProceduralMeshComponent* Surfaces[DreamCistern::VesselCount]{};
    UProceduralMeshComponent* Ground=nullptr;
    UProceduralMeshComponent* Jet=nullptr;
    FDreamPipelineGPU Pipeline;
    TArray<FVector4f> Snapshot;
    double Accumulator=0;
    double Cooldown=0;
    double DroppedSeconds=0;
    int32 Frame=0;
    bool bLogged=false,bPerf=false,bReady=false,bSleeping=true;
    double FloorCache=0;
    int32 Updates=0;
    double SolverMS=0;
    TArray<double> Timings;
    // Collect only while a nearby consumer polls. Bounded to twelve substeps.
    TArray<DreamCistern::FImpact> SoundHits;
    int32 SoundSteps=0;
    double ListenUntil=0, DrainLitres=0;
};
