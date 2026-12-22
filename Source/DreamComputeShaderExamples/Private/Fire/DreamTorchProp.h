#pragma once

class UMaterialInterface;
class UProceduralMeshComponent;

// The glowing crown is at the local origin. Vertex alpha drives ember emission.
void BuildTorchProp(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface);
