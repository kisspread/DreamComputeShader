#include "DreamGroundBakeLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "DreamGround.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogDreamGroundBake, Log, All);

namespace
{
    void MakeDescription(const ADreamGround& Ground, FMeshDescription& Description)
    {
        const int32 Size = Ground.GridSize;
        const float Spacing = Ground.CellSize;
        const TArray<FVector2f>& Cells = Ground.GetCommittedCells();
        FStaticMeshAttributes Attributes(Description);
        Attributes.Register();
        auto Positions = Attributes.GetVertexPositions();
        auto Normals = Attributes.GetVertexInstanceNormals();
        auto Tangents = Attributes.GetVertexInstanceTangents();
        auto Signs = Attributes.GetVertexInstanceBinormalSigns();
        auto UVs = Attributes.GetVertexInstanceUVs();
        auto Colors = Attributes.GetVertexInstanceColors();
        UVs.SetNumChannels(1);
        Description.ReserveNewVertices(Cells.Num());
        Description.ReserveNewVertexInstances(Cells.Num());
        Description.ReserveNewTriangles(2 * (Size - 1) * (Size - 1));
        TArray<FVertexInstanceID> Corners;
        Corners.Reserve(Cells.Num());
        const float Center = 0.5f * (Size - 1);

        for (int32 Y = 0; Y < Size; ++Y)
        {
            for (int32 X = 0; X < Size; ++X)
            {
                const int32 Left = FMath::Max(0, X - 1), Right = FMath::Min(Size - 1, X + 1);
                const int32 Down = FMath::Max(0, Y - 1), Up = FMath::Min(Size - 1, Y + 1);
                const float Dx = (Cells[Y * Size + Right].X - Cells[Y * Size + Left].X) / ((Right - Left) * Spacing);
                const float Dy = (Cells[Up * Size + X].X - Cells[Down * Size + X].X) / ((Up - Down) * Spacing);
                const FVector2f Cell = Cells[Y * Size + X];
                const FVertexID Vertex = Description.CreateVertex();
                Positions[Vertex] = FVector3f((X - Center) * Spacing, (Y - Center) * Spacing, Cell.X);
                const FVertexInstanceID Corner = Description.CreateVertexInstance(Vertex);
                Normals[Corner] = FVector3f(-Dx, -Dy, 1.f).GetSafeNormal();
                Tangents[Corner] = FVector3f(1.f, 0.f, Dx).GetSafeNormal();
                Signs[Corner] = 1.f;
                UVs.Set(Corner, 0, FVector2f((X + 0.5f) / Size, (Y + 0.5f) / Size));
                Colors[Corner] = FVector4f(FMath::Clamp(Cell.Y, 0.f, 1.f), 0.f, 0.f, 1.f);
                Corners.Add(Corner);
            }
        }

        const FPolygonGroupID Section = Description.CreatePolygonGroup();
        Attributes.GetPolygonGroupMaterialSlotNames()[Section] = TEXT("Ground");
        for (int32 Y = 0; Y < Size - 1; ++Y)
        {
            for (int32 X = 0; X < Size - 1; ++X)
            {
                const int32 A = Y * Size + X, B = A + 1, C = A + Size, D = C + 1;
                const FVertexInstanceID First[] = { Corners[A], Corners[C], Corners[B] };
                const FVertexInstanceID Second[] = { Corners[B], Corners[C], Corners[D] };
                Description.CreateTriangle(Section, MakeArrayView(First));
                Description.CreateTriangle(Section, MakeArrayView(Second));
            }
        }
    }
}

UStaticMesh* UDreamGroundBakeLibrary::BakeGround(ADreamGround* Ground, const FString& AssetPath)
{
    if (!IsValid(Ground) || Ground->IsBusy() || Ground->GridSize < 2 || Ground->CellSize <= 0.f ||
        int64(Ground->GridSize) * Ground->GridSize != Ground->GetCommittedCells().Num())
    {
        UE_LOG(LogDreamGroundBake, Warning, TEXT("Bake requires a valid committed ground."));
        return nullptr;
    }
    if (!AssetPath.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(AssetPath) ||
        FPackageName::DoesPackageExist(AssetPath) || FindPackage(nullptr, *AssetPath))
    {
        UE_LOG(LogDreamGroundBake, Warning, TEXT("Choose an unused /Game package path for bake: %s"), *AssetPath);
        return nullptr;
    }
    UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Dream/M_DreamGroundBaked.M_DreamGroundBaked"), nullptr, LOAD_NoWarn);
    if (!Material)
    {
        Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/DreamComputeShader/Materials/M_DreamGroundBaked.M_DreamGroundBaked"));
    }
    if (!Material)
    {
        UE_LOG(LogDreamGroundBake, Error, TEXT("The baked ground material is unavailable."));
        return nullptr;
    }
    FMeshDescription Description;
    MakeDescription(*Ground, Description);
    const FString Filename = FPackageName::LongPackageNameToFilename(AssetPath, FPackageName::GetAssetPackageExtension());
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true)) return nullptr;
    UPackage* Package = CreatePackage(*AssetPath);
    UStaticMesh* Mesh = NewObject<UStaticMesh>(Package, *FPackageName::GetLongPackageAssetName(AssetPath), RF_Public | RF_Standalone | RF_Transactional);
    Mesh->GetStaticMaterials().Emplace(Material, TEXT("Ground"), TEXT("Ground"));
    Mesh->SetNumSourceModels(1);
    FMeshBuildSettings& Build = Mesh->GetSourceModel(0).BuildSettings;
    Build.bRecomputeNormals = false;
    Build.bRecomputeTangents = false;
    Build.bGenerateLightmapUVs = false;
    UStaticMesh::FBuildMeshDescriptionsParams Params;
    Params.bUseHashAsGuid = true;
    Params.bFastBuild = false;
    if (!Mesh->BuildFromMeshDescriptions({ &Description }, Params))
    {
        Mesh->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        return nullptr;
    }
    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
    if (!UPackage::SavePackage(Package, Mesh, *Filename, SaveArgs))
    {
        Mesh->ClearFlags(RF_Public | RF_Standalone);
        Package->SetDirtyFlag(false);
        UE_LOG(LogDreamGroundBake, Error, TEXT("Could not write mesh package %s"), *Filename);
        return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Mesh);
    UE_LOG(LogDreamGroundBake, Display, TEXT("Baked %s (%d vertices)"), *Mesh->GetPathName(), Description.Vertices().Num());
    return Mesh;
}
