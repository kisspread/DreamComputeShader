#pragma once
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ReachWaterMeshLibrary.generated.h"

class ADreamWatershed;
class UStaticMesh;
class UStaticMeshComponent;

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API UReachWaterMeshLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    /** Editor bake: an editable LOD0 static mesh, in river-local coordinates, with flow vertex colours. */
    UFUNCTION(BlueprintCallable, Category="Watershed|Water Mesh")
    static UStaticMesh* BakeWaterMesh(ADreamWatershed* River, const FString& AssetPath);

    /** Editor import: rasterize the highest supplied water surface at each cell and replace the water field. */
    UFUNCTION(BlueprintCallable, Category="Watershed|Water Mesh")
    static bool ApplyWaterMeshes(ADreamWatershed* River, const TArray<UStaticMeshComponent*>& Sources);
};
