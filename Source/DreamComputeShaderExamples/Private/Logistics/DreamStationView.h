#pragma once
#include "UObject/WeakObjectPtr.h"

#include "CoreMinimal.h"

class AActor;
class UProceduralMeshComponent;
class UMaterialInstanceDynamic;

// A disposable projection of one logical station. The owner retains the registered
// components. None of the quantities needed for gameplay live here.
class FDreamStationView
{
public:
    void Build(AActor* Owner, FVector Anchor);
    void Update(double FillFraction, uint32 BeltMask, uint32 EmptyCount, uint32 FullCount, bool bPowered, double Clock);
    void Release();

private:
    using FWeakMesh = TWeakObjectPtr<UProceduralMeshComponent>;
    TArray<FWeakMesh> Parts;
    FWeakMesh Liquid, Running, Stopped;
    FWeakMesh Belt[8], Inputs[8], Outputs[8];
    TWeakObjectPtr<UMaterialInstanceDynamic> Sides, Surface;
    FVector Origin = FVector::ZeroVector;
    uint32 LastMask = 0;
    double AdvanceAt = -1.;
};
