#include "DreamMedievalTown.h"
#include "TownTrafficRoutes.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#if WITH_EDITOR
#include "Editor.h"
#include "EditorModeManager.h"
#include "ScopedTransaction.h"
#endif

namespace
{
const FName Streams[] = {TEXT("HouseSites"), TEXT("WallSites"), TEXT("RoadSites"), TEXT("StructureSites"), TEXT("PlantSites")};

int32 StreamFor(ETownSiteKind Kind)
{
    switch (Kind)
    {
    case ETownSiteKind::House: return 0;
    case ETownSiteKind::Wall: return 1;
    case ETownSiteKind::Road: case ETownSiteKind::Bridge: return 2;
    case ETownSiteKind::Tree: case ETownSiteKind::Grass: case ETownSiteKind::Flowers: return 4;
    default: return 3;
    }
}

bool OnMap(FVector2D P)
{
    return !P.ContainsNaN() && FMath::Max(FMath::Abs(P.X), FMath::Abs(P.Y)) <= MedievalTown::HalfExtent;
}
double BrushSurface(FVector2D P)
{
    const double Bed=MedievalTown::GroundZ(P.X,P.Y);
    return MedievalTown::IsWater(P) ? FMath::Max(Bed,MedievalTown::WaterLevel) : Bed;
}
void Remember(TArray<TArray<FTownStroke>>& Stack, const TArray<FTownStroke>& Strokes)
{
    if (Stack.Num() >= 48) Stack.RemoveAt(0);
    Stack.Add(Strokes);
}
int32 NextStrokeId(int32 Proposed, bool bMarketLayout)
{
    if (bMarketLayout && (Proposed == FTownTrafficRoutes::MainBridge || Proposed == FTownTrafficRoutes::BypassBridge))
        return FTownTrafficRoutes::BypassBridge + 1;
    return Proposed;
}
}

ADreamMedievalTown::ADreamMedievalTown()
{
    PipelineFile = TEXT("plugin:MedievalTown.dcomp");
    bRunSimulation = false;
    LocalBoundsExtent = FVector(5000,5000,3000);
    Strokes = MedievalTown::DemoStrokes();
}
double ADreamMedievalTown::TerrainHeight(FVector2D P) { return MedievalTown::GroundZ(P.X,P.Y); }
double ADreamMedievalTown::RiverCenterX(double Y) { return MedievalTown::RiverX(Y); }
double ADreamMedievalTown::RiverWidthAt(double Y) { return MedievalTown::RiverHalfWidth(Y); }
bool ADreamMedievalTown::IsRiver(FVector2D P) { return MedievalTown::IsWater(P); }
bool ADreamMedievalTown::IsForest(FVector2D P) { return MedievalTown::IsForest(P); }
FVector ADreamMedievalTown::GroundWorld(FVector2D P, double Above) const
{
    return GetActorTransform().TransformPosition(FVector(P, BrushSurface(P) + Above));
}

bool ADreamMedievalTown::GatherSceneInputs(const FDreamPipelinePlan& Plan, FDreamPipelineInvocation& Call, bool bFull, FString& Error)
{
    // The editable strokes are the source of truth. The cached records are disposable between sessions.
    if (!bTownDirty && !bFull)
    {
        if (Call.Changed.Contains(TEXT("VineGrowth"))) Call.Spans.Add(Streams[1], FIntPoint(0, PreviousSites[1].Num()));
        return true;
    }
    TArray<FTownStroke> Model = Strokes;
    if (bDrawing && Draft.Points.Num() >= 2) Model.Add(Draft);
    TArray<FTownSite> Sites;
    FTownRoadNetwork Network;
    MedievalTown::Build(Model, Sites, &Network);
    TArray<FTownSite> Groups[5];
    for (const FTownSite& Site : Sites) Groups[StreamFor(ETownSiteKind(int32(Site.A.W)))].Add(Site);
    for (int32 I=0; I<5; ++I)
    {
        const auto* Resource = Plan.FindResource(Streams[I]);
        if (!Resource || Resource->Life != EDreamResourceLife::Input || Resource->Stride != sizeof(FTownSite)
            || Groups[I].Num() > Resource->Capacity)
        {
            Error = FString::Printf(TEXT("%s needs %d town records at 64 bytes each; declared capacity %d."),
                *Streams[I].ToString(), Groups[I].Num(), Resource ? Resource->Capacity : 0);
            return false;
        }
    }
    TArray<int32> Degree;
    Degree.SetNumZeroed(Network.Nodes.Num());
    for (auto Edge : Network.Edges) { ++Degree[Edge.X]; ++Degree[Edge.Y]; }
    RoadJunctions = 0;
    for (int32 Count : Degree) if (Count >= 3) ++RoadJunctions;
    for (int32 I=0; I<5; ++I)
    {
        auto& Next = Groups[I];
        const auto& Old = PreviousSites[I];
        // Stable order keeps an unrelated edit from shuffling every record in a stream.
        Next.StableSort([](const FTownSite& A, const FTownSite& B)
        {
            if (A.D.Y != B.D.Y) return A.D.Y < B.D.Y;
            if (A.A.W != B.A.W) return A.A.W < B.A.W;
            if (A.D.Z != B.D.Z) return A.D.Z < B.D.Z;
            return A.D.W < B.D.W;
        });
        int32 First = 0;
        int32 End = FMath::Min(FMath::Max(Old.Num(), Next.Num()), Plan.FindResource(Streams[I])->Capacity);
        auto Same = [&](int32 K){ return Old.IsValidIndex(K) && Next.IsValidIndex(K)
            && FMemory::Memcmp(&Old[K], &Next[K], sizeof(FTownSite)) == 0; };
        if (!bFull)
        {
            while (First < End && Same(First)) ++First;
            while (End > First && Same(End-1)) --End;
        }
        Call.Spans.Add(Streams[I], FIntPoint(First,End-First));
        if (End > First)
        {
            auto& Up = Call.Uploads.AddDefaulted_GetRef();
            Up.Name = Streams[I];
            Up.FirstElement = First;
            Up.Bytes.SetNumZeroed((End-First)*sizeof(FTownSite));
            const int32 Live = FMath::Min(End,Next.Num())-First;
            if (Live>0) FMemory::Memcpy(Up.Bytes.GetData(), Next.GetData()+First, Live*sizeof(FTownSite));
            Call.Changed.Add(Streams[I]);
        }
        PreviousSites[I] = MoveTemp(Next);
    }
    if (Call.Changed.Contains(TEXT("VineGrowth")))
    {
        auto& Span = Call.Spans.FindChecked(Streams[1]);
        Span = FIntPoint(0,FMath::Max(Span.X+Span.Y,PreviousSites[1].Num()));
    }
    if (RoadRevision == 0 || RoadNetwork.Nodes != Network.Nodes ||
        RoadNetwork.Heights != Network.Heights || RoadNetwork.Edges != Network.Edges)
    {
        RoadNetwork = MoveTemp(Network);
        RoadRevision = RoadRevision == MAX_int32 ? 1 : RoadRevision + 1;
    }
    bTownDirty=false;
    return true;
}

bool ADreamMedievalTown::RayToTerrain(const FVector& Origin, const FVector& Direction, FVector2D& XY) const
{
    const auto& Transform = GetActorTransform();
    const FVector O=Transform.InverseTransformPosition(Origin), D=Transform.InverseTransformVector(Direction).GetSafeNormal();
    if (D.IsNearlyZero()) return false;
    double Near=0, Far=1.e12;
    const FVector Limits(MedievalTown::HalfExtent,MedievalTown::HalfExtent,2500);
    for (int Axis=0; Axis<3; ++Axis)
    {
        if (FMath::Abs(D[Axis]) < 1.e-9) { if (FMath::Abs(O[Axis]) > Limits[Axis]) return false; continue; }
        const double A=(-Limits[Axis]-O[Axis])/D[Axis], B=(Limits[Axis]-O[Axis])/D[Axis];
        Near=FMath::Max(Near,FMath::Min(A,B)); Far=FMath::Min(Far,FMath::Max(A,B));
    }
    if (Near>=Far) return false;
    auto HeightDiff=[&](double T){ const FVector P=O+T*D; return P.Z-BrushSurface(FVector2D(P)); };
    double Last=Near, H=HeightDiff(Near);
    while (Last<Far)
    {
        const double T=FMath::Min(Last+60.,Far), Next=HeightDiff(T);
        if (H>=0 && Next<=0)
        {
            double L=Last,R=T;
            for (int I=0;I<14;++I) { const double M=(L+R)*0.5; if (HeightDiff(M)>0) L=M; else R=M; }
            XY=FVector2D(O+R*D); return true;
        }
        Last=T; H=Next;
    }
    return false;
}

void ADreamMedievalTown::ChooseBrush(ETownBrush Kind)
{
    CancelTownStroke(); bSelectionTool=false; Brush=Kind;
}
bool ADreamMedievalTown::BeginTownStroke(ETownBrush Kind, FVector2D P)
{
    if (!OnMap(P) || bDrawing) return false;
    Draft=FTownStroke(); Draft.Brush=Kind; Draft.Windows=NewWindows; Draft.FoundationHeight=NewFoundationHeight;
    Draft.Id=1;
    for (const auto& S:Strokes) Draft.Id=FMath::Max(Draft.Id,S.Id+1);
    Draft.Id=NextStrokeId(Draft.Id,bMarketLayout);
    Draft.Points.Add(P); bDrawing=true; LastPreviewTime=0; BrushMessage.Reset();
    return true;
}
void ADreamMedievalTown::ExtendTownStroke(FVector2D P)
{
    if (!bDrawing || !OnMap(P) || FVector2D::Distance(Draft.Points.Last(),P)<45.) return;
    Draft.Points.Add(P);
    const double Now=FPlatformTime::Seconds();
    if (Now-LastPreviewTime >= .10) { bTownDirty=true; LastPreviewTime=Now; }
}
void ADreamMedievalTown::CancelTownStroke()
{
    if (bDrawing) { bDrawing=false; Draft=FTownStroke(); bTownDirty=true; }
}
bool ADreamMedievalTown::FinishTownStroke()
{
    if (!bDrawing) return false;
    bDrawing=false; bTownDirty=true;
    if (Draft.Points.Num()<2) { BrushMessage=TEXT("Drag to draw a segment."); return false; }
    auto Next=Strokes; Next.Add(Draft);
    const bool Ok=Commit(MoveTemp(Next));
    if (Ok) SelectedId=Draft.Id;
    Draft=FTownStroke();
    return Ok;
}
bool ADreamMedievalTown::Commit(TArray<FTownStroke> Next)
{
    auto Before=Strokes;
#if WITH_EDITOR
    TUniquePtr<FScopedTransaction> Transaction;
    if (GetWorld() && !GetWorld()->IsGameWorld())
    {
        Transaction=MakeUnique<FScopedTransaction>(NSLOCTEXT("DreamTown","Edit","Edit town stroke"));
        Modify();
    }
#endif
    Strokes=MoveTemp(Next); bTownDirty=true;
    if (!UpdateInputs())
    {
        const FString Reason=LastError;
        Strokes=MoveTemp(Before); bTownDirty=true; UpdateInputs(true);
        BrushMessage=Reason;
#if WITH_EDITOR
        if (Transaction) Transaction->Cancel();
#endif
        return false;
    }
    if (GetWorld()->IsGameWorld()) { Remember(UndoStack,Before); RedoStack.Reset(); }
    BrushMessage.Reset();
    return true;
}
const FTownStroke* ADreamMedievalTown::Selected() const
{
    return Strokes.FindByPredicate([&](const FTownStroke& S){return S.Id==SelectedId;});
}
bool ADreamMedievalTown::SelectTownStroke(FVector2D P)
{
    double Best=320.0; SelectedId=INDEX_NONE;
    for (const auto& S:Strokes) for (int J=1;J<S.Points.Num();++J)
    {
        const FVector2D A=S.Points[J-1], Diff=S.Points[J]-A;
        const double T=FMath::Clamp(FVector2D::DotProduct(P-A,Diff)/FMath::Max(1.e-9,Diff.SizeSquared()),0.,1.);
        const double Dist=FVector2D::Distance(P,A+T*Diff);
        if (Dist<Best) { SelectedId=S.Id; Best=Dist; }
    }
    return SelectedId!=INDEX_NONE;
}
bool ADreamMedievalTown::SetHouseRow(int32 Windows, float Height)
{
    auto Next=Strokes;
    for (auto& S:Next) if (S.Id==SelectedId && S.Brush==ETownBrush::Houses)
    {
        S.Windows=FMath::Clamp(Windows,0,8); S.FoundationHeight=FMath::Clamp(Height,0.f,240.f);
        return Commit(MoveTemp(Next));
    }
    return false;
}
bool ADreamMedievalTown::InstallMarketLayout()
{
    if (!Commit(FTownTrafficRoutes::MarketStrokes())) return false;
    bMarketLayout = true;
    SelectedId = INDEX_NONE;
    return true;
}

bool ADreamMedievalTown::SetMarketBridgeOpen(int32 BridgeId, bool bOpen)
{
    if (!bMarketLayout || (BridgeId != FTownTrafficRoutes::MainBridge && BridgeId != FTownTrafficRoutes::BypassBridge))
        return false;
    const auto Matches = [BridgeId](const FTownStroke& S) { return S.Id == BridgeId; };
    const FTownStroke* Existing = Strokes.FindByPredicate(Matches);
    if (Existing && Existing->Brush != ETownBrush::Road) return false;
    if (bOpen == (Existing != nullptr)) return true;

    auto Next = Strokes;
    if (bOpen)
    {
        const auto Layout = FTownTrafficRoutes::MarketStrokes();
        const auto* Bridge = Layout.FindByPredicate(Matches);
        // Restore the original evaluation order, keeping any streets drawn by the player.
        const int32 At = Next.IndexOfByPredicate([BridgeId](const FTownStroke& S){ return S.Id > BridgeId; });
        Next.Insert(*Bridge, At == INDEX_NONE ? Next.Num() : At);
    }
    else Next.RemoveAll(Matches);
    if (!Commit(MoveTemp(Next))) return false;
    if (!bOpen && SelectedId == BridgeId) SelectedId = INDEX_NONE;
    return true;
}
bool ADreamMedievalTown::DeleteSelectedStroke()
{
    auto Next=Strokes;
    if (!Next.RemoveAll([&](const FTownStroke& S){ return S.Id==SelectedId; })) return false;
    if (!Commit(MoveTemp(Next))) return false;
    SelectedId=INDEX_NONE; return true;
}
bool ADreamMedievalTown::Restore(TArray<TArray<FTownStroke>>& From,TArray<TArray<FTownStroke>>& To)
{
    if (From.IsEmpty()) return false;
    CancelTownStroke();
    auto Before=MoveTemp(Strokes);
    Strokes=From.Last(); bTownDirty=true;
    if (!UpdateInputs())
    {
        const FString Reason=LastError;
        Strokes=MoveTemp(Before); bTownDirty=true; UpdateInputs(true); BrushMessage=Reason;
        return false;
    }
    From.Pop(); Remember(To,Before);
    BrushMessage.Reset();
    if (!Selected()) SelectedId=INDEX_NONE;
    return true;
}
bool ADreamMedievalTown::UndoTownEdit() { return Restore(UndoStack,RedoStack); }
bool ADreamMedievalTown::RedoTownEdit() { return Restore(RedoStack,UndoStack); }
bool ADreamMedievalTown::BrushShortcut(FKey Key)
{
    if (Key==EKeys::One) ChooseBrush(ETownBrush::Road);
    else if (Key==EKeys::Two) ChooseBrush(ETownBrush::Wall);
    else if (Key==EKeys::Three) ChooseBrush(ETownBrush::Houses);
    else if (Key==EKeys::Four) { CancelTownStroke(); bSelectionTool=true; }
    else if (Key==EKeys::Delete) DeleteSelectedStroke();
    else if (Key==EKeys::LeftBracket || Key==EKeys::RightBracket || Key==EKeys::Hyphen || Key==EKeys::Equals)
    {
        if (const auto* S=Selected()) SetHouseRow(S->Windows+int32(Key==EKeys::RightBracket)-int32(Key==EKeys::LeftBracket),
            S->FoundationHeight+25.f*(int32(Key==EKeys::Equals)-int32(Key==EKeys::Hyphen)));
    }
    else return false;
    return true;
}
void ADreamMedievalTown::DrawBrush(const TOptional<FVector2D>& Hover) const
{
    if (bSelectionTool)
    {
        // A road may relocate a dwelling. Show the editable stroke even when generated roofs move off it.
        for (const FTownStroke& Stroke:Strokes)
        {
            if (Stroke.Id==SelectedId) continue;
            const FColor Ink = Stroke.Brush==ETownBrush::Houses ? FColor(121,220,168) :
                Stroke.Brush==ETownBrush::Wall ? FColor(149,192,231) : FColor(255,197,139);
            for (int I=1; I<Stroke.Points.Num(); ++I)
                DrawDebugLine(GetWorld(),GroundWorld(Stroke.Points[I-1],14),GroundWorld(Stroke.Points[I],14),Ink,false,0,1,1);
        }
    }
    const auto* S=bDrawing?&Draft:(bSelectionTool?Selected():nullptr);
    if (S) for (int I=1;I<S->Points.Num();++I)
        DrawDebugLine(GetWorld(),GroundWorld(S->Points[I-1],14),GroundWorld(S->Points[I],14),FColor(255,211,96),false,0,1,2);
    if (Hover.IsSet()) DrawDebugCircle(GetWorld(),GroundWorld(*Hover,12),bSelectionTool?80:46,28,FColor(255,218,120),false,0,1,2,
        GetActorForwardVector(),GetActorRightVector(),false);
}
void ADreamMedievalTown::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    bTownDirty=true;
}
#if WITH_EDITOR
void ADreamMedievalTown::StartTownBrush()
{
    if (GEditor && !GetWorld()->IsGameWorld()) GLevelEditorModeTools().ActivateMode(TEXT("EM_DreamTown"));
}
void ADreamMedievalTown::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    bTownDirty=true;
    int32 Next=1;
    for (const auto& S:Strokes) Next=FMath::Max(Next,S.Id+1);
    TSet<int32> Ids;
    for (auto& S:Strokes)
    {
        if (S.Id<=0 || Ids.Contains(S.Id)) { Next=NextStrokeId(Next,bMarketLayout); S.Id=Next++; }
        Ids.Add(S.Id);
    }
    Super::PostEditChangeProperty(Event);
}
void ADreamMedievalTown::PostEditUndo()
{
    CancelTownStroke(); bTownDirty=true;
    if (!Selected()) SelectedId=INDEX_NONE;
    Super::PostEditUndo();
}
#endif
