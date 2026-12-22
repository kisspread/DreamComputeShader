#include "ReachWaterMeshLibrary.h"
#include "DreamWatershed.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace ReachImport
{
const FName EncodedSlot(TEXT("ReachFlowV1"));
constexpr float EdgeDepth=.05f;
constexpr float VelocityUnit=400.f/127.f;

FColor Pack(FVector4 V)
{
    auto Axis=[](double U){return uint8(FMath::Clamp(128+FMath::RoundToInt(U/VelocityUnit),1,255));};
    auto Mask=[](double U){return uint8(FMath::RoundToInt(255.*FMath::Clamp(U,0.,1.)));};
    return FColor(Axis(V.X),Axis(V.Y),Mask(V.Z),Mask(V.W));
}
FVector4 Unpack(FColor C)
{
    return FVector4((int(C.R)-128)*VelocityUnit,(int(C.G)-128)*VelocityUnit,C.B/255.,C.A/255.);
}

struct FFieldVertex
{
    FVector P;
    FVector4 Channels;
};

bool MakeSurface(ADreamWatershed& River,FMeshDescription& Desc)
{
    if (!River.DisplacementMap) return false;
    const int W=River.DisplacementMap->SizeX, H=River.DisplacementMap->SizeY;
    const auto Water=River.InspectFloats(TEXT("Water")), Memory=River.InspectFloats(TEXT("Memory"));
    const auto Bed=River.InspectFloats(TEXT("Bed"));
    if (W<2 || H<2 || Water.Num()!=4*W*H || Memory.Num()!=Water.Num() || Bed.Num()!=W*H) return false;
    FStaticMeshAttributes At(Desc);
    At.Register();
    auto Pos=At.GetVertexPositions();
    auto Norm=At.GetVertexInstanceNormals(); auto Tangent=At.GetVertexInstanceTangents();
    auto Sign=At.GetVertexInstanceBinormalSigns(); auto Color=At.GetVertexInstanceColors();
    auto UV=At.GetVertexInstanceUVs(); UV.SetNumChannels(1);
    const FPolygonGroupID Group=Desc.CreatePolygonGroup();
    At.GetPolygonGroupMaterialSlotNames()[Group]=EncodedSlot;

    TArray<FFieldVertex> Points;
    Points.SetNumUninitialized(W*H);
    for (int I=0;I<Points.Num();++I)
    {
        const float Depth=Water[4*I];
        const double Factor=Depth>0 ? 1./Depth : 0.;
        Points[I]={FVector((I%W-(W-1)*.5)*River.CellSize,(I/W-(H-1)*.5)*River.CellSize,Bed[I]+Depth),
            FVector4(Water[4*I+1]*Factor,Water[4*I+2]*Factor,Memory[4*I],Water[4*I+3])};
    }
    TMap<uint64,FVertexInstanceID> Shared;
    // A wet point is its own key; a shoreline crossing is shared by the triangles on that edge.
    auto Vertex=[&](int A,int B)
    {
        if (A>B) Swap(A,B);
        const uint64 Key=(uint64(uint32(A))<<32)|uint32(B);
        if (auto* Existing=Shared.Find(Key)) return *Existing;
        const double T=A==B ? 0. : (EdgeDepth-Water[4*A])/(Water[4*B]-Water[4*A]);
        const FVector P=FMath::Lerp(Points[A].P,Points[B].P,T);
        const FVector4 Values=FMath::Lerp(Points[A].Channels,Points[B].Channels,T);
        const FVertexID V=Desc.CreateVertex(); Pos[V]=FVector3f(P);
        const FVertexInstanceID Instance=Desc.CreateVertexInstance(V);
        const FLinearColor C(Pack(Values));
        Color[Instance]=FVector4f(C.R,C.G,C.B,C.A);
        Norm[Instance]=FVector3f(0,0,1); Tangent[Instance]=FVector3f(1,0,0); Sign[Instance]=1.f;
        UV.Set(Instance,0,FVector2f(float(P.X/(River.CellSize*W)+.5),float(P.Y/(River.CellSize*H)+.5)));
        Shared.Add(Key,Instance);
        return Instance;
    };
    auto Clip=[&](int A,int B,int C)
    {
        const int Triangle[]={A,B,C};
        TArray<FVertexInstanceID,TInlineAllocator<4>> Polygon;
        for (int J=0;J<3;++J)
        {
            int Cur=Triangle[J], Next=Triangle[(J+1)%3];
            bool Wet=Water[4*Cur]>EdgeDepth, WetNext=Water[4*Next]>EdgeDepth;
            if (Wet) Polygon.Add(Vertex(Cur,Cur));
            if (Wet!=WetNext) Polygon.Add(Vertex(Cur,Next));
        }
        for (int J=1;J+1<Polygon.Num();++J)
        {
            const FVertexInstanceID V[]={Polygon[0],Polygon[J],Polygon[J+1]};
            Desc.CreateTriangle(Group,MakeArrayView(V));
        }
    };
    for (int Y=0;Y+1<H;++Y) for (int X=0;X+1<W;++X)
    {
        const int A=Y*W+X,B=A+1,C=A+W,D=C+1;
        Clip(A,C,B); Clip(B,C,D);
    }
    return Desc.Triangles().Num()>0;
}

struct FRaster
{
    ADreamWatershed& River;
    int W,H;
    TArray<float> Bed,Top,Water,Memory;
    explicit FRaster(ADreamWatershed& R):River(R),W(R.DisplacementMap->SizeX),H(R.DisplacementMap->SizeY)
    {
        Bed=R.InspectFloats(TEXT("Bed"));
        Top.Init(-FLT_MAX,W*H); Water.SetNumZeroed(W*H*4); Memory.SetNumZeroed(W*H*4);
    }
    void Triangle(const FFieldVertex& A,const FFieldVertex& B,const FFieldVertex& C)
    {
        const FVector2D P(A.P), Q(B.P), R(C.P), U=Q-P,V=R-P;
        const double Det=FVector2D::CrossProduct(U,V);
        if (!FMath::IsFinite(Det) || FMath::Abs(Det)<1.e-8) return;
        const FVector2D Origin(-(W-1)*.5*River.CellSize,-(H-1)*.5*River.CellSize);
        const FVector2D Lo=(FVector2D(FMath::Min3(P.X,Q.X,R.X),FMath::Min3(P.Y,Q.Y,R.Y))-Origin)/River.CellSize;
        const FVector2D Hi=(FVector2D(FMath::Max3(P.X,Q.X,R.X),FMath::Max3(P.Y,Q.Y,R.Y))-Origin)/River.CellSize;
        const int X0=FMath::CeilToInt(FMath::Clamp(Lo.X-1.e-5,0.,double(W)));
        const int Y0=FMath::CeilToInt(FMath::Clamp(Lo.Y-1.e-5,0.,double(H)));
        const int X1=FMath::FloorToInt(FMath::Clamp(Hi.X+1.e-5,-1.,double(W-1)));
        const int Y1=FMath::FloorToInt(FMath::Clamp(Hi.Y+1.e-5,-1.,double(H-1)));
        for (int Y=Y0;Y<=Y1;++Y) for (int X=X0;X<=X1;++X)
        {
            const FVector2D D=Origin+FVector2D(X,Y)*River.CellSize-P;
            const double BaryB=FVector2D::CrossProduct(D,V)/Det, BaryC=FVector2D::CrossProduct(U,D)/Det;
            const double BaryA=1.-BaryB-BaryC;
            if (FMath::Min3(BaryA,BaryB,BaryC)<-1.e-6) continue;
            const int I=X+W*Y; const float Z=float(BaryA*A.P.Z+BaryB*B.P.Z+BaryC*C.P.Z);
            const float Depth=Z-Bed[I];
            if (!(Z>Top[I] && Depth>.002f)) continue;
            Top[I]=Z;
            const FVector4 Payload=A.Channels*BaryA+B.Channels*BaryB+C.Channels*BaryC;
            Water[4*I]=Depth; Water[4*I+1]=Depth*Payload.X; Water[4*I+2]=Depth*Payload.Y;
            Water[4*I+3]=FMath::Clamp(float(Payload.W),0.f,1.f);
            Memory[4*I]=FMath::Clamp(float(Payload.Z),0.f,1.f);
        }
    }

    bool AddComponent(UStaticMeshComponent* Component)
    {
        if (!IsValid(Component) || !IsValid(Component->GetStaticMesh())) return false;
        UStaticMesh* Mesh=Component->GetStaticMesh();
        TArray<UStaticMesh*> ToFinish={Mesh};
        FStaticMeshCompilingManager::Get().FinishCompilation(ToFinish);
        const auto* Render=Mesh->GetRenderData();
        if (!Render || !Render->LODResources.Num()) return false;
        const auto& Lod=Render->LODResources[0];
        const auto& Positions=Lod.VertexBuffers.PositionVertexBuffer;
        if (!Positions.GetVertexData() || Lod.IndexBuffer.GetArrayView().Num()!=Lod.IndexBuffer.GetNumIndices()) return false;
        const auto Indices=Lod.IndexBuffer.GetArrayView();
        if (!Indices.Num()) return false;
        const FColorVertexBuffer* Colors=&Lod.VertexBuffers.ColorVertexBuffer;
        if (Component->LODData.Num() && Component->LODData[0].OverrideVertexColors)
            Colors=Component->LODData[0].OverrideVertexColors;
        const bool HasColor=Colors->GetNumVertices()==Positions.GetNumVertices() && Colors->GetVertexData();
        const FTransform& Src=Component->GetComponentTransform();
        const FTransform& Dst=River.GetActorTransform();
        for (const auto& Section:Lod.Sections)
        {
            const auto& Materials=Mesh->GetStaticMaterials();
            const bool Encoded=HasColor && Materials.IsValidIndex(Section.MaterialIndex) &&
                Materials[Section.MaterialIndex].MaterialSlotName==EncodedSlot;
            auto Read=[&](uint32 Id)
            {
                FFieldVertex Out;
                Out.P=Dst.InverseTransformPosition(Src.TransformPosition(FVector(Positions.VertexPosition(Id))));
                Out.Channels=Encoded?Unpack(Colors->VertexColor(Id)):FVector4(0,0,1,0);
                const FVector LocalVelocity=Dst.InverseTransformVector(Src.TransformVector(FVector(Out.Channels.X,Out.Channels.Y,0)));
                Out.Channels.X=LocalVelocity.X; Out.Channels.Y=LocalVelocity.Y;
                return Out;
            };
            for (uint32 T=0;T<Section.NumTriangles;++T)
            {
                const uint32 I=Section.FirstIndex+3*T;
                Triangle(Read(Indices[I]),Read(Indices[I+1]),Read(Indices[I+2]));
            }
        }
        return true;
    }
};
}
#endif

UStaticMesh* UReachWaterMeshLibrary::BakeWaterMesh(ADreamWatershed* River,const FString& AssetPath)
{
#if WITH_EDITOR
    if (!IsValid(River)) return nullptr;
    if (!AssetPath.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(AssetPath) ||
        FPackageName::DoesPackageExist(AssetPath) || FindPackage(nullptr,*AssetPath))
    { River->RiverMessage=TEXT("Choose a new /Game package for the water mesh."); return nullptr; }
    FMeshDescription Description;
    if (!ReachImport::MakeSurface(*River,Description))
    { River->RiverMessage=TEXT("No wet river triangles are available to bake."); return nullptr; }
    const FString Filename=FPackageName::LongPackageNameToFilename(AssetPath,FPackageName::GetAssetPackageExtension());
    if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename),true)) return nullptr;
    UPackage* Package=CreatePackage(*AssetPath);
    UStaticMesh* Mesh=NewObject<UStaticMesh>(Package,*FPackageName::GetLongPackageAssetName(AssetPath),RF_Public|RF_Standalone|RF_Transactional);
    auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/MedievalTown/M_River.M_River"),nullptr,LOAD_NoWarn);
    Mesh->GetStaticMaterials().Emplace(Material?Material:UMaterial::GetDefaultMaterial(MD_Surface),ReachImport::EncodedSlot,ReachImport::EncodedSlot);
    Mesh->bAllowCPUAccess=true; Mesh->SetNumSourceModels(1);
    auto& Build=Mesh->GetSourceModel(0).BuildSettings;
    Build.bRecomputeNormals=true; Build.bRecomputeTangents=true; Build.bGenerateLightmapUVs=false;
    UStaticMesh::FBuildMeshDescriptionsParams BuildParams;
    BuildParams.bUseHashAsGuid=true; BuildParams.bFastBuild=false;
    FSavePackageArgs SaveArgs; SaveArgs.TopLevelFlags=RF_Public|RF_Standalone;
    if (!Mesh->BuildFromMeshDescriptions({&Description},BuildParams) || !UPackage::SavePackage(Package,Mesh,*Filename,SaveArgs))
    {
        Mesh->ClearFlags(RF_Public|RF_Standalone); Package->SetDirtyFlag(false);
        River->RiverMessage=TEXT("Unable to build or save the water mesh."); return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Mesh);
    River->RiverMessage=FString::Printf(TEXT("Baked %d wet-surface triangles."),Description.Triangles().Num());
    return Mesh;
#else
    return nullptr;
#endif
}

bool UReachWaterMeshLibrary::ApplyWaterMeshes(ADreamWatershed* River,const TArray<UStaticMeshComponent*>& Sources)
{
#if WITH_EDITOR
    if (!IsValid(River) || !River->DisplacementMap || Sources.IsEmpty()) return false;
    ReachImport::FRaster Raster(*River);
    if (Raster.Bed.Num()!=Raster.W*Raster.H) return false;
    for (auto* Source:Sources) if (!Raster.AddComponent(Source))
    { River->RiverMessage=TEXT("A source mesh has no readable editor LOD0 geometry."); return false; }
    if (!River->ApplyWaterImage(Raster.Water,Raster.Memory)) return false;
    River->RiverMessage=TEXT("Restored highest mesh faces over the riverbed; uncovered cells are dry.");
    return true;
#else
    return false;
#endif
}
