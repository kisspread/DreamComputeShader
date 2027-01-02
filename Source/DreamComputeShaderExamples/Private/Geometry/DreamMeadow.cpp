// SPDX-License-Identifier: MIT
#if WITH_DREAM_LAND_COVER

#include "DreamLandCover.h"
#include "DreamComputeSources.h"
#include "DreamPipelineGPU.h"
#include "DreamTriangleMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "RHI.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

namespace DreamMeadow
{
using namespace DreamLandCover;

constexpr int32 MaxSide = 512;
constexpr int32 MaxVertices = 1441792;
constexpr int32 MaxIndices = 1966080;
constexpr int32 Jobs = 192*192 + 160*160 + 48*48 + 64*64;
static_assert(Jobs == 538 * 128);
constexpr auto MeshFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;
constexpr const TCHAR* MaterialPath = TEXT("/DreamComputeShader/Examples/PipelineLab/Meadow/M_HighlandMeadow.M_HighlandMeadow");

// A cell contributes only when its jittered centre lies within the disc.
// Count the entire overlapping cell, expanding that disc by its diagonal.
// At most six blades per cell out to 30 m, eight additional ones inside
// 12.8 m, and ten more inside 10 m. The fourth term pays for blade curvature.
// Far tufts occupy overlapping discs of radii 87, 54, 46, 41 and 37 m.
// Finally allow up to three stems or one understory plant, and one chip.
// Caps are independent of the seed, the camera height, and the density slider.
constexpr int32 FarTufts=19653+7738+5671+4542+3729;
static_assert(28451*18 + 5389*24 + 3352*30 + 3352*48 + FarTufts*6 + 1555*93 + 3301*13 <= MaxVertices);
static_assert(28451*18 + 5389*24 + 3352*30 + 3352*144 + FarTufts*9 + 1555*108 + 3301*54 <= MaxIndices);

struct FHeader
{
    FVector4f OriginAndStep;
    uint32 Width, Height, Seed, Flags;
    FVector4f EyeAndDensity;
    FVector4f Style;
    int32 AnchorX, AnchorY, StoneSeed, Reserved;
    bool operator==(const FHeader& Other) const = default;
};

using FPackedSample=DreamLandCover::FPacked;
static_assert(sizeof(FHeader)==80 && sizeof(FPackedSample)==16);

static bool Compatible(const FDreamPipelinePlan& Plan)
{
    auto Accept = [&](FName Name, int32 Count, int32 Stride)
    {
        const auto* Slot = Plan.FindResource(Name);
        return Slot && Slot->Capacity == Count && Slot->Stride == Stride;
    };
    return Plan.TriangleMeshOutputs.Num() == 1 && Plan.TriangleMeshOutputs[0].Name == TEXT("Cover") &&
        Accept(TEXT("Header"), 5, 16) && Accept(TEXT("Terrain"), MaxSide*MaxSide, 16) &&
        Accept(TEXT("Jobs"), Jobs, 56) && Accept(TEXT("Bases"), Jobs/128, 8) &&
        Accept(TEXT("Positions"), MaxVertices, 16) && Accept(TEXT("Normals"), MaxVertices, 16) &&
        Accept(TEXT("Indices"), MaxIndices, 4);
}

static bool Pack(const FSample& Src, FPackedSample& Dest)
{
    if (!FMath::IsFinite(Src.Height) || !FMath::IsFinite(Src.Water) ||
        FMath::Abs(Src.Height)>1.e7f || FMath::Abs(Src.Water)>1.e7f ||
        !FMath::IsFinite(Src.Grass) || !FMath::IsFinite(Src.Wetness) ||
        !FMath::IsFinite(Src.Rock) || !FMath::IsFinite(Src.Sediment) ||
        !FMath::IsFinite(Src.Wear) || !FMath::IsFinite(Src.Cliff) || !FMath::IsFinite(Src.Forest))
        return false;
    Dest.Set(Src);
    return true;
}

struct FWindow
{
    FIntPoint Corner = FIntPoint::ZeroValue;
    FIntPoint Count = FIntPoint::ZeroValue;
    FVector2D Origin = FVector2D::ZeroVector;
    FBox Bounds = FBox(ForceInit);

    // Only reposition the CPU terrain crop every 48 metres. At the smallest
    // supported spacing (50 cm), 255 cells each way cover 87 m of blades,
    // 24 m of observer motion, jittered roots and the neighbouring samples.
    FWindow(const FSurvey& Field, FVector LocalEye)
    {
        const auto Start = [&](int32 N, double O, double Eye)
        {
            if (N<=MaxSide) return 0;
            const double Centre = FMath::GridSnap(Eye,4800.);
            const int32 Mid = FMath::RoundToInt((Centre-O)/Field.Step);
            return FMath::Clamp(Mid-MaxSide/2,0,N-MaxSide);
        };
        Corner = FIntPoint(Start(Field.Count.X,Field.Origin.X,LocalEye.X),
                           Start(Field.Count.Y,Field.Origin.Y,LocalEye.Y));
        Count = FIntPoint(FMath::Min(Field.Count.X,MaxSide),FMath::Min(Field.Count.Y,MaxSide));
        Origin = Field.Origin + FVector2D(Corner.X,Corner.Y)*Field.Step;
    }
    // In overhead map views we can stay out of the material loader, DCS and
    // renderer completely. Measure at most once per visited crop, before any
    // large staging allocation. This is separate from the GPU-resident crop.
    bool Measure(const FSurvey& Field)
    {
        float Low=MAX_flt, High=-MAX_flt;
        for(int32 Y=0;Y<Count.Y;++Y)
        {
            if(Field.Ready() && Field.Count.X-Count.X<=2)
            {
                Low=FMath::Min(Low,Field.RowRange[Corner.Y+Y].X);
                High=FMath::Max(High,Field.RowRange[Corner.Y+Y].Y);
                continue;
            }
            const FSample* Row=Field.Samples.GetData()+Corner.X+(Corner.Y+Y)*Field.Count.X;
            for(int32 X=0;X<Count.X;++X)
            {
                const float Z=Row[X].Height;
                if(!FMath::IsFinite(Z) || FMath::Abs(Z)>1.e7f)return false;
                Low=FMath::Min(Low,Z);
                High=FMath::Max(High,Z);
            }
        }
        const FVector2D End=Origin+FVector2D(Count.X-1,Count.Y-1)*Field.Step;
        Bounds=FBox(FVector(Origin,Low)-FVector(260.,260.,60.),
                    FVector(End,High)+FVector(260.,260.,385.));
        return true;
    }
    bool Upload(const FSurvey& Field, FDreamPipelineInvocation& Call, FString& Error) const
    {
        auto& Data=Call.Uploads.AddDefaulted_GetRef();
        Data.Name=TEXT("Terrain");
        Data.Bytes.SetNumUninitialized(Count.X*Count.Y*int32(sizeof(FPackedSample)));
        for (int32 Y=0;Y<Count.Y;++Y)
        {
            if(Field.Ready())
            {
                FMemory::Memcpy(Data.Bytes.GetData()+Y*Count.X*sizeof(FPackedSample),
                    Field.Packed.GetData()+Corner.X+(Corner.Y+Y)*Field.Count.X,Count.X*sizeof(FPackedSample));
                continue;
            }
            const FSample* Row = Field.Samples.GetData() + Corner.X + (Corner.Y+Y)*Field.Count.X;
            for (int32 X=0;X<Count.X;++X)
            {
                FPackedSample Sample;
                if (!Pack(Row[X],Sample))
                {
                    Error=TEXT("草甸采样包含无效的高程或覆盖值。");
                    return false;
                }
                FMemory::Memcpy(Data.Bytes.GetData()+(X+Y*Count.X)*sizeof(Sample), &Sample, sizeof(Sample));
            }
        }
        return true;
    }
};

// Only a grounded local player presses the grass. Keep a moving endpoint
// plus five time-spaced samples, without a render target or any readback.
// The optional terrain host can reuse exactly the same projected trail.
struct FFootPath
{
    static constexpr int32 Capacity=FTrail::Capacity;
    static_assert(Capacity==6); // BuildMeadow.py
    struct FContact
    {
        FVector Place=FVector::ZeroVector;
        double Time=0.;
    };
    FContact Path[Capacity];
    FTrail Visible;
    int32 Count=0;
    bool bGrounded=false;

    void Reset()
    {
        Count=0;
        bGrounded=false;
        Visible=FTrail();
    }

    void Advance(const FSettings& Style,FVector Eye,const FVector* Feet,double Now)
    {
        constexpr double Range2=1800.*1800.;
        if(!Style.bVisible || Style.Trample<=0.f || Style.TrampleRadius<=0.f || !FMath::IsFinite(Now))
        {
            Reset();
            return;
        }
        const double Life=FMath::Clamp(double(Style.Recovery),.1,8.);
        const float Radius=FMath::Clamp(Style.TrampleRadius,15.f,160.f);
        const float Strength=FMath::Min(1.f,Style.Trample);
        if(Count && (Now<Path[0].Time || Now-Path[0].Time>=Life || FVector::DistSquared(Eye,Path[0].Place)>Range2))
            Reset();
        const bool Touch=Feet && !Feet->ContainsNaN() && FVector::DistSquared(Eye,*Feet)<=Range2;
        if(Touch)
        {
            // Do not connect the two sides of a jump or teleport with
            // flattened vegetation. A stationary endpoint stays pressed.
            if(Count && (!bGrounded || FVector::DistSquared(*Feet,Path[0].Place)>240.*240.))
                Reset();
            if(!Count)Count=1;
            else
            {
                const bool FirstMove=Count==1 && FVector::DistSquared(*Feet,Path[0].Place)>.0001;
                const bool Sample=Count>1 && Now-Path[1].Time>=Life/(Capacity-1) &&
                    FVector::DistSquared(Path[0].Place,Path[1].Place)>1.;
                if(FirstMove || Sample)
                {
                    Count=FMath::Min(Count+1,Capacity);
                    for(int32 I=Count-1;I>0;--I)Path[I]=Path[I-1];
                }
            }
            Path[0]={*Feet,Now};
        }
        bGrounded=Touch;
        for(int32 I=0;I<Count;++I)
            if(Now-Path[I].Time>=Life || FVector::DistSquared(Eye,Path[I].Place)>Range2)
            {
                Count=I;
                break;
            }
        Visible=FTrail();
        if(!Count)return;
        Visible.Count=Count;
        Visible.Radius=Radius;
        for(int32 I=0;I<Count;++I)
        {
            const float Age=float((Now-Path[I].Time)/Life);
            Visible.Points[I]={Path[I].Place,Strength*(1.f-FMath::SmoothStep(.025f,1.f,Age))};
            Visible.Bounds+=FVector2D(Path[I].Place.X,Path[I].Place.Y);
        }
        Visible.Bounds=Visible.Bounds.ExpandBy(double(Radius));
    }
};

// DCS stores a weak reference to a shared source. Keep its immutable code
// warm across PIE restarts, Undo and short-lived previews. No display ever
// submits to this template or shares its terrain buffers with another view.
struct FMeadowLibrary
{
    TOptional<FDreamPipelineGPU> Template;
    TWeakObjectPtr<UMaterialInterface> Parent;
    FString LastError;
    double RetryAt=0.;

    void Defer(const FString& Failure,double Now)
    {
        LastError=Failure;
        RetryAt=Now+8.;
    }
    bool Deferred(FString& Error,double Now) const
    {
        if(Now>=RetryAt)return false;
        Error=LastError;
        return true;
    }
    UMaterialInterface* Acquire(FDreamPipelineGPU& Program,FString& Error)
    {
        if(!GDynamicRHI || !FApp::CanEverRender() || GUsingNullRHI || IsEngineExitRequested())
        {
            Error=TEXT("草甸需要可用的渲染设备。");
            return nullptr;
        }
        const double Now=FPlatformTime::Seconds();
        if(Deferred(Error,Now))return nullptr;
        UMaterialInterface* Source=Parent.Get();
        if(!Source)
        {
            Source=LoadObject<UMaterialInterface>(nullptr,MaterialPath,nullptr,LOAD_NoWarn|LOAD_Quiet);
            if(!Source)
            {
                Error=TEXT("缺少草甸材质 M_HighlandMeadow。");
                Defer(Error,Now);
                return nullptr;
            }
            Parent=Source;
        }
        if(!Program.GetPlan())
        {
            FDreamPipelineGPU Candidate;
            if(!Candidate.LoadSharedFile(DreamCompute::Sources::Resolve(TEXT("plugin:Meadow.dcomp")),Error) ||
               !Candidate.GetPlan() || !Compatible(*Candidate.GetPlan()))
            {
                if(Error.IsEmpty())Error=TEXT("Meadow.dcomp 与草甸绘制接口不匹配。");
                Defer(Error,FPlatformTime::Seconds());
                return nullptr;
            }
            if(!Template.IsSet() || Template->GetPlan()->ProgramHash!=Candidate.GetPlan()->ProgramHash)
                Template=Candidate.CreateInstance();
            Program=MoveTemp(Candidate);
        }
        LastError.Reset();
        RetryAt=0.;
        return Source;
    }
};

static FMeadowLibrary Library;

class FDisplay final : public IDisplay
{
public:
    TWeakObjectPtr<AActor> Owner;
    TSharedRef<const FSurvey> Data;
    FDreamPipelineGPU Program;
    TWeakObjectPtr<UDreamTriangleMeshComponent> Mesh;
    TWeakObjectPtr<UMaterialInstanceDynamic> Material;
    TOptional<FWindow> Measured;
    TOptional<FWindow> Resident;
    TOptional<FHeader> Submitted;
    // Survey indices, independent of camera crop. Replacing an edit also
    // repairs the previous rectangle, including a grip dragged backwards.
    FIntRect Painted{0,0,0,0},Dirty{0,0,0,0};
    TArray<FPackedSample> Patch;
    FBox Extra{ForceInit};
    bool bRebind=false;
    bool Sculpt(FIntRect R,TFunctionRef<void(int32,int32,FSample&)> Read) override
    {
        check(IsInGameThread());
        if(!Resident.IsSet() || bRebind)return false;
        R.Clip(FIntRect(Resident->Corner,Resident->Corner+Resident->Count));
        if(R.IsEmpty())R=FIntRect(0,0,0,0);
        if(R.IsEmpty() && Painted.IsEmpty())return false;
        TArray<FPackedSample> Work;
        Work.SetNumUninitialized(R.Area());
        FBox Region(ForceInit);
        for(int Y=R.Min.Y;Y<R.Max.Y;++Y)for(int X=R.Min.X;X<R.Max.X;++X)
        {
            FSample Cell;
            Read(X,Y,Cell);
            const int I=X-R.Min.X+(Y-R.Min.Y)*R.Width();
            if(!Pack(Cell,Work[I]))return false;
            Region+=FVector(Data->Origin+FVector2D(X,Y)*Data->Step,Cell.Height);
        }
        if(R==Painted && Patch.Num()==Work.Num() &&
           FMemory::Memcmp(Patch.GetData(),Work.GetData(),Work.Num()*sizeof(FPackedSample))==0)return false;
        auto Mark=[&](FIntRect Box)
        {
            if(Box.IsEmpty())return;
            if(Dirty.IsEmpty())Dirty=Box;
            else Dirty.Union(Box);
        };
        Mark(Painted);Mark(R);
        Extra=Region.IsValid?Region.ExpandBy(500.):Region;
        Painted=R;
        Patch=MoveTemp(Work);
        return true;
    }
    bool Rebind(TSharedRef<const FSurvey> In) override
    {
        check(IsInGameThread());
        if(In->Step!=Data->Step || In->Count!=Data->Count || In->Origin!=Data->Origin ||
           In->Samples.Num()!=Data->Samples.Num())return false;
        bRebind=true;
        if(Resident && In->Ready() && Data->Ready())
        {
            bRebind=false;
            // Compare the *published* immutable crops. The old live marks
            // might be at either edge and must be included in the repair.
            const auto& W=Resident.GetValue();
            for(int Y=W.Corner.Y;Y<W.Corner.Y+W.Count.Y;++Y)
            {
                const int J=W.Corner.X+Y*Data->Count.X;
                if(!FMemory::Memcmp(Data->Packed.GetData()+J,In->Packed.GetData()+J,W.Count.X*sizeof(FPackedSample)))continue;
                const FIntRect Row(W.Corner.X,Y,W.Corner.X+W.Count.X,Y+1);
                if(Dirty.IsEmpty())Dirty=Row;
                else Dirty.Union(Row);
            }
            if(!Painted.IsEmpty())
            {
                if(Dirty.IsEmpty())Dirty=Painted;
                else Dirty.Union(Painted);
            }
            auto Refit=W;
            if(Refit.Measure(In.Get()))Measured=Refit;
            else bRebind=true;
        }
        Data=MoveTemp(In);
        Patch.Reset();Painted=FIntRect(0,0,0,0);
        if(bRebind){Measured.Reset();Dirty=FIntRect(0,0,0,0);}
        Extra=FBox(ForceInit);
        return true;
    }
    // A single contiguous range of the existing buffer, no per-row RDG
    // passes. Only the previous and new footprint have to be evaluated.
    bool Stamp(FDreamPipelineInvocation& Call,const FWindow& Window,bool Full,FString& Error) const
    {
        auto Area=Full?Painted:Dirty;
        Area.Clip(FIntRect(Window.Corner,Window.Corner+Window.Count));
        if(Area.IsEmpty())return true;
        const int Width=Window.Count.X;
        const int Start=(Area.Min.Y-Window.Corner.Y)*Width+Area.Min.X-Window.Corner.X;
        const int N=(Area.Height()-1)*Width+Area.Width();
        auto& Upload=Full?Call.Uploads.Last():Call.Uploads.AddDefaulted_GetRef();
        if(!Full)
        {
            Upload.Name=TEXT("Terrain");Upload.FirstElement=Start;
            Upload.Bytes.SetNumUninitialized(N*int32(sizeof(FPackedSample)));
        }
        if(!Full && Data->Ready() && Painted.IsEmpty())
        {
            const int Span=Window.Count.X;
            for(int Y=Area.Min.Y;Y<Area.Max.Y;++Y)
            {
                const int Left=Y==Area.Min.Y?Area.Min.X:Window.Corner.X;
                const int Right=Y+1==Area.Max.Y?Area.Max.X:Window.Corner.X+Span;
                const int I=(Y-Window.Corner.Y)*Span+Left-Window.Corner.X-Start;
                FMemory::Memcpy(Upload.Bytes.GetData()+I*sizeof(FPackedSample),
                    Data->Packed.GetData()+Y*Data->Count.X+Left,(Right-Left)*sizeof(FPackedSample));
            }
            return true;
        }
        // Contiguous spans also cover the unmodified sides between rows.
        for(int I=0;I<N;++I)
        {
            const int P=I+Start;
            const auto At=Window.Corner+FIntPoint(P%Width,P/Width);
            FPackedSample Value;
            if(Painted.Contains(At))
                Value=Patch[At.X-Painted.Min.X+(At.Y-Painted.Min.Y)*Painted.Width()];
            else if(Full)continue;
            else if(!Pack(Data->Samples[At.X+At.Y*Data->Count.X],Value))
            {
                Error=TEXT("草地编辑区存在无效地表数据。");return false;
            }
            FMemory::Memcpy(Upload.Bytes.GetData()+(Full?P:I)*sizeof(Value),&Value,sizeof(Value));
        }
        return true;
    }
    FSettings Prior;
    FFootPath FootPath;
    double HiddenSince=-1.;
#if WITH_DEV_AUTOMATION_TESTS
    int32 Dispatches=0;
    int32 Uploads=0;
#endif

    FDisplay(AActor& Terrain,TSharedRef<const FSurvey> In) : Owner(&Terrain),Data(MoveTemp(In)) {}
    ~FDisplay() override {Detach();}

    void Detach()
    {
        auto* C=Mesh.Get();
        Mesh.Reset();
        Material.Reset();
        if(C && !C->IsBeingDestroyed() && !C->HasAnyFlags(RF_BeginDestroyed|RF_FinishDestroyed))
        {
            // An in-flight RDG or draw command holds the previous state. Drop
            // the game thread component's reference immediately on a redraw.
            if(C->IsRegistered()) C->UnregisterComponent();
            C->SetMeshSource(nullptr,FDreamTriangleMeshOutputDecl{},0,0,FBox(ForceInit));
            C->DestroyComponent();
        }
    }

    const FTrail& GetTrail() const override {return FootPath.Visible;}

    void Hide(bool Distant=false)
    {
        if(FootPath.Count)
        {
            if(auto* M=Material.Get())M->SetScalarParameterValue(TEXT("MeadowTrailRadius"),0.f);
            FootPath.Reset();
        }
        auto* C=Mesh.Get();
        if(C && !C->IsBeingDestroyed() && C->IsVisible())C->SetVisibility(false);
        if(!Resident.IsSet())return;
        const double Now=FPlatformTime::Seconds();
        if(HiddenSince<0.)HiddenSince=Now;
        // Keep a small grace period at the edge of a patch. On a teleport
        // release immediately. In-flight draw commands keep the old state.
        if(!Distant && Now-HiddenSince<.85)return;
        if(C && !C->IsBeingDestroyed())
            C->SetMeshSource(nullptr,FDreamTriangleMeshOutputDecl{},0,0,FBox(ForceInit));
        Program=Program.CreateInstance();
        Submitted.Reset();
        Resident.Reset();
        Patch.Empty();Painted=Dirty=FIntRect(0,0,0,0);Extra=FBox(ForceInit);
        HiddenSince=-1.;
    }

    void TrailParameters(UMaterialInstanceDynamic& Mat,const FSettings& Style,FVector Eye,
                         const FVector* Feet,double Now,bool Force)
    {
        if(!Feet && !FootPath.Count && !Force)return;
        const FTrail Old=FootPath.Visible;
        FootPath.Advance(Style,Eye,Feet,Now);
        const FTrail& New=FootPath.Visible;
        if(!New.Count)
        {
            if(Old.Count || Force)Mat.SetScalarParameterValue(TEXT("MeadowTrailRadius"),0.f);
            return;
        }
        static const FName Knots[]={
            TEXT("MeadowTrail0"),TEXT("MeadowTrail1"),TEXT("MeadowTrail2"),
            TEXT("MeadowTrail3"),TEXT("MeadowTrail4"),TEXT("MeadowTrail5")
        };
        static_assert(UE_ARRAY_COUNT(Knots)==FTrail::Capacity);
        for(int32 I=0;I<FTrail::Capacity;++I)
        {
            const auto P=New.MaterialPoint(I);
            if(Force || P!=Old.MaterialPoint(I))Mat.SetVectorParameterValue(Knots[I],P);
        }
        if(Force || New.MaterialBounds()!=Old.MaterialBounds())
            Mat.SetVectorParameterValue(TEXT("MeadowTrailBox"),New.MaterialBounds());
        if(Force || Old.Radius!=New.Radius)
            Mat.SetScalarParameterValue(TEXT("MeadowTrailRadius"),New.Radius);
    }

    void FollowPlayer(UWorld& World,UMaterialInstanceDynamic& Mat,const FSettings& Style,FVector Eye,bool Force)
    {
        FVector Contact;
        const FVector* Feet=nullptr;
        if(World.IsGameWorld() && Style.Trample>0.f && Style.TrampleRadius>0.f)
        {
            const auto* PC=World.GetFirstPlayerController();
            const auto* Player=PC && PC->IsLocalController() ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
            const auto* Movement=IsValid(Player) ? Player->GetCharacterMovement() : nullptr;
            if(IsValid(Movement) && Movement->IsMovingOnGround())
            {
                Contact=Movement->GetActorFeetLocation();
                Feet=&Contact;
            }
        }
        TrailParameters(Mat,Style,Eye,Feet,World.GetTimeSeconds(),Force);
    }

    static bool IsFinite(const FSettings& S)
    {
        return FMath::IsFinite(S.Density) && FMath::IsFinite(S.HeightScale) &&
               FMath::IsFinite(S.Autumn) && FMath::IsFinite(S.Snow) &&
               FMath::IsFinite(S.Wind) && FMath::IsFinite(S.Wetness) &&
               FMath::IsFinite(S.Trample) && FMath::IsFinite(S.TrampleRadius) && FMath::IsFinite(S.Recovery);
    }

    bool Update(FVector WorldEye,const FSettings& Settings,FString& Error) override
    {
        check(IsInGameThread());
        Error.Reset();
        AActor* Terrain=Owner.Get();
        auto* Root=Terrain?Terrain->GetRootComponent():nullptr;
        if(!Terrain || Terrain->IsActorBeingDestroyed() || !IsValid(Root) || Root->IsBeingDestroyed() || !Root->IsRegistered() ||
           !Terrain->GetWorld() || Terrain->GetWorld()->bIsTearingDown)
        {
            Error=TEXT("草甸所在的地形不可用。");
            return false;
        }
        if(!Settings.bVisible)
        {
            Hide();
            return true;
        }
        const FVector Eye=Terrain->GetActorTransform().InverseTransformPosition(WorldEye);
        if(Eye.ContainsNaN() || !IsFinite(Settings))
        {
            Error=TEXT("草甸的视点或显示参数无效。");
            return false;
        }
        const FSurvey& Field=Data.Get();
        const FVector2D Hi=Field.Origin+FVector2D(Field.Count.X-1,Field.Count.Y-1)*Field.Step;
        if(Eye.X<Field.Origin.X-9000. || Eye.X>Hi.X+9000. ||
           Eye.Y<Field.Origin.Y-9000. || Eye.Y>Hi.Y+9000. || FMath::Abs(Eye.Z)>1.1e7)
        {
            Hide(Eye.X<Field.Origin.X-15000. || Eye.X>Hi.X+15000. ||
                 Eye.Y<Field.Origin.Y-15000. || Eye.Y>Hi.Y+15000. || FMath::Abs(Eye.Z)>1.1e7);
            return true;
        }

        const double Snap=Settings.bEditing?120.:36.;
        const FVector LocalEye=Eye.GridSnap(Snap);
        FWindow Next(Field,LocalEye);
        const bool Upload=bRebind || !Resident.IsSet() || Next.Corner!=Resident->Corner;
        if(!Upload)
        {
            Next.Bounds=Resident->Bounds;
            if(Measured && Measured->Corner==Next.Corner && !Next.Bounds.IsInsideOrOn(Measured->Bounds))
                Next.Bounds+=Measured->Bounds.ExpandBy(1400.);
        }
        else if(Measured.IsSet() && Next.Corner==Measured->Corner)Next.Bounds=Measured->Bounds;
        else
        {
            if(!Next.Measure(Field))
            {
                Error=TEXT("草甸范围内的地形高程无效。");
                return false;
            }
            Measured=Next;
        }
        // The render bounds include a margin for a rapidly growing peak.
        // Culling uses the actual support and must shrink again on cancel.
        auto Active=Measured && Measured->Corner==Next.Corner?Measured->Bounds:Next.Bounds;
        if(Extra.IsValid)
        {
            Active+=Extra;
            if(!Next.Bounds.IsInsideOrOn(Extra))Next.Bounds+=Extra.ExpandBy(2400.);
        }
        const double Distance2=Active.ComputeSquaredDistanceToPoint(LocalEye);
        if(Distance2>FMath::Square(9000.))
        {
            Hide(Distance2>FMath::Square(15000.));
            return true;
        }
        HiddenSince=-1.;
        uint32 Flags=(Settings.bEditing?1u:0u) | (Settings.bStones?2u:0u) |
                     (Settings.bFlowers?4u:0u) | (Settings.bFerns?8u:0u);
        // The primitive remains at this local origin over all camera moves.
        // Only the small relative offsets enter the float vertex stream.
        const FVector2D Mid=(Field.Origin+Hi)*.5;
        const FVector Anchor(FMath::GridSnap(Mid.X,12800.),FMath::GridSnap(Mid.Y,12800.),0.);
        const FHeader Header{
            FVector4f(float(Next.Origin.X-Anchor.X),float(Next.Origin.Y-Anchor.Y),Field.Step,0.f),
            uint32(Next.Count.X), uint32(Next.Count.Y), uint32(Field.Seed), Flags,
            FVector4f(FVector3f(LocalEye-Anchor),FMath::Clamp(Settings.Density,0.f,2.f)),
            FVector4f(FMath::Clamp(Settings.HeightScale,0.f,2.f),FMath::Clamp(Settings.Autumn,0.f,1.f),
                      FMath::Clamp(Settings.Snow,0.f,1.f),0.f),
            int32(Anchor.X),int32(Anchor.Y),Field.StoneSeed,0};
        if(auto* Existing=Mesh.Get(); Existing &&
           (Existing->IsBeingDestroyed() || Existing->GetAttachParent()!=Root || Existing->GetWorld()!=Terrain->GetWorld()))
            Detach();
        auto* C=Mesh.Get();
        auto* Mat=Material.Get();
        const bool NewMesh=!C || !Mat;
        if(NewMesh)
        {
            UMaterialInterface* Source=Library.Acquire(Program,Error);
            if(!Source)return false;
            Mat=UMaterialInstanceDynamic::Create(Source,Terrain);
            if(!Mat)
            {
                Error=TEXT("无法实例化草甸材质。");
                return false;
            }
            Mat->SetFlags(MeshFlags);
        }
        const bool Expand=!Upload && !Resident->Bounds.IsInsideOrOn(Next.Bounds);
        if(Upload || !Dirty.IsEmpty() || !Submitted.IsSet() || Header!=Submitted.GetValue())
        {
            TArray<FDreamPipelineInvocation> Steps;
            auto& Call=Steps.AddDefaulted_GetRef();
            Call.Trigger=TEXT("init");
            if(Upload && !Next.Upload(Field,Call,Error))return false;
            if(!Stamp(Call,Next,Upload,Error))return false;
            auto& Info=Call.Uploads.AddDefaulted_GetRef();
            Info.Name=TEXT("Header");
            Info.Bytes.Append(reinterpret_cast<const uint8*>(&Header),sizeof(Header));
            if(!Program.ExecuteBatch(MoveTemp(Steps),Error))return false;
            bRebind=false;Dirty=FIntRect(0,0,0,0);
            Submitted=Header;
            Resident=Next;
#if WITH_DEV_AUTOMATION_TESTS
            ++Dispatches;
            if(Upload)++Uploads;
#endif
        }

        if(NewMesh || Settings.Wind!=Prior.Wind || Settings.Autumn!=Prior.Autumn ||
           Settings.Snow!=Prior.Snow || Settings.Wetness!=Prior.Wetness)
        {
            Mat->SetScalarParameterValue(TEXT("MeadowWind"),FMath::Clamp(Settings.Wind,0.f,2.f));
            Mat->SetScalarParameterValue(TEXT("MeadowAutumn"),FMath::Clamp(Settings.Autumn,0.f,1.f));
            Mat->SetScalarParameterValue(TEXT("MeadowWetness"),FMath::Clamp(Settings.Wetness,0.f,1.f));
            Mat->SetScalarParameterValue(TEXT("MeadowSnow"),FMath::Clamp(Settings.Snow,0.f,1.f));
        }
        FollowPlayer(*Terrain->GetWorld(),*Mat,Settings,WorldEye,NewMesh);
        Prior=Settings;
        if(NewMesh)
        {
            if(!C)
            {
                C=NewObject<UDreamTriangleMeshComponent>(Terrain,NAME_None,MeshFlags);
                C->SetupAttachment(Terrain->GetRootComponent());
                C->SetRelativeLocation(Anchor);
                C->ComponentTags.Add(TEXT("DreamMeadow"));
#if WITH_EDITOR
                C->bSelectable=false;
#endif
            }
            C->SetMaterial(0,Mat);
            Mesh=C;
            Material=Mat;
        }
        if(NewMesh || Upload || Expand)
            C->SetMeshSource(Program.GetRenderState(),Program.GetPlan()->TriangleMeshOutputs[0],
                             MaxVertices,MaxIndices,Next.Bounds.ShiftBy(-Anchor));
        if(!C->IsRegistered())C->RegisterComponent();
        if(!C->IsRegistered())
        {
            Error=TEXT("草甸组件无法注册到当前场景。");
            Detach();
            return false;
        }
        if(!C->IsVisible())C->SetVisibility(true);
        return true;
    }
};

class FProvider final : public IProvider
{
public:
    TSharedPtr<IDisplay> Create(AActor& Terrain,TSharedRef<const FSurvey> Survey,FString& Error) const override
    {
        check(IsInGameThread());
        Error.Reset();
        const FIntPoint Size=Survey->Count;
        if(Size.X<2 || Size.Y<2 || Size.X>32768 || Size.Y>32768 ||
           int64(Size.X)*Size.Y!=Survey->Samples.Num() || Survey->Origin.ContainsNaN() ||
           Survey->Origin.GetAbsMax()>2.e7 || !FMath::IsFinite(Survey->Step) ||
           Survey->Step<50.f || Survey->Step>1000.f || FMath::Max(Size.X,Size.Y)*Survey->Step>1.e7f)
        {
            Error=TEXT("草甸需要完整且等间距的地形采样，格距 50 到 1000 厘米。");
            return nullptr;
        }
        return MakeShared<FDisplay>(Terrain,MoveTemp(Survey));
    }
};

static FProvider Provider;
void Register() { IModularFeatures::Get().RegisterModularFeature(IProvider::Feature(),&Provider); }
void Unregister()
{
    IModularFeatures::Get().UnregisterModularFeature(IProvider::Feature(),&Provider);
    Library=FMeadowLibrary();
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
namespace MeadowTests
{
static TSharedRef<FSurvey> MakeField(int32 Side, float Step)
{
    auto Field=MakeShared<FSurvey>();
    Field->Step=Step;
    Field->Count=FIntPoint(Side,Side);
    Field->Origin=FVector2D(-.5*(Side-1)*Step);
    Field->Seed=951;
    Field->Samples.SetNum(Side*Side);
    for(int32 Y=0;Y<Side;++Y)
        for(int32 X=0;X<Side;++X)
        {
            auto& S=Field->Samples[X+Y*Side];
            S.Height=float((X*13+Y*7)%9)-4.f;
            S.Grass=1.f;
            S.Wetness=X<Side/2?.85f:.34f;
            S.Forest=X<Side/2?.93f:.09f;
            S.Sediment=.6f;
            S.Soil=.82f;
        }
    return Field;
}

static float HeightAt(const FSurvey& Field, FVector2D XY)
{
    const FVector2D UV=(XY-Field.Origin)/Field.Step;
    const int32 X=FMath::Clamp(FMath::FloorToInt(UV.X),0,Field.Count.X-2);
    const int32 Y=FMath::Clamp(FMath::FloorToInt(UV.Y),0,Field.Count.Y-2);
    const double U=UV.X-X,V=UV.Y-Y;
    const auto K=[&](int32 I,int32 J){return Field.Samples[X+I+(Y+J)*Field.Count.X].Height;};
    if(U+V<=1.)return float(K(0,0)*(1.-U-V)+K(1,0)*U+K(0,1)*V);
    return float(K(1,1)*(U+V-1.)+K(1,0)*(1.-V)+K(0,1)*(1.-U));
}

struct FCapture
{
    TArray<FVector4f> Points;
    TArray<FVector4f> Normals;
    TArray<uint32> Faces;

    bool Read(FDisplay& View,FString& Error)
    {
        auto* Mesh=View.Mesh.Get();
        if(!Mesh || !Mesh->IsRegistered() || !Mesh->ComponentHasTag(TEXT("DreamMeadow")) ||
           Mesh->GetCollisionEnabled()!=ECollisionEnabled::NoCollision || !Mesh->HasAllFlags(MeshFlags))
        {
            Error=TEXT("Meadow source component is missing or not transient and visual only");
            return false;
        }
        TArray<uint8> Bytes;
        auto Copy=[&](FName Key,int32 Count,auto& Out)
        {
            if(!View.Program.SnapshotSync(Key,Bytes,Error))return false;
            const int64 Len=int64(Count)*sizeof(Out[0]);
            if(Count<0 || Len>Bytes.Num())return false;
            Out.SetNumUninitialized(Count);
            if(Len>0)FMemory::Memcpy(Out.GetData(),Bytes.GetData(),Len);
            return true;
        };
        auto Draw=Mesh->InspectDrawArgs();
        if(Draw.Num()!=5 || Draw[0]%3!=0 || Draw[0]<0 || Draw[0]>MaxIndices || Draw[1]!=1 ||
           Draw[2]!=0 || Draw[3]!=0 || Draw[4]!=0)
        {
            Error=TEXT("Meadow indirect draw is invalid");
            return false;
        }
        if(!Copy(TEXT("Indices"),Draw[0],Faces))return false;
        uint32 Vertices=0;
        for(uint32 Index:Faces)
        {
            if(Index>=uint32(MaxVertices))
            {
                Error=TEXT("Meadow face outside its vertex range");
                return false;
            }
            Vertices=FMath::Max(Vertices,Index+1u);
        }
        if(!Copy(TEXT("Positions"),int32(Vertices),Points) || !Copy(TEXT("Normals"),int32(Vertices),Normals))return false;
        for(int32 I=0;I<Points.Num();++I)
        {
            const auto& P0=Points[I];
            const auto& N0=Normals[I];
            if(P0.ContainsNaN() || N0.ContainsNaN() || P0.W<0.f || P0.W>=11.f || N0.W<0.f || N0.W>1.01f ||
               FMath::Abs(FVector3f(N0.X,N0.Y,N0.Z).SizeSquared()-1.f)>.004f)
            {
                Error=FString::Printf(TEXT("Meadow invalid packed vertex %d"),I);
                return false;
            }
        }
        return true;
    }
};
} // namespace MeadowTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHighlandMeadowTrail,"DreamWorkshop.Highlands.MeadowTrail",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FHighlandMeadowTrail::RunTest(const FString&)
{
    FMeadowLibrary Unavailable;
    FString Status;
    Unavailable.Defer(TEXT("not ready"),20.);
    TestTrue(TEXT("Missing shader reports the cached error without compiling once per actor"),
             Unavailable.Deferred(Status,21.) && Status==TEXT("not ready") && !Unavailable.Deferred(Status,29.));
    FFootPath Track;
    FSettings Style;
    Style.Trample=.82f;
    Style.TrampleRadius=62.f;
    Style.Recovery=1.3f;
    const FVector Start(12800000.,-200000.,144.);
    const FVector Eye=Start+FVector(0.,0.,170.);
    FVector Feet=Start;
    Track.Advance(Style,Eye,&Feet,10.);
    TestTrue(TEXT("Single contact does not connect to world origin"),
             Track.Visible.Count==1 && Track.Visible.MaterialPoint(5)==Track.Visible.MaterialPoint(0) &&
             Track.Visible.MaterialPoint(0).A==Style.Trample && Track.Visible.Radius==62.f);
    for(int32 I=1;I<=90;++I)
    {
        Feet=Start+FVector(5.*I,0.,0.);
        Track.Advance(Style,Eye,&Feet,10.+I/60.);
    }
    const FTrail Trail=Track.Visible;
    if(!TestTrue(TEXT("Running retains a bounded strip of recent contacts"),
                 Trail.Count>=4 && Trail.Count<=FTrail::Capacity && Trail.Points[0].World==Feet &&
                 Trail.Bounds.Max.X==Feet.X+62. && Trail.Bounds.Min.Y==Feet.Y-62.))return false;
    for(int32 I=1;I<Trail.Count;++I)
        TestTrue(TEXT("The trail weakens with age"),Trail.Points[I].Strength<Trail.Points[I-1].Strength);

    Track.Advance(Style,Eye,nullptr,12.15);
    TestTrue(TEXT("Unloaded blades recover continuously"),
             Track.Visible.Count>0 && Track.Visible.Points[0].Strength>.3f && Track.Visible.Points[0].Strength<.51f);
    Track.Advance(Style,Eye,nullptr,12.86);
    TestTrue(TEXT("Recovered trail has empty bounds and zero pressure"),
             Track.Visible.Count==0 && !Track.Visible.Bounds.bIsValid &&
             Track.Visible.MaterialPoint(0)==FLinearColor::Transparent);
    Track.Advance(Style,Eye,&Feet,13.);
    Feet+=FVector(50.,0.,0.);
    Track.Advance(Style,Eye,&Feet,13.1);
    Track.Advance(Style,Eye,nullptr,13.2);
    Track.Advance(Style,Eye,&Feet,13.3);
    TestEqual(TEXT("Landing starts a new stroke"),Track.Visible.Count,1);
    Feet+=FVector(510.,0.,0.);
    Track.Advance(Style,Eye,&Feet,13.4);
    TestEqual(TEXT("Teleporting leaves no spurious line"),Track.Visible.Count,1);
    Track.Advance(Style,Eye+FVector(0.,0.,3100.),&Feet,13.5);
    TestEqual(TEXT("Far observer does not maintain near grass interaction"),Track.Visible.Count,0);
    Track.Advance(Style,Eye,&Feet,13.6);
    Style.Trample=0.f;
    Track.Advance(Style,Eye,&Feet,13.7);
    TestEqual(TEXT("Disabling contact clears pressure immediately"),Track.Visible.Count,0);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHighlandMeadowGPU,"DreamWorkshop.Highlands.MeadowGPU",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)

bool FHighlandMeadowGPU::RunTest(const FString&)
{
    auto* World=GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
    if(!TestNotNull(TEXT("Editor world"),World) || !TestNotNull(TEXT("Meadow provider"),IProvider::Get()))return false;
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags=RF_Transient;
    auto* Terrain=World->SpawnActor<AActor>(AActor::StaticClass(),FTransform::Identity,Spawn);
    if(!TestNotNull(TEXT("Transient meadow host"),Terrain))return false;
    ON_SCOPE_EXIT{Terrain->Destroy();};
    Terrain->SetRootComponent(NewObject<USceneComponent>(Terrain,NAME_None,RF_Transient));
    Terrain->GetRootComponent()->RegisterComponent();
    Terrain->SetActorLocation(FVector(320000.,-115200.,260.));
    const FVector Eye=Terrain->GetActorLocation()+FVector(0.,0.,151.);
    FString Error;
    FSettings Settings;
    Settings.bFerns=Settings.bFlowers=Settings.bStones=false;
    auto Small=MeadowTests::MakeField(11,70.f);
    for(int32 I=0;I<Small->Samples.Num();++I)
    {
        auto& S=Small->Samples[I];
        if(I%11<3)S.bCleared=true;
        S.Water=S.Height+(I%11>=7?60.f:-2.f);
    }
    auto Show=StaticCastSharedPtr<FDisplay>(Provider.Create(*Terrain, Small, Error));
    if(!Show.IsValid() || !Show->Update(Eye+FVector(0.,0.,30000.),Settings,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Overhead editor view does not load the pipeline, component or terrain buffer"),
             !Show->Program.GetPlan() && !Show->Mesh.IsValid() && !Show->Uploads);
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    MeadowTests::FCapture First;
    if(!First.Read(*Show,Error)){AddError(Error);return false;}
    if(!TestTrue(TEXT("Fine blades are curved five-vertex fans"),
                 First.Points.Num()>=500 && First.Points.Num()%5==0 &&
                 First.Points.Num()/5*9==First.Faces.Num()))return false;
    for(int32 I=0;I<First.Points.Num();I+=5)
    {
        const FVector4f Root=(First.Points[I]+First.Points[I+1])*.5f;
        const float H=MeadowTests::HeightAt(*Small,FVector2D(Root.X,Root.Y));
        if(Root.X< -187.f || Root.X>95.f || Root.Z>=H+.01f || H-Root.Z>1.36f ||
           First.Points[I+4].Z<=H || First.Normals[I].W!=0.f || First.Normals[I+4].W!=1.f)
        {
            AddError(FString::Printf(TEXT("Blade %d planted outside its allowed terrain triangle"),I/5));
            return false;
        }
    }
    Settings.Wind=.24f;
    Settings.Wetness=.66f;
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Weather-only shading reused the topology"),Show->Dispatches==1 && Show->Uploads==1);
    auto* MeadowMat=Show->Material.Get();
    if(!TestNotNull(TEXT("Meadow material"),MeadowMat))return false;
    FVector Feet=Terrain->GetActorLocation();
    Show->TrailParameters(*MeadowMat,Settings,Eye,&Feet,100.,false);
    Feet+=FVector(52.,0.,0.);
    Show->TrailParameters(*MeadowMat,Settings,Eye,&Feet,100.11,false);
    TestTrue(TEXT("Wind and foot pressure coexist on the same mesh"),
             Show->GetTrail().Count==2 && Show->Dispatches==1 && Show->Uploads==1 &&
             MeadowMat->K2_GetScalarParameterValue(TEXT("MeadowWind"))==Settings.Wind &&
             MeadowMat->K2_GetScalarParameterValue(TEXT("MeadowTrailRadius"))==Settings.TrampleRadius &&
             MeadowMat->K2_GetVectorParameterValue(TEXT("MeadowTrail0"))==Show->GetTrail().MaterialPoint(0) &&
             MeadowMat->K2_GetVectorParameterValue(TEXT("MeadowTrail5"))==Show->GetTrail().MaterialPoint(5) &&
             MeadowMat->K2_GetVectorParameterValue(TEXT("MeadowTrailBox"))==Show->GetTrail().MaterialBounds());
    Settings.Trample=0.f;
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Foot pressure switch changes only material uniforms"),
             !Show->GetTrail().Count && Show->Dispatches==1 &&
             MeadowMat->K2_GetScalarParameterValue(TEXT("MeadowTrailRadius"))==0.f);
    if(!Show->Update(Eye+FVector(36.,0.,0.),Settings,Error)){AddError(Error);return false;}
    MeadowTests::FCapture Next;
    if(!Next.Read(*Show,Error)){AddError(Error);return false;}
    TestTrue(TEXT("World-space jitter stable across an observer cell"),First.Points==Next.Points &&
             First.Normals==Next.Normals && First.Faces==Next.Faces && Show->Dispatches==2 && Show->Uploads==1);
    {
        const auto OriginalMesh=Show->Mesh;
        const auto State=Show->Program.GetRenderState();
        const FIntRect Rect(2,1,9,10);
        auto Paint=[&](int X,int Y,FSample& Cell)
        {
            Cell=Small->Samples[X+Y*11];
            Cell.Height+=430.f;
            Cell.Water+=430.f;
        };
        if(!TestTrue(TEXT("Accept live patch"),Show->Sculpt(Rect,Paint)) ||
           !Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
        MeadowTests::FCapture Up;
        if(!Up.Read(*Show,Error)){AddError(Error);return false;}
        TestTrue(TEXT("Raised roots on the resident geometry"),Up.Points.ContainsByPredicate(
            [](const FVector4f& P){return P.Z>390.f;}) && OriginalMesh==Show->Mesh &&
            State==Show->Program.GetRenderState() && Show->Uploads==1);
        if(!Show->Sculpt(Rect,[&](int X,int Y,FSample& Cell)
        {
            Paint(X,Y,Cell);Cell.Water=Cell.Height+300.f;
        }) || !Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
        auto Flood=Show->Mesh->InspectDrawArgs();
        TestTrue(TEXT("Flooded ground cannot keep the new growth"),Flood.Num()==5 && Flood[0]<Up.Faces.Num());
        if(!Show->Sculpt(FIntRect(0,0,0,0),Paint)||!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
        MeadowTests::FCapture Restored;
        if(!Restored.Read(*Show,Error)){AddError(Error);return false;}
        TestTrue(TEXT("Clearing the gesture restores exactly the original grass"),Restored.Points==First.Points &&
            First.Normals==Restored.Normals && First.Faces==Restored.Faces && Show->Uploads==1);
        AddInfo(FString::Printf(TEXT("Live patch %d samples, triangles %d -> %d -> %d, %d full upload"),
            Rect.Area(),Up.Faces.Num()/3,Flood.Num()?int(Flood[0])/3:-1,Restored.Faces.Num()/3,Show->Uploads));
    }
    const auto* SharedCode=Show->Program.GetPlan();
    {
        const FVector Overview=Eye+FVector(0.,0.,11600.);
        auto OriginalState=Show->Program.GetRenderState();
        if(!Show->Update(Overview,Settings,Error)){AddError(Error);return false;}
        TestTrue(TEXT("Brief overview keeps the crop ready"),Show->Resident.IsSet() && !Show->Mesh->IsVisible());
        Show->HiddenSince=FPlatformTime::Seconds()-1.;
        if(!Show->Update(Overview,Settings,Error)){AddError(Error);return false;}
        TestTrue(TEXT("Long overview drops both component and display references to the GPU crop"),
                 !Show->Resident.IsSet() && !Show->Submitted.IsSet() && !Show->Mesh->GetMeshSource().State.IsValid() &&
                 OriginalState!=Show->Program.GetRenderState() && SharedCode==Show->Program.GetPlan());
    }
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    MeadowTests::FCapture Back;
    if(!Back.Read(*Show,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Returning from an overview restores the same meadow"),Show->Mesh->IsVisible() &&
             Show->Uploads==2 && Back.Points==First.Points && Back.Normals==First.Normals && Back.Faces==First.Faces);
    if(!Show->Update(Eye+FVector(23000.,0.,0.),Settings,Error)){AddError(Error);return false;}
    TestFalse(TEXT("Teleporting far off this terrain retires its buffers immediately"),Show->Resident.IsSet());
    Settings.bVisible=false;
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    TestFalse(TEXT("Hide does not erase the plant recipe"),Show->Mesh->IsVisible());
    Settings.bVisible=true;
    Settings.Density=0.f;
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    const auto Empty=Show->Mesh->InspectDrawArgs();
    TestTrue(TEXT("Zero grass and no stones gives no indices"),Empty.Num()==5 && Empty[0]==0);
    const auto Old=Show->Mesh;
    Show.Reset();
    TestTrue(TEXT("Release detaches the old component"),!Old.IsValid() || !Old->IsRegistered());
    TestTrue(TEXT("Immutable code survives a gap between previews"),
             Library.Template.IsSet() && Library.Template->GetPlan()==SharedCode);
    const auto EmptyGrid=MakeShared<FSurvey>();
    TestFalse(TEXT("Malformed grids rejected"),Provider.Create(*Terrain,EmptyGrid,Error).IsValid());

    // A user can turn vegetation off or reroll it without moving any scree.
    // Far from the map origin the primitive's local vertices must stay small.
    const FVector Offset(12800000.,-12800000.,0.);
    Settings=FSettings();
    Settings.Density=0.f;
    TArray<FVector4f> Rocks;
    for(int32 Pass=0;Pass<3;++Pass)
    {
        auto Plot=MeadowTests::MakeField(11,70.f);
        Plot->Origin+=FVector2D(Offset.X,Offset.Y);
        Plot->Seed=Pass==0?421:387;
        Plot->StoneSeed=Pass==2?310:203;
        for(auto& Sample:Plot->Samples)
        {
            Sample.Rock=.66f;
            Sample.Sediment=1.f;
            Sample.Grass=.27f;
        }
        Show=StaticCastSharedPtr<FDisplay>(Provider.Create(*Terrain,Plot,Error));
        if(!Show.IsValid() || !Show->Update(Eye+Offset,Settings,Error)){AddError(Error);return false;}
        MeadowTests::FCapture Stones;
        if(!Stones.Read(*Show,Error)){AddError(Error);return false;}
        TestTrue(TEXT("Distant local terrain patch has a stable high-precision anchor"),
                 Show->Mesh->GetRelativeLocation().Equals(Offset,.01));
        TestTrue(TEXT("Density zero leaves only the small bevelled stones"),
                 Stones.Points.Num()>0 && Stones.Points.Num()%13==0 && Stones.Points.Num()/13*54==Stones.Faces.Num() &&
                 !Stones.Points.ContainsByPredicate([](const FVector4f& V){
                     return V.W<7.f || V.W>=8.f || FMath::Abs(V.X)>370.f || FMath::Abs(V.Y)>370.f;
                 }));
        if(Pass==0)Rocks=MoveTemp(Stones.Points);
        else if(Pass==1)TestTrue(TEXT("Plant seed leaves the stones intact"),Rocks==Stones.Points);
        else TestTrue(TEXT("Stone seed rerolls the stones"),Rocks!=Stones.Points);
        Show.Reset();
    }

    auto Lawn=MeadowTests::MakeField(11,70.f);
    for(auto& Sample:Lawn->Samples)Sample.bMown=true;
    Settings=FSettings();
    Show=StaticCastSharedPtr<FDisplay>(Provider.Create(*Terrain,Lawn,Error));
    if(!Show.IsValid() || !Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    MeadowTests::FCapture Stubble;
    if(!Stubble.Read(*Show,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Mown patches produce only short grass, without pebbles, ferns or flowers"),
             Stubble.Points.Num()>0 && !Stubble.Points.ContainsByPredicate([](const FVector4f& V){
                 return V.W<9.f || V.W>=10.f || V.Z>22.f;
             }));
    Show.Reset();

    auto Large=MeadowTests::MakeField(553,50.f);
    Settings=FSettings();
    Show=StaticCastSharedPtr<FDisplay>(Provider.Create(*Terrain,Large,Error));
    if(!Show.IsValid() || !Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    MeadowTests::FCapture Full;
    if(!Full.Read(*Show,Error)){AddError(Error);return false;}
    bool Meadow=false,Stems=false,Petals=false,Chips=false,Seeds=false,Far=false;
    int32 FarLeaves=0,FernLeaves=0,BroadLeaves=0,WildHerbs=0;
    for(const auto& V:Full.Points)
    {
        const int32 Part=FMath::FloorToInt(V.W);
        Meadow|=Part==0;
        Stems|=Part==1;
        if(Part==2)
        {
            if(V.W<2.38f)++FernLeaves;
            else if(V.W<2.60f)++BroadLeaves;
            else ++WildHerbs;
        }
        Petals|=Part>=3 && Part<=6;
        Chips|=Part==7;
        Seeds|=Part==8;
        Far|=Part==10 && V.X>6600.f;
        if(Part==10)++FarLeaves;
    }
    TestTrue(TEXT("Ground, stems, blossoms, seed heads, woodland, scree and distant tufts all present"),
             Meadow && Stems && Petals && Chips && Seeds && Far && FarLeaves%6==0);
    TestTrue(TEXT("Shade ferns, open rosettes and branching herbs have complete geometry"),
             FernLeaves>0 && FernLeaves%92==0 && BroadLeaves>0 && BroadLeaves%45==0 &&
             WildHerbs>0 && WildHerbs%87==0);
    AddInfo(FString::Printf(TEXT("Meadow GPU, %d vertices and %d triangles"),Full.Points.Num(),Full.Faces.Num()/3));
    AddInfo(FString::Printf(TEXT("Understory, %d ferns, %d broadleaf rosettes, %d wild herbs, %d far tufts"),
             FernLeaves/92,BroadLeaves/45,WildHerbs/87,FarLeaves/6));
    Settings.Snow=1.f;
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    const auto Winter=Show->Mesh->InspectDrawArgs();
    TestTrue(TEXT("Snow buries most blades without loading another crop"),
             Winter.Num()==5 && Winter[0]>0 && Winter[0]<Full.Faces.Num()/2 && Show->Uploads==1);
    Settings.Snow=0.f;
    Settings.bEditing=true;
    if(!Show->Update(Eye,Settings,Error)){AddError(Error);return false;}
    const auto Draft=Show->Mesh->InspectDrawArgs();
    TestTrue(TEXT("Sculpt draft thins the same crop"),Draft.Num()==5 && Draft[0]>0 &&
             Draft[0]<Full.Faces.Num() && Show->Uploads==1);
    if(!Show->Update(Eye+FVector(5100,0,0),Settings,Error)){AddError(Error);return false;}
    TestTrue(TEXT("Crossing the 48 m window brought a new crop"),Show->Uploads==2 && Show->Resident->Corner.X==41);
    Show.Reset();
    return !HasAnyErrors();
}
#endif

} // namespace DreamMeadow
#endif
