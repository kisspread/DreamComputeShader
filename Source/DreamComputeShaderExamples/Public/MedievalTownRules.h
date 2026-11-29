#pragma once

#include "CoreMinimal.h"
#include "MedievalTownRules.generated.h"

UENUM(BlueprintType)
enum class ETownBrush : uint8 { Road, Wall, Houses };

USTRUCT(BlueprintType)
struct DREAMCOMPUTESHADEREXAMPLES_API FTownStroke
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Town") ETownBrush Brush = ETownBrush::Road;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Town") TArray<FVector2D> Points;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Town", meta=(ClampMin="0", ClampMax="8")) int32 Windows = 3;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Town", meta=(ClampMin="0", ClampMax="240")) float FoundationHeight = 65;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Town") int32 Id = 0;
};

enum class ETownSiteKind : uint8
{
    None, House, Pillar, Landing, Stairs, Wall, Road, Bridge, Pier, Tree, Grass, Lamp, Flowers
};

// GPU ABI. Centre XY and base Z, kind; dimensions and yaw; type-specific data; stable seed and stroke ID.
struct FTownSite
{
    FVector4f A, B, C, D;
};
static_assert(sizeof(FTownSite) == 64);

struct FTownRoadNetwork
{
    TArray<FVector2D> Nodes;
    TArray<double> Heights; // walkable road/deck top at each node, not the riverbed height
    TArray<FIntPoint> Edges;
};

namespace MedievalTown
{
    constexpr double HalfExtent = 4200.0;
    constexpr double WaterLevel = 0.0;
    DREAMCOMPUTESHADEREXAMPLES_API double RiverX(double Y);
    DREAMCOMPUTESHADEREXAMPLES_API double RiverHalfWidth(double Y);
    DREAMCOMPUTESHADEREXAMPLES_API bool IsWater(FVector2D XY);
    DREAMCOMPUTESHADEREXAMPLES_API double GroundZ(double X, double Y);
    DREAMCOMPUTESHADEREXAMPLES_API bool IsForest(FVector2D XY);
    DREAMCOMPUTESHADEREXAMPLES_API TArray<FTownStroke> DemoStrokes();
    // Optional graph shares road ends and explicit crossing nodes, excluding unsupported wet spans.
    DREAMCOMPUTESHADEREXAMPLES_API void Build(const TArray<FTownStroke>& Strokes, TArray<FTownSite>& Sites, FTownRoadNetwork* Network = nullptr);
}
