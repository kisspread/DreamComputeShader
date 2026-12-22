#pragma once

class UMaterialInterface;
class UProceduralMeshComponent;

// Local origin is the drum mouth or ring centre. Both normals face +Z.
// The RGB vertex channels are linear reflectance and alpha controls incandescence.
void BuildDreamBarrel(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface);
void BuildDreamRing(UProceduralMeshComponent* Mesh, UMaterialInterface* Surface);
