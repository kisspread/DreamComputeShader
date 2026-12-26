#include "DreamGround.h"
#include "DreamComputeSources.h"

#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ObjectSaveContext.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Misc/Change.h"
#include "Misc/ITransaction.h"
#include "ScopedTransaction.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogDreamGround, Log, All);

// The transaction enters the undo stack when the mouse is released. Its small rectangle is
// populated when the ordered readback arrives, so a quick Ctrl+Z targets this exact stroke.
struct FDreamStrokeDelta
{
    FIntRect Rect;
    int32 GridSize = 0;
    TArray<FVector2f> Before;
    TArray<FVector2f> After;
    bool bSettled = false;
};

#if WITH_EDITOR
class FDreamStrokeUndo final : public FCommandChange
{
public:
    explicit FDreamStrokeUndo(TSharedRef<FDreamStrokeDelta> InDelta) : Delta(MoveTemp(InDelta)) {}
    virtual void Revert(UObject* Object) override { Restore(Object, false); }
    virtual void Apply(UObject* Object) override { Restore(Object, true); }
    virtual bool HasExpired(UObject* Object) const override { return Delta->bSettled && Delta->After.IsEmpty(); }
    virtual FString ToString() const override { return TEXT("Dream Ground Brush Stroke"); }
    virtual SIZE_T GetSize() const override { return sizeof(*this) + 2ull * Delta->Rect.Area() * sizeof(FVector2f); }

private:
    void Restore(UObject* Object, bool bForward)
    {
        ADreamGround* Ground = CastChecked<ADreamGround>(Object);
        if (Ground->OutstandingSnapshots) Ground->GPU.FinishReadbacks();
        if (Ground->GridSize == Delta->GridSize && !Delta->After.IsEmpty())
        {
            Ground->WriteCells(Delta->Rect, bForward ? Delta->After : Delta->Before);
        }
        // PostEditUndo rebinds and uploads the restored CPU grid once all records are applied.
    }
    TSharedRef<FDreamStrokeDelta> Delta;
};
#endif

namespace
{
const TCHAR* DefaultBrushPath = TEXT("Brushes/Ground.hlsl");
const TCHAR* DefaultMaterialPath = TEXT("/DreamComputeShader/Materials/M_DreamGround.M_DreamGround");

bool ClipSlab(double Origin, double Direction, double Low, double High, double& Enter, double& Exit)
{
    if (FMath::Abs(Direction) < UE_DOUBLE_SMALL_NUMBER)
    {
        return Origin >= Low && Origin <= High;
    }
    const double T0 = (Low - Origin) / Direction;
    const double T1 = (High - Origin) / Direction;
    Enter = FMath::Max(Enter, FMath::Min(T0, T1));
    Exit = FMath::Min(Exit, FMath::Max(T0, T1));
    return Exit >= Enter;
}

FVector2f SampleGrid(const TArray<FVector2f>& Grid, int32 Side, float X, float Y)
{
    const int32 X0 = FMath::Clamp(FMath::FloorToInt(X), 0, Side-2);
    const int32 Y0 = FMath::Clamp(FMath::FloorToInt(Y), 0, Side-2);
    const float FracX = FMath::Clamp(X - X0, 0.f, 1.f);
    const float FracY = FMath::Clamp(Y - Y0, 0.f, 1.f);
    const int32 A = X0 + Side * Y0;
    const FVector2f B = Grid[A+1];
    const FVector2f C = Grid[A+Side];
    if (FracX + FracY <= 1.f)
    {
        return Grid[A] * (1.f - FracX - FracY) + B * FracX + C * FracY;
    }
    return Grid[A+Side+1] * (FracX + FracY - 1.f) + B * (1.f - FracY) + C * (1.f - FracX);
}
}

ADreamGround::ADreamGround()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    GroundMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("GroundMesh"));
    SetRootComponent(GroundMesh);
    GroundMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    GroundMesh->SetCanEverAffectNavigation(false);
    GroundMesh->bCastDynamicShadow = true;
}

void ADreamGround::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    EnsureGround();
}

void ADreamGround::PostRegisterAllComponents()
{
    Super::PostRegisterAllComponents();
    EnsureGround();
}

void ADreamGround::InvalidateWork()
{
    ++Epoch;
    bStrokeOpen = false;
    bHasDabs = false;
    bPreviewStroke = false;
    PendingDabs.Reset();
    OutstandingSnapshots = 0;
}

void ADreamGround::EnsureGround()
{
    if (IsTemplate() || !GetWorld() || !GroundMesh || !GroundMesh->IsRegistered()) return;
    GridSize = FMath::Clamp(GridSize, 2, 1025);
    CellSize = FMath::Max(CellSize, 0.1f);
    const int32 Count = GridSize * GridSize;
    bool bNeedsUpload = false;
    if (Cells.Num() != Count)
    {
        InvalidateWork();
        TArray<FVector2f> Old = MoveTemp(Cells);
        const int32 OldSize = FMath::RoundToInt(FMath::Sqrt(static_cast<double>(Old.Num())));
        Cells.SetNumZeroed(Count);
        if (OldSize >= 2 && OldSize * OldSize == Old.Num())
        {
            const float Scale = static_cast<float>(OldSize-1) / (GridSize-1);
            for (int32 Y = 0; Y < GridSize; ++Y)
                for (int32 X = 0; X < GridSize; ++X)
                    Cells[Y*GridSize+X] = SampleGrid(Old, OldSize, X*Scale, Y*Scale);
        }
        bNeedsUpload = true;
    }

    if (BuiltGridSize != GridSize || BuiltCellSize != CellSize || GroundMesh->GetNumSections() == 0)
    {
        UpdateHeightRange();
        BuildGrid();
        BuiltGridSize = GridSize;
        BuiltCellSize = CellSize;
    }
    if (!FApp::CanEverRender()) return;
    if (!Surface || Surface->SizeX != GridSize || Surface->SizeY != GridSize)
    {
        Surface = NewObject<UTextureRenderTarget2D>(this, NAME_None, RF_Transient);
        Surface->bCanCreateUAV = true;
        Surface->bAutoGenerateMips = false;
        Surface->ClearColor = FLinearColor::Black;
        Surface->AddressX = TA_Clamp;
        Surface->AddressY = TA_Clamp;
        Surface->Filter = TF_Bilinear;
        Surface->InitCustomFormat(GridSize, GridSize, PF_A32B32G32R32F, true);
        Surface->UpdateResourceImmediate(true);
        bNeedsUpload = true;
    }
    if (bNeedsUpload) GPU.Upload(Surface, GridSize, Cells);

    UMaterialInterface* Parent = GroundMaterial;
    if (!Parent)
    {
        Parent = BoundMaterial.Get();
        if (!Parent || Parent->GetPathName() != DefaultMaterialPath)
            Parent = LoadObject<UMaterialInterface>(nullptr, DefaultMaterialPath, nullptr, LOAD_NoWarn);
    }
    if (Parent && (BoundMaterial != Parent || !GroundMID))
    {
        BoundMaterial = Parent;
        GroundMID = UMaterialInstanceDynamic::Create(Parent, this);
        GroundMID->SetFlags(RF_Transient);
    }
    if (GroundMID)
    {
        GroundMID->SetTextureParameterValue(TEXT("DreamSurface"), Surface);
        GroundMID->SetScalarParameterValue(TEXT("DreamCellSize"), CellSize);
        GroundMID->SetScalarParameterValue(TEXT("DreamGridSize"), GridSize);
        GroundMesh->SetMaterial(0, GroundMID);
    }
}

void ADreamGround::BuildGrid()
{
    FProcMeshSection Section;
    const double Half = (GridSize-1) * CellSize * 0.5;
    Section.ProcVertexBuffer.SetNum(GridSize * GridSize);
    for (int32 Y = 0; Y < GridSize; ++Y)
    {
        for (int32 X = 0; X < GridSize; ++X)
        {
            FProcMeshVertex& Vertex = Section.ProcVertexBuffer[Y*GridSize+X];
            Vertex.Position = FVector(X*CellSize-Half, Y*CellSize-Half, 0);
            Vertex.Normal = FVector::UpVector;
            Vertex.UV0 = FVector2D((X+0.5)/GridSize, (Y+0.5)/GridSize);
            Vertex.Color = FColor::White;
        }
    }
    Section.ProcIndexBuffer.Reserve((GridSize-1)*(GridSize-1)*6);
    for (int32 Y = 0; Y < GridSize-1; ++Y)
    {
        for (int32 X = 0; X < GridSize-1; ++X)
        {
            const uint32 A = Y*GridSize+X, B = A+1, C = A+GridSize, D = C+1;
            Section.ProcIndexBuffer.Append({A,C,B,B,C,D});
        }
    }
    const double ZExtent = FMath::Max(10000., 2. * FMath::Max(FMath::Abs(MinHeight), FMath::Abs(MaxHeight)));
    Section.SectionLocalBox = FBox(FVector(-Half,-Half,-ZExtent), FVector(Half,Half,ZExtent));
    Section.bEnableCollision = false;
    GroundMesh->SetProcMeshSection(0, Section);
}

void ADreamGround::UpdateHeightRange()
{
    MinHeight = MaxHeight = 0;
    for (const FVector2f& Cell : Cells)
    {
        MinHeight = FMath::Min(MinHeight, Cell.X);
        MaxHeight = FMath::Max(MaxHeight, Cell.X);
    }
}

FString ADreamGround::BrushPath() const
{
    return DreamCompute::Sources::Resolve(BrushFile);
}

bool ADreamGround::ReloadBrush()
{
    return UpdateBrush(true);
}

bool ADreamGround::UpdateBrush(bool bForceCompile)
{
    const FString Path = BrushPath();
    if (FPaths::GetExtension(Path).Equals(DreamCompute::Sources::PipelineExtension, ESearchCase::IgnoreCase))
    {
        FString Error;
        if (!GPU.LoadPipelineFile(Path, Error))
        {
            if (Error != LastBrushError) UE_LOG(LogDreamGround, Warning, TEXT("%s"), *Error);
            LastBrushError = Error;
            return false;
        }
        LastLoadedPath = Path;
        LastBrushError.Reset();
        bHaveProgram = true;
        return true;
    }
    IFileManager& Files = IFileManager::Get();
    if (BrushFile == DefaultBrushPath && !Files.FileExists(*Path))
    {
        if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader")))
        {
            const FString Source = FPaths::Combine(Plugin->GetBaseDir(), DefaultBrushPath);
            Files.MakeDirectory(*FPaths::GetPath(Path), true);
            Files.Copy(*Path, *Source, false);
        }
    }
    // Compare the same snapshot that we compile: same-size edits can share a file timestamp.
    FString Source;
    const bool bReadable = FFileHelper::LoadFileToString(Source, *Path);
    if (!bForceCompile && LastLoadedPath == Path && bReadable == bLastSourceReadable &&
        Source.Equals(LastAttemptedSource, ESearchCase::CaseSensitive))
        return bHaveProgram && LastBrushError.IsEmpty();
    LastLoadedPath = Path;
    LastAttemptedSource = MoveTemp(Source);
    bLastSourceReadable = bReadable;
    FString Error;
    if (!bReadable) Error = FString::Printf(TEXT("Cannot read brush file: %s"), *Path);
    if (!bReadable || !GPU.LoadBrushSource(LastAttemptedSource, Path, Error))
    {
        LastBrushError = Error;
        UE_LOG(LogDreamGround, Warning, TEXT("Dream brush %s: %s"), *Path, *Error);
        return false;
    }
    LastBrushError.Reset();
    bHaveProgram = true;
    return true;
}

bool ADreamGround::BeginStroke()
{
    if (bStrokeOpen) return false;
    EnsureGround();
    if (!Surface) return false;
    UpdateBrush(false);
    if (!bHaveProgram) return false;
    if (BrushMode == EDreamBrushMode::Flatten && OutstandingSnapshots > 0) GPU.FinishReadbacks();
    bStrokeOpen = true;
    bHasDabs = false;
    bPreviewStroke = false;
    return true;
}

bool ADreamGround::BeginPreviewStroke()
{
    if (!BeginStroke()) return false;
    bPreviewStroke = true;
    return true;
}

void ADreamGround::CancelStroke()
{
    if (!bStrokeOpen) return;
    bStrokeOpen = bPreviewStroke = false;
    PendingDabs.Reset();
    if (!bHasDabs) return;
    bHasDabs = false;
    // Only released strokes have readbacks. Finish them before restoring the CPU grid, or
    // a very quick Esc on the next stroke can undo a previous, already committed stroke.
    if (OutstandingSnapshots > 0) GPU.FinishReadbacks();
    if (Surface && !IsActorBeingDestroyed()) GPU.Upload(Surface, GridSize, Cells);
}

void ADreamGround::ApplyDab(FVector WorldPosition)
{
    if (!bStrokeOpen || !Surface || BrushRadius <= 0 || BrushStrength <= 0 || WorldPosition.ContainsNaN()) return;
    const FVector Local = GetActorTransform().InverseTransformPosition(WorldPosition);
    const float HalfCells = (GridSize-1)*0.5f;
    FDreamDab Dab;
    Dab.GridCenter = FVector2f(Local.X/CellSize+HalfCells, Local.Y/CellSize+HalfCells);
    Dab.RadiusCells = BrushRadius/CellSize;
    if (Dab.GridCenter.X + Dab.RadiusCells < 0 || Dab.GridCenter.Y + Dab.RadiusCells < 0 ||
        Dab.GridCenter.X - Dab.RadiusCells > GridSize-1 || Dab.GridCenter.Y - Dab.RadiusCells > GridSize-1) return;
    if (!bHasDabs)
    {
        FlattenHeight = SampleHeightAtGrid(Dab.GridCenter.X, Dab.GridCenter.Y);
        // Save All must visit this level even if it runs before the release/snapshot callback.
        if (!bPreviewStroke) MarkPackageDirty();
    }
    const FIntRect Rect(
        FMath::Clamp(FMath::FloorToInt(Dab.GridCenter.X-Dab.RadiusCells), 0, GridSize),
        FMath::Clamp(FMath::FloorToInt(Dab.GridCenter.Y-Dab.RadiusCells), 0, GridSize),
        FMath::Clamp(FMath::CeilToInt(Dab.GridCenter.X+Dab.RadiusCells)+1, 0, GridSize),
        FMath::Clamp(FMath::CeilToInt(Dab.GridCenter.Y+Dab.RadiusCells)+1, 0, GridSize));
    if (bHasDabs) StrokeRect.Union(Rect);
    else StrokeRect = Rect;
    Dab.TargetHeight = FlattenHeight;
    Dab.Mode = static_cast<int32>(BrushMode);
    const bool bDistance = BrushMode == EDreamBrushMode::Raise || BrushMode == EDreamBrushMode::Lower;
    Dab.Strength = bDistance ? BrushStrength : FMath::Clamp(BrushStrength, 0.f, 1.f);
    PendingDabs.Add(Dab);
    bHasDabs = true;
}

void ADreamGround::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    FlushDabs();
}

void ADreamGround::FlushDabs()
{
    if (Surface && !PendingDabs.IsEmpty())
    {
        GPU.Submit(Surface, GridSize, PendingDabs);
        PendingDabs.Reset();
    }
}

bool ADreamGround::IsBusy() const
{
    return bStrokeOpen || OutstandingSnapshots > 0;
}

void ADreamGround::EndStroke()
{
    if (!bStrokeOpen) return;
    bStrokeOpen = false;
    if (bPreviewStroke && bHasDabs) MarkPackageDirty();
    bPreviewStroke = false;
    if (!bHasDabs) return;
    bHasDabs = false;
    FlushDabs();
    ++OutstandingSnapshots;
    const uint64 Generation = Epoch;
    const FIntRect Rect = StrokeRect;
    TSharedPtr<FDreamStrokeDelta> Delta;
#if WITH_EDITOR
    if (GEditor && GEditor->Trans && GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
    {
        FScopedTransaction Transaction(NSLOCTEXT("DreamGround","Stroke","Dream Ground Brush Stroke"));
        if (GUndo)
        {
            Delta = MakeShared<FDreamStrokeDelta>();
            Delta->Rect = Rect;
            Delta->GridSize = GridSize;
            GUndo->StoreUndo(this, MakeUnique<FDreamStrokeUndo>(Delta.ToSharedRef()));
        }
    }
#endif
    GPU.ReadbackRegion(Surface, GridSize, Rect, [Weak = TWeakObjectPtr<ADreamGround>(this), Generation, Rect, Delta](TArray<FVector2f>&& Snapshot)
    {
        if (ADreamGround* Ground = Weak.Get(); Ground && Ground->Epoch == Generation)
        {
            --Ground->OutstandingSnapshots;
            Ground->AcceptSnapshot(Rect, MoveTemp(Snapshot), Delta);
        }
        if (Delta) Delta->bSettled = true;
    });
}

void ADreamGround::AcceptSnapshot(FIntRect Rect, TArray<FVector2f>&& Snapshot, const TSharedPtr<FDreamStrokeDelta>& Delta)
{
    if (Snapshot.Num() != Rect.Width()*Rect.Height() ||
        Snapshot.ContainsByPredicate([](const FVector2f& Value) { return !FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y); }))
    {
        InvalidateWork();
        GPU.Upload(Surface, GridSize, Cells);
        LastBrushError = TEXT("GPU snapshot was incomplete or contained a non-finite value. Previous committed ground restored.");
        UE_LOG(LogDreamGround, Error, TEXT("%s"), *LastBrushError);
        return;
    }
    bool bChanged = false;
    for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y && !bChanged; ++Y)
    {
        const int32 Src = (Y-Rect.Min.Y)*Rect.Width();
        const int32 Dst = Y*GridSize+Rect.Min.X;
        bChanged = FMemory::Memcmp(Cells.GetData()+Dst, Snapshot.GetData()+Src, Rect.Width()*sizeof(FVector2f)) != 0;
    }
    if (!bChanged) return;
    if (Delta)
    {
        Delta->Before.Reserve(Snapshot.Num());
        for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
            Delta->Before.Append(Cells.GetData() + Y*GridSize + Rect.Min.X, Rect.Width());
    }
    WriteCells(Rect, Snapshot);
    if (Delta) Delta->After = MoveTemp(Snapshot);
    MarkPackageDirty();
}

void ADreamGround::WriteCells(FIntRect Rect, const TArray<FVector2f>& NewValues)
{
    for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
    {
        const int32 Src = (Y-Rect.Min.Y)*Rect.Width();
        const int32 Dst = Y*GridSize+Rect.Min.X;
        FMemory::Memcpy(Cells.GetData()+Dst, NewValues.GetData()+Src, Rect.Width()*sizeof(FVector2f));
    }
    // A conservative slab is sufficient for picking. Keep normal stroke work local.
    for (const FVector2f& Cell : NewValues)
    {
        MinHeight = FMath::Min(MinHeight, Cell.X);
        MaxHeight = FMath::Max(MaxHeight, Cell.X);
    }
    if (GroundMesh)
    {
        const FProcMeshSection* Section = GroundMesh->GetProcMeshSection(0);
        if (Section && (MinHeight < Section->SectionLocalBox.Min.Z || MaxHeight > Section->SectionLocalBox.Max.Z))
            BuildGrid();
    }
}

float ADreamGround::GetHeightAt(int32 X, int32 Y) const
{
    if (X<0 || Y<0 || X>=GridSize || Y>=GridSize || Cells.Num()!=GridSize*GridSize) return 0;
    return Cells[Y*GridSize+X].X;
}

float ADreamGround::GetRoadAt(int32 X, int32 Y) const
{
    if (X<0 || Y<0 || X>=GridSize || Y>=GridSize || Cells.Num()!=GridSize*GridSize) return 0;
    return Cells[Y*GridSize+X].Y;
}

float ADreamGround::SampleHeightAtGrid(float X, float Y) const
{
    return Cells.Num() == GridSize*GridSize ? SampleGrid(Cells, GridSize, X, Y).X : 0.f;
}

#if WITH_EDITOR
void ADreamGround::PreEditChange(FProperty* PropertyAboutToChange)
{
    // Let property transactions and grid resizing see the latest completed stroke.
    // The base class captures its undo snapshot and may unregister our components.
    if (!GIsTransacting && Surface && IsBusy())
    {
        if (bPreviewStroke) CancelStroke();
        else EndStroke();
        if (OutstandingSnapshots > 0) GPU.FinishReadbacks();
    }
    Super::PreEditChange(PropertyAboutToChange);
}

void ADreamGround::PreSave(FObjectPreSaveContext SaveContext)
{
    if (!IsTemplate() && Surface)
    {
        if (bPreviewStroke) CancelStroke();
        else EndStroke();
        if (OutstandingSnapshots > 0) GPU.FinishReadbacks();
    }
    Super::PreSave(SaveContext);
}

void ADreamGround::PostEditUndo()
{
    InvalidateWork();
    Super::PostEditUndo();
    EnsureGround();
    UpdateHeightRange();
    if (Surface && !IsActorBeingDestroyed()) GPU.Upload(Surface, GridSize, Cells);
}
#endif

bool ADreamGround::RaycastGround(const FVector& Origin, const FVector& Dir, FVector& OutHit) const
{
    if (GridSize<2 || CellSize<=0 || Cells.Num()!=GridSize*GridSize || Dir.IsNearlyZero()) return false;
    const FTransform Transform = GetActorTransform();
    const FVector O = Transform.InverseTransformPosition(Origin);
    const FVector D = Transform.InverseTransformVector(Dir.GetSafeNormal());
    const double Half = (GridSize-1)*CellSize*0.5;
    double Enter = 0, Exit = UE_DOUBLE_BIG_NUMBER;
    if (!ClipSlab(O.X,D.X,-Half,Half,Enter,Exit) || !ClipSlab(O.Y,D.Y,-Half,Half,Enter,Exit) ||
        !ClipSlab(O.Z,D.Z, MinHeight-1.,MaxHeight+1.,Enter,Exit)) return false;

    // Walk only grid cells touched by the ray's XY projection (including a straight-down ray).
    const FVector Start = O + D*Enter;
    const FVector End = O + D*Exit;
    int32 X = FMath::Clamp(FMath::FloorToInt((Start.X+Half)/CellSize),0,GridSize-2);
    int32 Y = FMath::Clamp(FMath::FloorToInt((Start.Y+Half)/CellSize),0,GridSize-2);
    const int32 StepX = D.X>0 ? 1 : -1;
    const int32 StepY = D.Y>0 ? 1 : -1;
    const bool MoveX = FMath::Abs(D.X)>=UE_DOUBLE_SMALL_NUMBER;
    const bool MoveY = FMath::Abs(D.Y)>=UE_DOUBLE_SMALL_NUMBER;
    const double DeltaX = MoveX ? CellSize/FMath::Abs(D.X) : UE_DOUBLE_BIG_NUMBER;
    const double DeltaY = MoveY ? CellSize/FMath::Abs(D.Y) : UE_DOUBLE_BIG_NUMBER;
    double NextX = MoveX ? ((X+(StepX>0))*CellSize-Half-O.X)/D.X : UE_DOUBLE_BIG_NUMBER;
    double NextY = MoveY ? ((Y+(StepY>0))*CellSize-Half-O.Y)/D.Y : UE_DOUBLE_BIG_NUMBER;
    while (X>=0 && X<GridSize-1 && Y>=0 && Y<GridSize-1)
    {
        const int32 Index = Y*GridSize+X;
        const double Left = X*CellSize-Half, Bottom = Y*CellSize-Half;
        const FVector A(Left,Bottom,Cells[Index].X), B(Left+CellSize,Bottom,Cells[Index+1].X);
        const FVector C(Left,Bottom+CellSize,Cells[Index+GridSize].X);
        const FVector DCorner(Left+CellSize,Bottom+CellSize,Cells[Index+GridSize+1].X);
        FVector First, Second, Normal;
        const bool bFirst = FMath::SegmentTriangleIntersection(Start,End,A,C,B,First,Normal);
        const bool bSecond = FMath::SegmentTriangleIntersection(Start,End,B,C,DCorner,Second,Normal);
        if (bFirst || bSecond)
        {
            const bool ChooseFirst = bFirst && (!bSecond || FVector::DistSquared(Start,First)<=FVector::DistSquared(Start,Second));
            OutHit = Transform.TransformPosition(ChooseFirst ? First : Second);
            return true;
        }
        if (FMath::Min(NextX,NextY)>Exit) break;
        if (NextX<=NextY) { X += StepX; NextX += DeltaX; }
        else { Y += StepY; NextY += DeltaY; }
    }
    return false;
}

