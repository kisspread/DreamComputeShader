#pragma once
#include "Math/RandomStream.h"

#include "DreamCisternModel.h"
class UProceduralMeshComponent;
class UMaterialInterface;

namespace DreamCistern
{
void BuildTankLiquid(UProceduralMeshComponent* Mesh,UMaterialInterface* Body,UMaterialInterface* Top);
void BuildCisternDisc(UProceduralMeshComponent* Mesh,UMaterialInterface* Mat);
void BuildFloorSheet(UProceduralMeshComponent* Mesh,UMaterialInterface* Mat);

struct FDynamicWaterMesh
{
    TArray<FVector> Vertices,Normals;
    TArray<FVector2D> UV;
    TArray<int32> Indices;
    void Quad(int32 A,int32 B,int32 C,int32 D);
    void Apply(UProceduralMeshComponent* Mesh,int32 Section=0);
};

struct FSpritz
{
    FVector P, V;
    double Size, Life;
};

// All streams in a zone share one mesh. Spray has a strict, separate decoration budget.
class FWaterEffects
{
    FRandomStream Random {22554};
    TArray<FSpritz> Spray;
    TArray<const FParcel*> Paths[Lanes];
    FDynamicWaterMesh Tubes,Drops;
    int32 NumTanks=0;
    bool bHadWater=false;
public:
    void Setup(UProceduralMeshComponent* Mesh,UMaterialInterface* Jet,UMaterialInterface* Drop,int32 N);
    void Clear(){ Spray.Reset(); }
    void Advance(const FModel& Model);
    void Render(UProceduralMeshComponent* Mesh,const FModel& Model);
};
}
