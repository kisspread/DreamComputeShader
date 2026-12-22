#include "DreamWatershed.h"
#include "Components/MeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Crc.h"
#include "ProceduralMeshComponent.h"
#if WITH_EDITOR
#include "ReachWaterMeshLibrary.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/PackageName.h"
#endif

namespace
{
constexpr int WatershedColumns=192,WatershedRows=128,WatershedCellCount=WatershedColumns*WatershedRows;
constexpr double WatershedCellSpacing=20;
const FName BedTag(TEXT("WatershedBed")),GateTag(TEXT("WatershedGate"));
void Upload(FDreamPipelineInvocation& I,FName Name,const TArray<float>& Data,int First=0,int Count=INDEX_NONE,int Stride=1)
{
    if (Count==INDEX_NONE) Count=Data.Num()/Stride;
    if (Count<=0) return;
    auto& U=I.Uploads.AddDefaulted_GetRef(); U.Name=Name; U.FirstElement=First;
    U.Bytes.Append(reinterpret_cast<const uint8*>(Data.GetData()+First*Stride),Count*Stride*sizeof(float));
}
bool Complete(const FReachWaterState& S) {return S.Water.Num()==WatershedCellCount*4 && S.Memory.Num()==WatershedCellCount*4;}
}

ADreamRiverEmitter::ADreamRiverEmitter()
{
    RadiusGuide=CreateDefaultSubobject<USphereComponent>(TEXT("Radius"));SetRootComponent(RadiusGuide);
    RadiusGuide->SetCollisionEnabled(ECollisionEnabled::NoCollision);RadiusGuide->SetCanEverAffectNavigation(false);
    RadiusGuide->SetGenerateOverlapEvents(false);RadiusGuide->SetHiddenInGame(true);
}
void ADreamRiverEmitter::OnConstruction(const FTransform& T)
{
    Super::OnConstruction(T);RadiusGuide->SetSphereRadius(FMath::Max(1.f,RadiusCm),false);
}
ADreamWatershed::ADreamWatershed()
{
    PipelineFile=TEXT("plugin:Watershed.dcomp");
    GridSize=FIntPoint(WatershedColumns,WatershedRows); CellSize=WatershedCellSpacing; DisplacementBounds=1100;
    Parameters.Add(TEXT("SourceAU"),(-1570.+1910.)/3820.); Parameters.Add(TEXT("SourceAV"),(-270.+1270.)/2540.);
    Parameters.Add(TEXT("SourceBU"),(-760.+1910.)/3820.); Parameters.Add(TEXT("SourceBV"),(750.+1270.)/2540.);
    Parameters.Add(TEXT("DrainU"),(1350.+1910.)/3820.); Parameters.Add(TEXT("DrainV"),(-80.+1270.)/2540.);
    Parameters.Add(TEXT("SourceA"),1); Parameters.Add(TEXT("SourceB"),1); Parameters.Add(TEXT("Drain"),1);
    Parameters.Add(TEXT("Outlet"),1); Parameters.Add(TEXT("InitialLevel"),-25.);
    Parameters.Add(TEXT("TargetStage"),12.);
}

bool ADreamWatershed::CaptureTerrain(FString& Error)
{
    if (!GetWorld() || GetWorld()->bIsTearingDown) {Error=TEXT("Reach terrain requires a live world.");return false;}
    TArray<TWeakObjectPtr<UPrimitiveComponent>> NewBedParts,NewGateParts;
    TWeakObjectPtr<AActor> NewGate;
    for (TActorIterator<AActor> It(GetWorld());It;++It)
    {
        const bool IsGate=It->ActorHasTag(GateTag);
        if (!IsGate && !It->ActorHasTag(BedTag)) continue;
        if (IsGate) NewGate=*It;
        TInlineComponentArray<UPrimitiveComponent*> Parts(*It);
        for (auto* C:Parts) if (C && C->IsRegistered() && C->IsQueryCollisionEnabled())
            (IsGate?NewGateParts:NewBedParts).Add(C);
    }
    if (NewBedParts.IsEmpty()) {Error=TEXT("Add a query-enabled mesh tagged WatershedBed.");return false;}
    TArray<float> Base,Closed; Base.SetNumUninitialized(WatershedCellCount);Closed.SetNumUninitialized(WatershedCellCount);
    const FTransform T=GetActorTransform();
    const FVector Lift=T.TransformVector(FVector(0,0,GateLift));
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(DreamWaterBed),true);
    // A raised hardware gate still supplies its closed footprint; both alternatives use actual collision triangles.
    for (int Y=0;Y<WatershedRows;++Y) for (int X=0;X<WatershedColumns;++X)
    {
        const FVector2D XY((X-(WatershedColumns-1)*.5)*WatershedCellSpacing,(Y-(WatershedRows-1)*.5)*WatershedCellSpacing);
        const FVector Above=T.TransformPosition(FVector(XY,14000)),Below=T.TransformPosition(FVector(XY,-14000));
        auto Top=[&](const TArray<TWeakObjectPtr<UPrimitiveComponent>>& Parts,FVector Shift,float Initial)
        {
            float Z=Initial;
            for (const auto& Part:Parts) if (auto* C=Part.Get())
            {
                FHitResult Hit;
                if (C->LineTraceComponent(Hit,Above+Shift,Below+Shift,Query))
                    Z=FMath::Max(Z,float(T.InverseTransformPosition(Hit.ImpactPoint-Shift).Z));
            }
            return Z;
        };
        const int I=Y*WatershedColumns+X; Base[I]=Top(NewBedParts,FVector::ZeroVector,-FLT_MAX);
        if (Base[I]==-FLT_MAX)
        {Error=FString::Printf(TEXT("Riverbed missing at grid (%d,%d); check WatershedBed collision and coverage."),X,Y);return false;}
        Closed[I]=Top(NewGateParts,bGateOpen?Lift:FVector::ZeroVector,Base[I]);
    }
    BedParts=MoveTemp(NewBedParts); GateParts=MoveTemp(NewGateParts); Gate=NewGate;
    OpenBed=MoveTemp(Base); ClosedBed=MoveTemp(Closed);
    OpenCRC=FCrc::MemCrc32(OpenBed.GetData(),WatershedCellCount*sizeof(float));
    ClosedCRC=FCrc::MemCrc32(ClosedBed.GetData(),WatershedCellCount*sizeof(float));
    bBedDirty=bMaterialDirty=true; ++BedCaptureCount;
    return true;
}
bool ADreamWatershed::RecaptureTerrain()
{
    // Keep the last usable pair until both the scene survey and its graph submission succeed.
    auto PreviousOpen=MoveTemp(OpenBed),PreviousClosed=MoveTemp(ClosedBed);
    const auto OldBedParts=BedParts,OldGateParts=GateParts;
    const auto OldGate=Gate;
    const uint32 BeforeOpen=OpenCRC,BeforeClosed=ClosedCRC;
    const int32 BeforeCount=BedCaptureCount;
    FString Error;
    const bool Captured=CaptureTerrain(Error);
    if (Captured && UpdateInputs()) {RiverMessage=TEXT("Surveyed the riverbed and refreshed the surface.");return true;}
    OpenBed=MoveTemp(PreviousOpen);ClosedBed=MoveTemp(PreviousClosed);
    if (Captured)
    {
        Error=LastError;
        BedParts=OldBedParts;GateParts=OldGateParts;Gate=OldGate;
        OpenCRC=BeforeOpen;ClosedCRC=BeforeClosed;BedCaptureCount=BeforeCount;
        UploadedBed.Reset();bMaterialDirty=bBedDirty=true;
    }
    RiverMessage=Error;
    return false;
}
float ADreamWatershed::SampleBedLocal(FVector2D P) const
{
    const auto& Bed=CurrentBed();
    if (Bed.Num()!=WatershedCellCount || P.ContainsNaN()) return TNumericLimits<float>::Lowest();
    double X=FMath::Clamp(P.X/WatershedCellSpacing+(WatershedColumns-1)*.5,0.,double(WatershedColumns-1));
    double Y=FMath::Clamp(P.Y/WatershedCellSpacing+(WatershedRows-1)*.5,0.,double(WatershedRows-1));
    const int A=FMath::Min(WatershedColumns-2,FMath::FloorToInt(X)),B=FMath::Min(WatershedRows-2,FMath::FloorToInt(Y));
    return float(FMath::BiLerp(double(Bed[B*WatershedColumns+A]),double(Bed[B*WatershedColumns+A+1]),double(Bed[(B+1)*WatershedColumns+A]),
        double(Bed[(B+1)*WatershedColumns+A+1]),X-A,Y-B));
}

bool ADreamWatershed::GatherSceneInputs(const FDreamPipelinePlan& Plan,FDreamPipelineInvocation& I,bool Full,FString& Error)
{
    if (!Super::GatherSceneInputs(Plan,I,Full,Error)) return false;
    if (OpenBed.IsEmpty() && !CaptureTerrain(Error)) return false;
    if (!UpdateEmitters(Plan,I,Full,Error)) return false;
    if (!bBedDirty && !Full) return true;
    const auto& Bed=CurrentBed();
    if (Full || UploadedBed.Num()!=WatershedCellCount) Upload(I,TEXT("Bed"),Bed);
    else for (int Y=0;Y<WatershedRows;++Y)
    {
        int First=Y*WatershedColumns,End=First+WatershedColumns;
        while (First<End && Bed[First]==UploadedBed[First]) ++First;
        while (End>First && Bed[End-1]==UploadedBed[End-1]) --End;
        Upload(I,TEXT("Bed"),Bed,First,End-First);
    }
    I.Changed.Add(TEXT("Bed")); UploadedBed=Bed; bBedDirty=false;
    return true;
}

bool ADreamWatershed::UpdateEmitters(const FDreamPipelinePlan& Plan,FDreamPipelineInvocation& I,bool Force,FString& Error)
{
    const auto* Resource=Plan.FindResource(TEXT("SourceRecords"));
    if (!Resource) return true;
    TArray<ADreamRiverEmitter*> Sources;
    for (TActorIterator<ADreamRiverEmitter> It(GetWorld());It;++It)
        if (It->bEnabled && (!It->Reach || It->Reach==this)) Sources.Add(*It);
    Sources.Sort([](const ADreamRiverEmitter& A,const ADreamRiverEmitter& B){return A.GetFName().LexicalLess(B.GetFName());});
    TArray<FVector4f> Data;
    for (const auto* Source:Sources)
    {
        const FVector P=GetActorTransform().InverseTransformPosition(Source->GetActorLocation());
        const float Radius=FMath::Max(1.f,Source->RadiusCm);
        if (FMath::Abs(P.X)>1910.+Radius || FMath::Abs(P.Y)>1270.+Radius) continue;
        Data.Add(FVector4f(P.X/WatershedCellSpacing+95.5,P.Y/WatershedCellSpacing+63.5,Radius/WatershedCellSpacing,Source->bControlLevel?P.Z:Source->RateCmPerSecond));
        Data.Add(FVector4f(Source->bControlLevel?1:0,0,0,0));
    }
    if (Data.Num()>Resource->Capacity) {Error=TEXT("Placed source records exceed Watershed.dcomp capacity.");return false;}
    I.Scalars.Add(TEXT("EmitterCount"),Data.Num()/2);Parameters.Add(TEXT("EmitterCount"),Data.Num()/2);
    if (!Force && Data==UploadedEmitters) return true;
    if (!Data.IsEmpty())
    {
        auto& U=I.Uploads.AddDefaulted_GetRef(); U.Name=TEXT("SourceRecords");
        U.Bytes.Append(reinterpret_cast<const uint8*>(Data.GetData()),Data.Num()*sizeof(FVector4f));
    }
    I.Changed.Add(TEXT("SourceRecords"));UploadedEmitters=MoveTemp(Data);return true;
}

bool ADreamWatershed::BindSimulationResources(const FDreamPipelinePlan& Plan,FDreamPipelineInvocation& I,FString& Error)
{
    if (!Super::BindSimulationResources(Plan,I,Error)) return false;
    if (OpenBed.IsEmpty() && !CaptureTerrain(Error)) return false;
    if (!FlowWetMap || FlowWetMap->SizeX!=WatershedColumns || FlowWetMap->SizeY!=WatershedRows)
    {
        FlowWetMap=NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
        FlowWetMap->bCanCreateUAV=true; FlowWetMap->bAutoGenerateMips=false;
        FlowWetMap->AddressX=TA_Clamp;FlowWetMap->AddressY=TA_Clamp;FlowWetMap->Filter=TF_Bilinear;
        FlowWetMap->ClearColor=FLinearColor::Transparent;
        FlowWetMap->InitCustomFormat(WatershedColumns,WatershedRows,PF_A32B32G32R32F,true);FlowWetMap->UpdateResourceImmediate(true);
        bMaterialDirty=true;BoundWaterMID.Reset();
    }
    I.ExternalTextures.Add(TEXT("FlowWet"),FlowWetMap);
    if (auto* MID=Cast<UMaterialInstanceDynamic>(Grid->GetMaterial(0)))
        if (BoundWaterMID.Get()!=MID)
        {MID->SetTextureParameterValue(TEXT("FlowWet"),FlowWetMap); BoundWaterMID=MID;}
    if (TerrainMaterial && (bMaterialDirty || BoundTerrain.Get()!=TerrainMaterial || !BedMID))
    {
        if (BoundTerrain.Get()!=TerrainMaterial || !BedMID)
        {
            BedMID=UMaterialInstanceDynamic::Create(TerrainMaterial,this); BedMID->SetFlags(RF_Transient);
            BoundTerrain=TerrainMaterial;
        }
        BedMID->SetTextureParameterValue(TEXT("FlowWet"),FlowWetMap);
        for (auto Part:BedParts) if (auto* Mesh=Cast<UMeshComponent>(Part.Get())) Mesh->SetMaterial(0,BedMID);
        bMaterialDirty=false;
    }
    if (I.Trigger==TEXT("init") || I.Trigger==TEXT("restore"))
    {
        if (!UpdateEmitters(Plan,I,true,Error)) return false;
        Upload(I,TEXT("Bed"),CurrentBed());
        const bool Initial=I.Trigger==TEXT("init");
        const auto& S=Initial?Baked:(RestoreSource?*RestoreSource:Checkpoint);
        const bool Use=(!Initial || bUseBakedInitial) && Complete(S) && S.BedCRC==CurrentCRC();
        if (Initial && bUseBakedInitial && Complete(S) && S.BedCRC!=CurrentCRC())
            RiverMessage=TEXT("Riverbed changed; initialized from the configured water level.");
        if (!Initial && !Use) {Error=TEXT("Water checkpoint does not match this riverbed.");return false;}
        I.Scalars.Add(TEXT("UseSavedInitial"),Use?1.:0.);
        if (Use)
        {
            Upload(I,TEXT("SavedWater"),S.Water,0,WatershedCellCount,4); Upload(I,TEXT("SavedMemory"),S.Memory,0,WatershedCellCount,4);
        }
    }
    return true;
}
bool ADreamWatershed::SetGateOpen(bool Open)
{
    if (Open==bGateOpen) return true;
    if (!Gate.IsValid())
    {
        FString Error; if (!CaptureTerrain(Error) || !Gate.IsValid()) {RiverMessage=TEXT("Missing WatershedGate mesh.");return false;}
    }
    FVector Delta=GetActorTransform().TransformVector(FVector(0,0,Open?GateLift:-GateLift));
    AActor* GateActor=Gate.Get();
    if (!GateActor->SetActorLocation(GateActor->GetActorLocation()+Delta,false,nullptr,ETeleportType::TeleportPhysics))
    {RiverMessage=TEXT("Gate must be movable.");return false;}
    bGateOpen=Open;bBedDirty=true;
    if (UpdateInputs()) return true;
    GateActor->SetActorLocation(GateActor->GetActorLocation()-Delta,false,nullptr,ETeleportType::TeleportPhysics);
    bGateOpen=!Open;bBedDirty=true;return false;
}
void ADreamWatershed::PulseAt(FVector2D UV,float Depth)
{
    if (UV.ContainsNaN() || !FMath::IsFinite(Depth) || UV.X<0 || UV.X>1 || UV.Y<0 || UV.Y>1) return;
    Parameters.Add(TEXT("TapU"),UV.X);Parameters.Add(TEXT("TapV"),UV.Y);
    Parameters.Add(TEXT("TapDepth"),FMath::Clamp(Depth,-200.f,200.f));
    Parameters.Add(TEXT("TapSerial"),uint32(Parameters.FindRef(TEXT("TapSerial")))+1u);
}
bool ADreamWatershed::TakeState(FReachWaterState& To)
{
    auto Water=InspectFloats(TEXT("Water")); auto Memory=InspectFloats(TEXT("Memory"));
    if (Water.Num()!=WatershedCellCount*4 || Memory.Num()!=WatershedCellCount*4) {RiverMessage=TEXT("Water solver is not initialized.");return false;}
    To.Water=MoveTemp(Water);To.Memory=MoveTemp(Memory);
    To.BedCRC=CurrentCRC();To.bGateOpen=bGateOpen;To.Controls=Parameters;
    return true;
}
bool ADreamWatershed::CaptureCheckpoint()
{
    if (!TakeState(Checkpoint)) return false;
    RiverMessage=TEXT("Water checkpoint captured.");return true;
}
bool ADreamWatershed::BakeInitialWater()
{
    FReachWaterState Next; if (!TakeState(Next)) return false;
    Modify(); Baked=MoveTemp(Next);bUseBakedInitial=true;MarkPackageDirty();
    return true;
}
bool ADreamWatershed::RestoreCheckpoint()
{
    if (!Complete(Checkpoint) || Checkpoint.BedCRC!=(Checkpoint.bGateOpen?OpenCRC:ClosedCRC))
    {RiverMessage=TEXT("No matching checkpoint. Capture one with K.");return false;}
    const auto OldControls=Parameters;const bool OldGate=bGateOpen;
    if (!SetGateOpen(Checkpoint.bGateOpen)) return false;
    Parameters=Checkpoint.Controls;
    if (!RunCustomEvent(TEXT("restore")))
    {Parameters=OldControls;SetGateOpen(OldGate);RiverMessage=LastError;return false;}
    RiverMessage=TEXT("Water, velocity, foam and wet ground restored.");return true;
}
bool ADreamWatershed::RestartReach(bool Dry)
{
    if (!Dry && Complete(Baked) && !OpenBed.IsEmpty() && Baked.BedCRC!=(Baked.bGateOpen?OpenCRC:ClosedCRC))
    {RiverMessage=TEXT("The baked start belongs to a different riverbed.");return false;}
    if (!SetGateOpen(Complete(Baked)&&!Dry?Baked.bGateOpen:false)) return false;
    if (!Dry && Complete(Baked)) Parameters=Baked.Controls;
    Parameters.Add(TEXT("TapSerial"),0.);
    if (Dry) Parameters.Add(TEXT("InitialLevel"),-100000.);
    else if (!Complete(Baked)) Parameters.Add(TEXT("InitialLevel"),-25.);
    bUseBakedInitial=!Dry;
    RiverMessage=Dry?TEXT("Dry bed; enabled sources refill the river."):TEXT("Restored the start of the reach.");
    return ResetPipeline();
}
bool ADreamWatershed::ApplyWaterImage(const TArray<float>& Water,const TArray<float>& Memory)
{
    if (Water.Num()!=4*WatershedCellCount || Memory.Num()!=4*WatershedCellCount) {RiverMessage=TEXT("Water image dimensions do not match the reach.");return false;}
    for (int I=0;I<4*WatershedCellCount;++I) if (!FMath::IsFinite(Water[I]) || !FMath::IsFinite(Memory[I]) || (I%4==0 && Water[I]<0))
    {RiverMessage=TEXT("Water image contains a nonfinite value or negative depth.");return false;}
    if (OpenBed.IsEmpty() && !UpdateInputs()) return false;
    FReachWaterState Image;Image.Water=Water;Image.Memory=Memory;Image.BedCRC=CurrentCRC();
    TGuardValue<const FReachWaterState*> UseImage(RestoreSource,&Image);
    if (!RunCustomEvent(TEXT("restore"))) {RiverMessage=LastError;return false;}
    RiverMessage=TEXT("Reconstructed water from mesh over the current terrain.");return true;
}
bool ADreamWatershed::PickBed(FVector O,FVector D,FVector2D& UV) const
{
    if (CurrentBed().IsEmpty()) return false;
    const FTransform T=GetActorTransform();
    const FVector P=T.InverseTransformPosition(O),V=T.InverseTransformVector(D.GetSafeNormal());
    double Near=0,Far=1.e6;
    const FVector Half((WatershedColumns-1)*WatershedCellSpacing*.5,(WatershedRows-1)*WatershedCellSpacing*.5,14000);
    for (int I=0;I<3;++I)
    {
        if (FMath::Abs(V[I])<1.e-9) { if (FMath::Abs(P[I])>Half[I]) return false; continue; }
        const double A=(-Half[I]-P[I])/V[I],B=(Half[I]-P[I])/V[I];
        Near=FMath::Max(Near,FMath::Min(A,B));Far=FMath::Min(Far,FMath::Max(A,B));
    }
    auto Ht=[&](double At){const FVector Point=P+V*At;return Point.Z-SampleBedLocal(FVector2D(Point));};
    for (double Start=Near;Start<Far;)
    {
        const double End=FMath::Min(Start+WatershedCellSpacing,Far);
        if (Ht(Start)>=0 && Ht(End)<=0)
        {
            double L=Start,R=End;
            for (int I=0;I<12;++I) {double M=(L+R)*.5;if (Ht(M)>0) L=M;else R=M;}
            const FVector Hit=P+V*((L+R)*.5);
            UV=FVector2D(.5+Hit.X/(WatershedCellSpacing*(WatershedColumns-1)),.5+Hit.Y/(WatershedCellSpacing*(WatershedRows-1)));return true;
        }
        Start=End;
    }
    return false;
}

#if WITH_EDITOR
void ADreamWatershed::BakeSurfaceToStaticMesh()
{
    FString AssetPath;
    for (int I=1;;++I)
    {
        AssetPath=FString::Printf(TEXT("/Game/Dream/Bakes/SM_Stonewater_%03d"),I);
        if (!FPackageName::DoesPackageExist(AssetPath) && !FindPackage(nullptr,*AssetPath)) break;
    }
    if (auto* Mesh=UReachWaterMeshLibrary::BakeWaterMesh(this,AssetPath))
    {Modify(); BakedSurfaceMesh=Mesh;MarkPackageDirty();RiverMessage=TEXT("Water mesh saved to ")+AssetPath;}
    else RiverMessage=TEXT("Could not bake the wet surface; see the Output Log.");
}
void ADreamWatershed::RestoreSurfaceFromMeshes()
{
    TArray<UStaticMeshComponent*> Sources;
    for (AStaticMeshActor* A:MeshSources) if (IsValid(A)) Sources.Add(A->GetStaticMeshComponent());
    if (Sources.IsEmpty() && BakedSurfaceMesh)
    {
        auto* Source=NewObject<UStaticMeshComponent>(this,NAME_None,RF_Transient);
        Source->SetStaticMesh(BakedSurfaceMesh);Source->SetWorldTransform(GetActorTransform());
        Sources.Add(Source);
    }
    if (Sources.IsEmpty()) { RiverMessage=TEXT("Choose water mesh actors or bake the current surface first.");return; }
    if (!UReachWaterMeshLibrary::ApplyWaterMeshes(this,Sources)) RiverMessage=TEXT("Could not restore water from the selected meshes.");
}
#endif
