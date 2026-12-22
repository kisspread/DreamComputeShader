#include "DreamGridSurface.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace
{
UTextureRenderTarget2D* MakeSurfaceTarget(UObject* Owner,FIntPoint Size,FLinearColor Clear,EPixelFormat Format)
{
    auto* RT=NewObject<UTextureRenderTarget2D>(Owner,NAME_None,RF_Transient);
    RT->bCanCreateUAV=true; RT->bAutoGenerateMips=false; RT->ClearColor=Clear;
    RT->AddressX=TA_Clamp; RT->AddressY=TA_Clamp; RT->Filter=TF_Bilinear;
    RT->InitCustomFormat(Size.X,Size.Y,Format,true);
    RT->UpdateResourceImmediate(true);
    return RT;
}
}

ADreamGridSurface::ADreamGridSurface()
{
    PipelineFile=TEXT("plugin:ShallowBasin.dcomp");
    FixedStepHz=60;
    Grid=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Sheet"));
    Grid->SetupAttachment(RootComponent);
    Grid->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Grid->SetCanEverAffectNavigation(false);
    Grid->bUseComplexAsSimpleCollision=false;
}
void ADreamGridSurface::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    InvalidateSceneInputs();
}
void ADreamGridSurface::BuildSheet(FIntPoint Size)
{
    FProcMeshSection Section;
    Section.ProcVertexBuffer.SetNum(Size.X*Size.Y);
    const FVector2D Extent((Size.X-1)*CellSize,(Size.Y-1)*CellSize);
    for (int Y=0;Y<Size.Y;++Y) for (int X=0;X<Size.X;++X)
    {
        auto& V=Section.ProcVertexBuffer[Y*Size.X+X];
        const double Across=X*CellSize-Extent.X*.5;
        V.Position=bVertical?FVector(Across,0,-Y*CellSize):FVector(Across,Y*CellSize-Extent.Y*.5,0);
        V.Normal=bVertical?-FVector::RightVector:FVector::UpVector;
        V.UV0=FVector2D((X+.5)/Size.X,(Y+.5)/Size.Y);
        V.UV1=FVector2D(double(X)/(Size.X-1),double(Y)/(Size.Y-1));
        Section.SectionLocalBox+=V.Position;
    }
    Section.ProcIndexBuffer.Reserve((Size.X-1)*(Size.Y-1)*6);
    for (int Y=0;Y<Size.Y-1;++Y) for (int X=0;X<Size.X-1;++X)
    {
        const uint32 A=Y*Size.X+X, B=A+1, C=A+Size.X, D=C+1;
        if (bVertical) Section.ProcIndexBuffer.Append({A,B,C,B,D,C});
        else Section.ProcIndexBuffer.Append({A,C,B,B,C,D});
    }
    Section.SectionLocalBox=Section.SectionLocalBox.ExpandBy(DisplacementBounds);
    Section.bEnableCollision=false;
    Grid->SetProcMeshSection(0,Section);
    BuiltSize=Size; BuiltSpacing=CellSize; BuiltBounds=DisplacementBounds; bBuiltVertical=bVertical;
}
bool ADreamGridSurface::BindSimulationResources(const FDreamPipelinePlan& Plan,FDreamPipelineInvocation& Call,FString& Error)
{
    static const FName OffsetName(TEXT("SurfaceOffset")), NormalName(TEXT("SurfaceNormal"));
    const auto* Offset=Plan.FindResource(OffsetName);
    const auto* Normal=Plan.FindResource(NormalName);
    auto SurfaceField=[](const FDreamResourceDecl* R)
    {
        return R && R->Kind==EDreamResourceKind::Texture2D && R->Life==EDreamResourceLife::State &&
            (R->ElementType==TEXT("float4") || R->ElementType==TEXT("half4"));
    };
    if (!SurfaceField(Offset) || !SurfaceField(Normal))
    {Error=TEXT("A grid surface requires state SurfaceOffset and SurfaceNormal of type texture2d<float4> or texture2d<half4>."); return false;}
    const FIntPoint Size=Offset->Size.X>0?Offset->Size:(Normal->Size.X>0?Normal->Size:GridSize);
    if ((Normal->Size.X>0 && Normal->Size!=Size) || Size.GetMin()<2 || int64(Size.X)*Size.Y>1024*1024 ||
        !FMath::IsFinite(CellSize) || CellSize<=0 || !FMath::IsFinite(DisplacementBounds) || DisplacementBounds<0)
    {Error=TEXT("Grid output sizes must match (2 or more per axis, at most 1M vertices), with positive cell spacing and valid bounds.");return false;}
    if (!Grid || !Grid->IsRegistered()) {Error=TEXT("The grid mesh is not registered.");return false;}
    const bool Rebuild=BuiltSize!=Size || BuiltSpacing!=CellSize || BuiltBounds!=DisplacementBounds ||
        bBuiltVertical!=bVertical || !Grid->GetNumSections();
    if (Rebuild) BuildSheet(Size);
    const auto Format=[](const FDreamResourceDecl* R)
    {
        return R->ElementType==TEXT("half4") ? PF_FloatRGBA : PF_A32B32G32R32F;
    };
    const bool TargetsChanged=!DisplacementMap || !NormalMap || DisplacementMap->SizeX!=Size.X || DisplacementMap->SizeY!=Size.Y ||
        DisplacementMap->GetFormat()!=Format(Offset) || NormalMap->GetFormat()!=Format(Normal);
    if (TargetsChanged)
    {
        DisplacementMap=MakeSurfaceTarget(this,Size,FLinearColor::Transparent,Format(Offset));
        NormalMap=MakeSurfaceTarget(this,Size,bVertical?FLinearColor(0,-1,0,0):FLinearColor(0,0,1,0),Format(Normal));
    }
    const bool MaterialChanged=AppliedMaterial.Get()!=SurfaceMaterial || (SurfaceMaterial && !SurfaceMID);
    if (MaterialChanged)
    {
        AppliedMaterial=SurfaceMaterial;
        SurfaceMID=SurfaceMaterial?UMaterialInstanceDynamic::Create(SurfaceMaterial,this):nullptr;
        if (SurfaceMID) SurfaceMID->SetFlags(RF_Transient);
    }
    if (SurfaceMID && (TargetsChanged || MaterialChanged))
    {
        SurfaceMID->SetTextureParameterValue(TEXT("DisplacementMap"),DisplacementMap);
        SurfaceMID->SetTextureParameterValue(TEXT("NormalMap"),NormalMap);
    }
    if (Grid->GetMaterial(0)!=SurfaceMID) Grid->SetMaterial(0,SurfaceMID);
    Call.ExternalTextures.Add(OffsetName,DisplacementMap);
    Call.ExternalTextures.Add(NormalName,NormalMap);
    return true;
}
bool ADreamGridSurface::IntersectRestSurface(FVector WorldOrigin,FVector WorldDirection,FVector2D& UV,double& WorldDistance) const
{
    if (BuiltSize.GetMin()<2) return false;
    const FTransform& T=GetActorTransform();
    const FVector O=T.InverseTransformPosition(WorldOrigin), D=T.InverseTransformVector(WorldDirection.GetSafeNormal());
    const double Den=bVertical?D.Y:D.Z;
    if (FMath::Abs(Den)<1.e-9) return false;
    WorldDistance=-(bVertical?O.Y:O.Z)/Den;
    if (WorldDistance<0) return false;
    const FVector P=O+WorldDistance*D;
    UV.X=.5+P.X/((BuiltSize.X-1)*BuiltSpacing);
    UV.Y=bVertical?-P.Z/((BuiltSize.Y-1)*BuiltSpacing):.5+P.Y/((BuiltSize.Y-1)*BuiltSpacing);
    return UV.X>=0 && UV.X<=1 && UV.Y>=0 && UV.Y<=1;
}
