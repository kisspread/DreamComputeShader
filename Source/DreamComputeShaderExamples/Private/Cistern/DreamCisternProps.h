#pragma once
#include "CoreTypes.h"

class UProceduralMeshComponent;
class UMaterialInterface;

// Tank and tray origins are on the floor. The wheel rotates about its local +Y
// and must be placed at (88,22,64) in tank space by the caller.
void BuildCisternTank(UProceduralMeshComponent* Body, UProceduralMeshComponent* Glass,
    UProceduralMeshComponent* Valve, UMaterialInterface* MetalMat, UMaterialInterface* GlassMat);

void BuildCisternVessel(UProceduralMeshComponent* Body, UMaterialInterface* MetalMat,
    double Radius, double Height, int32 Style);

void BuildCisternTray(UProceduralMeshComponent* Body, UMaterialInterface* MetalMat);

void BuildReclaimWorks(UProceduralMeshComponent* Works,UProceduralMeshComponent* Box,
    UProceduralMeshComponent* Impeller,UMaterialInterface* Metal);
