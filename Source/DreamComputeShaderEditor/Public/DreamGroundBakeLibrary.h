#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "DreamGroundBakeLibrary.generated.h"

class ADreamGround;
class UStaticMesh;

UCLASS()
class DREAMCOMPUTESHADEREDITOR_API UDreamGroundBakeLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()

public:
    /** Saves a standalone Static Mesh at a new long package path, for example /Game/Dream/Bakes/SM_Hill. */
    UFUNCTION(BlueprintCallable, Category="Dream Ground")
    static UStaticMesh* BakeGround(ADreamGround* Ground, const FString& AssetPath);
};
