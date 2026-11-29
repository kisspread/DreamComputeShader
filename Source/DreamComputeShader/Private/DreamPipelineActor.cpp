#include "DreamPipelineActor.h"
#include "DreamInstanceComponent.h"
#include "DreamTriangleMeshComponent.h"
#include "Algo/BinarySearch.h"
#include "Components/InputComponent.h"
#include "Components/SplineComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "SceneView.h"
#include "UnrealClient.h"
#include "UObject/ConstructorHelpers.h"
#include "Widgets/SViewport.h"
#if WITH_EDITOR
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "LevelEditorViewport.h"
#include "Misc/MessageDialog.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"
#endif

namespace
{
FString SourcePath(const FString& File)
{
    FString Relative = File;
    if (Relative.RemoveFromStart(TEXT("plugin:")))
    {
        const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
        return FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Pipelines") / Relative);
    }
    return FPaths::ConvertRelativePathToFull(FPaths::IsRelative(File) ? FPaths::ProjectDir()/File : File);
}

void UploadSlice(FDreamPipelineInvocation& Invocation, FName Name, const TArray<FVector4f>& Source, int32 First, int32 Count)
{
    if (!Count) return;
    FDreamPipelineUpload& Upload = Invocation.Uploads.AddDefaulted_GetRef();
    Upload.Name = Name;
    Upload.FirstElement = First;
    Upload.Bytes.Append(reinterpret_cast<const uint8*>(Source.GetData() + First), Count * sizeof(FVector4f));
}

bool GetHoveredPixel(FViewport* Viewport, const TSharedPtr<SViewport>& Widget, FIntPoint& Pixel)
{
    if (!Viewport || !Widget || !Widget->IsHovered()) return false;
    Viewport->GetMousePos(Pixel);
    return FIntRect(FIntPoint::ZeroValue, Viewport->GetSizeXY()).Contains(Pixel);
}

bool GetCursorRay(UWorld* World, FVector& Origin, FVector& Direction)
{
    if (!World || !FSlateApplication::IsInitialized()) return false;
    const FSlateApplication& Slate = FSlateApplication::Get();
    if (!Slate.IsActive() || Slate.GetActiveModalWindow()) return false;

    FIntPoint Pixel(-1, -1);
    if (World->IsGameWorld())
    {
        UGameViewportClient* Client = World->GetGameViewport();
        if (!Client || !World->GetGameInstance() ||
            !GetHoveredPixel(Client->Viewport, Client->GetGameViewportWidget(), Pixel)) return false;
        if (Client->Viewport->HasMouseCapture() && !Client->Viewport->IsCursorVisible()) return false;
        for (ULocalPlayer* Player : World->GetGameInstance()->GetLocalPlayers())
        {
            FSceneViewProjectionData Projection;
            if (Player && Player->ViewportClient == Client && Player->GetProjectionData(Client->Viewport, Projection) &&
                Projection.GetConstrainedViewRect().Contains(Pixel))
            {
                FSceneView::DeprojectScreenToWorld(FVector2D(Pixel), Projection.GetConstrainedViewRect(),
                    Projection.ComputeViewProjectionMatrix().InverseFast(), Origin, Direction);
                return true;
            }
        }
    }
#if WITH_EDITOR
    else if (World->WorldType == EWorldType::Editor && GEditor && !GEditor->PlayWorld)
    {
        for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
        {
            if (!Client || Client->GetWorld() != World || !Client->IsPerspective() || Client->IsTracking()) continue;
            const TSharedPtr<SEditorViewport> EditorWidget = Client->GetEditorViewportWidget();
            const TSharedPtr<FSceneViewport> Viewport = EditorWidget ? EditorWidget->GetSceneViewport() : nullptr;
            if (!Viewport || Client->Viewport != Viewport.Get() || Viewport->HasMouseCapture() ||
                !GetHoveredPixel(Viewport.Get(), Viewport->GetViewportWidget().Pin(), Pixel)) continue;

            FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(
                Viewport.Get(), Client->GetScene(), Client->EngineShowFlags).SetRealtimeUpdate(Client->IsRealtime()));
            const FSceneView* View = Client->CalcSceneView(&Family);
            if (View && View->UnscaledViewRect.Contains(Pixel))
            {
                View->DeprojectFVector2D(FVector2D(Pixel), Origin, Direction);
                return true;
            }
        }
    }
#endif
    return false;
}

void BindCursorRay(FDreamPipelineInvocation& Invocation, const ADreamPipelineActor& Actor)
{
    static const FName ActiveName(TEXT("CursorActive"));
    double* Active = Invocation.Scalars.Find(ActiveName);
    if (!Active) return;
    *Active = 0;
    FVector WorldOrigin, WorldDirection;
    if (!GetCursorRay(Actor.GetWorld(), WorldOrigin, WorldDirection)) return;

    const FTransform& Transform = Actor.GetActorTransform();
    const FVector Origin = Transform.InverseTransformPosition(WorldOrigin);
    const FVector Direction = Transform.InverseTransformVector(WorldDirection).GetSafeNormal();
    if (Origin.ContainsNaN() || Direction.ContainsNaN() || Direction.IsNearlyZero()) return;
    *Active = 1;
    static const FName Origins[] = {TEXT("CursorX"), TEXT("CursorY"), TEXT("CursorZ")};
    static const FName Directions[] = {TEXT("CursorDirX"), TEXT("CursorDirY"), TEXT("CursorDirZ")};
    for (int Axis = 0; Axis < 3; ++Axis)
    {
        if (double* Param = Invocation.Scalars.Find(Origins[Axis])) *Param = Origin[Axis];
        if (double* Param = Invocation.Scalars.Find(Directions[Axis])) *Param = Direction[Axis];
    }
}
}

ADreamPipelineActor::ADreamPipelineActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    Path = CreateDefaultSubobject<USplineComponent>(TEXT("Path"));
    SetRootComponent(Path);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (Cube.Succeeded()) MeshSlots.Add(TEXT("Default"), Cube.Object);
}

bool ADreamPipelineActor::Fail(const FString& Text)
{
    if (Text != LastError) UE_LOG(LogTemp, Warning, TEXT("Dream pipeline %s: %s"), *GetName(), *Text);
    LastError = Text;
    return false;
}

bool ADreamPipelineActor::FSegmentSignature::Matches(const FSegmentSignature& Other) const
{
    for (int32 K=0; K<4; ++K) if (!Points[K].Equals(Other.Points[K],1.e-8)) return false;
    return Directions[0].Equals(Other.Directions[0],1.e-8) && Directions[1].Equals(Other.Directions[1],1.e-8);
}

FDreamPipelineInvocation ADreamPipelineActor::MakeInvocation(FName Trigger) const
{
    FDreamPipelineInvocation I;
    I.Trigger = Trigger;
    if (const FDreamPipelinePlan* P = GPU.GetPlan())
    {
        for (const auto& Param : P->Params)
        {
            const double* Override = Parameters.Find(Param.Name);
            I.Scalars.Add(Param.Name, Override ? *Override : Param.DefaultValue);
        }
    }
    return I;
}

bool ADreamPipelineActor::Load(bool bReset)
{
    if (IsTemplate() || PipelineFile.IsEmpty() || !FApp::CanEverRender()) return false;
    FDreamPipelinePlan Candidate;
    FString Error;
    if (!DreamPipelineLanguage::CompileFile(SourcePath(PipelineFile), Candidate, Error)) return Fail(Error);
    if (!bReset && !bNeedsInitialization && GPU.GetPlan() && GPU.GetPlan()->ProgramHash == Candidate.ProgramHash && LastSource == PipelineFile)
    {
        LastError.Reset();
        return true;
    }
    const bool bNewState = !GPU.GetPlan() || bReset || bNeedsInitialization;
    const bool bRebindActions = bNewState || Candidate.Actions != GPU.GetPlan()->Actions;
    if (bReset)
    {
        FDreamPipelineGPU Fresh;
        if (!Fresh.LoadPlan(Candidate, Error, true)) return Fail(Error);
        GPU = MoveTemp(Fresh);
    }
    else if (!GPU.LoadPlan(Candidate, Error)) return Fail(Error);
    if (bRebindActions)
    {
        DetachActionPlayer();
        RefreshActionPlayer();
    }
    LastSource = PipelineFile;
    LastError.Reset();
    ++OutputGeneration;
    bFullUpdate = bForceOutputRefresh = true;
    if (bNewState)
    {
        bNeedsInitialization = true;
        StepRemainder = DroppedSimulationSeconds = 0;
        Samples.Reset();
        Tangents.Reset();
        LastOccupiedEnd=0;
        PreviousParameters.Reset();
        auto I = MakeInvocation(TEXT("init"));
        if (!ExecuteWithEvents(I, Error)) return Fail(Error);
        bNeedsInitialization = false;
    }
    return UpdateInputs(true);
}

bool ADreamPipelineActor::ReloadPipeline() { return Load(false); }
bool ADreamPipelineActor::ResetPipeline() { return Load(true); }

bool ADreamPipelineActor::RunCustomEvent(FName Trigger)
{
    if (Trigger==TEXT("init") || Trigger==TEXT("tick") || Trigger==TEXT("changed"))
        return Fail(TEXT("Use ResetPipeline, StepSimulation, or UpdateInputs for lifecycle events."));
    if ((!GPU.GetPlan() || bNeedsInitialization) && !ReloadPipeline()) return false;
    if (!GPU.GetPlan()->Passes.ContainsByPredicate([Trigger](const FDreamPassDecl& P){return P.Trigger==Trigger;}))
        return Fail(TEXT("No pipeline event named ")+Trigger.ToString());
    auto I=MakeInvocation(Trigger);
    FString Error;
    if (!ExecuteWithEvents(I,Error)) return Fail(Error);
    PublishOutputs(I);
    return true;
}

#if WITH_EDITOR
void ADreamPipelineActor::OpenPipelineFile() const
{
    const FString File = SourcePath(PipelineFile);
    const bool bExists = !PipelineFile.IsEmpty() && IFileManager::Get().FileExists(*File);
    if (bExists)
    {
#if PLATFORM_WINDOWS
        const FString Local = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
        const FString Programs = FPlatformMisc::GetEnvironmentVariable(TEXT("ProgramFiles"));
        const FString System = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot"));
        const FString Editors[] = {
            Local / TEXT("Programs/Microsoft VS Code/Code.exe"),
            Programs / TEXT("Microsoft VS Code/Code.exe"),
            System / TEXT("System32/notepad.exe")
        };
        const FString Argument = FString::Printf(TEXT("\"%s\""), *File);
        for (const FString& Editor : Editors)
        {
            if (FPaths::IsRelative(Editor) || !IFileManager::Get().FileExists(*Editor)) continue;
            FProcHandle Handle = FPlatformProcess::CreateProc(*Editor, *Argument, true, false, false, nullptr, 0, nullptr, nullptr);
            if (Handle.IsValid())
            {
                FPlatformProcess::CloseProc(Handle);
                UE_LOG(LogTemp, Display, TEXT("Opened pipeline file %s in %s"), *File, *Editor);
                return;
            }
        }
#else
        if (FPlatformProcess::LaunchFileInDefaultExternalApplication(*File, nullptr, ELaunchVerb::Edit, false)) return;
#endif
    }
    const FText Message = bExists
        ? FText::Format(NSLOCTEXT("DreamPipeline", "NoTextEditor", "Could not launch a text editor for {0}."), FText::FromString(File))
        : FText::Format(NSLOCTEXT("DreamPipeline", "MissingPipeline", "Pipeline file not found: {0}"), FText::FromString(File));
    UE_LOG(LogTemp, Warning, TEXT("%s"), *Message.ToString());
    if (!FApp::IsUnattended()) FMessageDialog::Open(EAppMsgType::Ok, Message);
}
#endif

bool ADreamPipelineActor::RequestNextEvents(FName Channel)
{
    const auto* Plan=GPU.GetPlan();
    if (!Plan || !Plan->EventOutputs.ContainsByPredicate([&](const auto& E){return E.Name==Channel;})) return false;
    RequestedEvents.Add(Channel);
    return true;
}

bool ADreamPipelineActor::ExecuteWithEvents(FDreamPipelineInvocation& I, FString& Error)
{
    const auto& Plan=*GPU.GetPlan();
    if (!BindSimulationResources(Plan, I, Error)) return false;
    for (const auto& E : Plan.EventOutputs)
    {
        if (!OnGPUEvent.IsBound() && !RequestedEvents.Contains(E.Name)) continue;
        const bool bProducer=Plan.Passes.ContainsByPredicate([&](const auto& Pass)
        {
            if (Pass.Trigger!=I.Trigger || (!Pass.Watch.IsEmpty() &&
                !Pass.Watch.ContainsByPredicate([&](FName Key){return I.Changed.Contains(Key);}))) return false;
            const auto* Kernel=Plan.FindKernel(Pass.Kernel);
            return Kernel->Ports.ContainsByPredicate([&](const auto& Port)
            {
                return (Port.Access==EDreamPortAccess::Write || Port.Access==EDreamPortAccess::ReadWrite) &&
                    Pass.Bindings.FindRef(Port.Name)==E.Count;
            });
        });
        if (!bProducer) continue;
        I.Events.Add(E.Name,[Owner=TWeakObjectPtr<ADreamPipelineActor>(this),Generation=OutputGeneration](FDreamPipelineEvents&& Result)
        {
            if (auto* Actor=Owner.Get(); Actor && Actor->OutputGeneration==Generation && !Actor->IsActorBeingDestroyed())
            {
                Actor->LastPacket.Channel=Result.Name;
                Actor->LastPacket.Count=Result.Count;
                Actor->LastPacket.AvailableCount=Result.AvailableCount;
                Actor->LastPacket.Stride=Result.Stride;
                Actor->LastPacket.Error=MoveTemp(Result.Error);
                Actor->LastPacket.Bytes=MoveTemp(Result.Bytes);
                ++Actor->ReceivedPackets;
                Actor->OnGPUEvent.Broadcast(Actor->LastPacket);
            }
        });
    }
    if (!GPU.Execute(I,Error)) return false;
    for (const auto& Pair:I.Events) RequestedEvents.Remove(Pair.Key);
    return true;
}

void ADreamPipelineActor::BindOutputs()
{
    const FDreamPipelinePlan* P = GPU.GetPlan();
    if (!P) return;
    const FVector Extent = LocalBoundsExtent.GetAbs().ComponentMax(FVector(1));
    const FBox Bounds(-Extent, Extent);
    while (DrawComponents.Num() > P->Outputs.Num())
    {
        if (UDreamInstanceComponent* C = DrawComponents.Pop().Get()) C->DestroyComponent();
    }
    DrawComponents.SetNum(P->Outputs.Num());
    for (int32 N = 0; N < P->Outputs.Num(); ++N)
    {
        const auto& Output = P->Outputs[N];
        UDreamInstanceComponent* C = DrawComponents.IsValidIndex(N) ? DrawComponents[N].Get() : nullptr;
        if (!C)
        {
            C = NewObject<UDreamInstanceComponent>(this, NAME_None, RF_Transient | RF_TextExportTransient | RF_DuplicateTransient);
            C->SetupAttachment(Path);
            C->SetMobility(EComponentMobility::Movable);
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            C->SetCanEverAffectNavigation(false);
            DrawComponents[N] = C;
        }
        UStaticMesh* Mesh = MeshSlots.FindRef(Output.Mesh);
        if (!Mesh) Mesh = MeshSlots.FindRef(TEXT("Default"));
        C->SetStaticMesh(Mesh);
        C->SetMaterial(0, MaterialSlots.FindRef(Output.Mesh));
        C->SetInstanceSource(GPU.GetRenderState(), Output.Instances, Output.Count,
            P->FindResource(Output.Instances)->Capacity, Bounds);
        if (!C->IsRegistered()) C->RegisterComponent();
    }
    while (TriangleMeshComponents.Num() > P->TriangleMeshOutputs.Num())
    {
        if (auto* Component = TriangleMeshComponents.Pop().Get()) Component->DestroyComponent();
    }
    TriangleMeshComponents.SetNum(P->TriangleMeshOutputs.Num());
    for (int32 N = 0; N < P->TriangleMeshOutputs.Num(); ++N)
    {
        const auto& Output = P->TriangleMeshOutputs[N];
        auto& Component = TriangleMeshComponents[N];
        if (!Component)
        {
            Component = NewObject<UDreamTriangleMeshComponent>(this, NAME_None,
                RF_Transient | RF_TextExportTransient | RF_DuplicateTransient);
            Component->SetupAttachment(Path);
            Component->SetMobility(EComponentMobility::Movable);
        }
        Component->SetMaterial(0, MaterialSlots.FindRef(Output.Material));
        Component->SetMeshSource(GPU.GetRenderState(), Output, P->FindResource(Output.Positions)->Capacity,
            P->FindResource(Output.Indices)->Capacity, Bounds);
        if (!Component->IsRegistered()) Component->RegisterComponent();
    }
    bForceOutputRefresh = false;
}

void ADreamPipelineActor::PublishOutputs(const FDreamPipelineInvocation& I)
{
    const FDreamPipelinePlan& Plan = *GPU.GetPlan();
    LastWork = I.Trigger.ToString();
    for (const auto& Pass : Plan.Passes)
    {
        if (Pass.Trigger != I.Trigger || (!Pass.Watch.IsEmpty() &&
            !Pass.Watch.ContainsByPredicate([&](FName Key){ return I.Changed.Contains(Key); }))) continue;
        const auto* Kernel = Plan.FindKernel(Pass.Kernel);
        FIntPoint Range(0, MAX_int32);
        if (Pass.Domain.Kind == EDreamDomainKind::Range)
        {
            Range = I.Spans.FindRef(Pass.Domain.Source);
            if (Range.Y <= 0) continue;
            const int32 Before = FMath::Min(Pass.Domain.Expand, Range.X);
            Range.X -= Before;
            Range.Y += Before + Pass.Domain.Expand;
        }
        LastWork += FString::Printf(TEXT("\n%s: %s"), *Pass.Name.ToString(), Range.Y == MAX_int32 ?
            TEXT("GPU count / declared extent") : *FString::Printf(TEXT("[%d,%d)"), Range.X, Range.X+Range.Y));
        for (int32 N = 0; N < Plan.Outputs.Num(); ++N)
        {
            const auto& Output = Plan.Outputs[N];
            for (const auto& Port : Kernel->Ports)
            {
                if (Port.Access != EDreamPortAccess::Write && Port.Access != EDreamPortAccess::ReadWrite) continue;
                const FName Target = Pass.Bindings.FindRef(Port.Name);
                if (Target == Output.Instances || Target == Output.Count)
                {
                    if (Target==Output.Instances)
                    {
                        const int64 Capacity = Plan.FindResource(Output.Instances)->Capacity;
                        const int32 FirstRow = int32(FMath::Min(Capacity, int64(Range.X) * Output.RowsPerSite));
                        const int32 NumRows = int32(FMath::Min(Capacity - FirstRow, int64(Range.Y) * Output.RowsPerSite));
                        DrawComponents[N]->RefreshInstances(FirstRow, NumRows);
                    }
                    else DrawComponents[N]->RefreshInstances(0,0);
                }
            }
        }
    }
}

bool ADreamPipelineActor::UpdateInputs(bool bFull)
{
    const FDreamPipelinePlan* P = GPU.GetPlan();
    if (!P || bNeedsInitialization) return ReloadPipeline();
    bFull |= bFullUpdate;
    auto I = MakeInvocation(TEXT("changed"));
    for (const auto& Pair : I.Scalars)
    {
        const auto* Old = PreviousParameters.Find(Pair.Key);
        if (bFull || !Old || *Old != Pair.Value) I.Changed.Add(Pair.Key);
    }
    const bool bParameterChanged = !I.Changed.IsEmpty();
    const auto* Input = P->FindResource(TEXT("Samples"));
    const auto* Direction = P->FindResource(TEXT("Tangents"));
    const bool bSpline = Input && Direction && Input->Life == EDreamResourceLife::Input &&
        Direction->Life == EDreamResourceLife::Input;
    int32 First = 0, End = 0, Capacity = 0;
    const int32 Slots = FMath::Clamp(SlotsPerSegment, 1, 1024);
    if (bSpline)
    {
        if (Input->ElementType != TEXT("float4") || Direction->ElementType != TEXT("float4") ||
            Input->Capacity != Direction->Capacity) return Fail(TEXT("Spline adapter requires equal float4 Samples / Tangents buffers."));
        Capacity = Input->Capacity;
        const int32 PreviousEnd=LastOccupiedEnd;
        const bool bResample = bFull || LastVersion != Path->GetVersion() ||
            LastSlots != Slots || I.Changed.Contains(TEXT("Spacing"));
        if (bResample)
        {
            const int32 Segments = Path->GetNumberOfSplineSegments();
            if (int64(Segments)*Slots > Capacity) return Fail(TEXT("Spline segments exceed the script's input capacity; increase Samples/Tangents capacity or reduce SlotsPerSegment."));
            const double* SpacingValue = I.Scalars.Find(TEXT("Spacing"));
            const double Spacing = SpacingValue ? *SpacingValue : 60.0;
            if (!(Spacing > 0) || !FMath::IsFinite(Spacing)) return Fail(TEXT("Spacing must be positive and finite."));
            TArray<FVector4f> NewSamples = Samples, NewTangents = Tangents, NewSides = EndpointSides;
            NewSamples.SetNumZeroed(Capacity); NewTangents.SetNumZeroed(Capacity); NewSides.SetNumZeroed(Capacity);
            TArray<FSegmentSignature> NewSignatures;
            NewSignatures.Reserve(Segments);
            for (int32 Segment = 0; Segment < Segments; ++Segment)
            {
                auto Position=[&](double T){return Path->GetLocationAtSplineInputKey(Segment+T,ESplineCoordinateSpace::Local);};
                auto DirectionAt=[&](double T){return Path->GetDirectionAtSplineInputKey(Segment+T,ESplineCoordinateSpace::Local).GetSafeNormal2D();};
                FSegmentSignature& Sig=NewSignatures.AddDefaulted_GetRef();
                for(int32 J=0;J<4;++J) Sig.Points[J]=Position(J/3.);
                Sig.Directions[0]=DirectionAt(0); Sig.Directions[1]=DirectionAt(1);
                if (!bFull && LastSlots==Slots && !I.Changed.Contains(TEXT("Spacing")) &&
                    SegmentsLastSeen.IsValidIndex(Segment) && Sig.Matches(SegmentsLastSeen[Segment])) continue;
                for(int32 K=Segment*Slots; K<(Segment+1)*Slots; ++K)
                    NewSamples[K]=NewTangents[K]=NewSides[K]=FVector4f(0,0,0,0);
                // Segment-local arc table avoids changing distant samples due to roundoff in a cumulative spline distance.
                constexpr int32 Divisions=32;
                TArray<double,TInlineAllocator<Divisions+1>> Distances;
                Distances.Add(0.);
                FVector Previous=Sig.Points[0];
                for(int32 J=1;J<=Divisions;++J)
                {
                    const FVector Point=Position(double(J)/Divisions);
                    Distances.Add(Distances.Last()+FVector::Distance(Point,Previous));
                    Previous=Point;
                }
                const double Length=Distances.Last();
                if (Length <= UE_SMALL_NUMBER) continue;
                const int32 Count = FMath::Min(Slots, FMath::CeilToInt(Length/Spacing));
                auto Key=[&](int32 K)
                {
                    const double D=Length*K/Count;
                    const int32 Hi=FMath::Clamp(Algo::LowerBound(Distances,D),1,Divisions);
                    const double Fraction=(D-Distances[Hi-1])/FMath::Max(1.e-12,Distances[Hi]-Distances[Hi-1]);
                    return (Hi-1+Fraction)/Divisions;
                };
                for (int32 K = 0; K < Count; ++K)
                {
                    const double TStart=Key(K), TEnd=Key(K+1);
                    const FVector A=Position(TStart), B=Position(TEnd);
                    const FVector Delta = B-A, T = Delta.GetSafeNormal();
                    const FVector M = 0.5*(A+B);
                    const int32 Index = Segment*Slots+K;
                    NewSamples[Index] = FVector4f(M.X,M.Y,M.Z,Delta.Length());
                    NewTangents[Index] = FVector4f(T.X,T.Y,T.Z,Delta.Z/FMath::Max(1.,Delta.Size2D()));
                    const FVector T0 = DirectionAt(TStart), T1 = DirectionAt(TEnd);
                    NewSides[Index] = FVector4f(-T0.Y,T0.X,-T1.Y,T1.X);
                }
            }
            for(int32 K=Segments*Slots; K<Capacity; ++K) NewSamples[K]=NewTangents[K]=NewSides[K]=FVector4f(0,0,0,0);
            SegmentsLastSeen=MoveTemp(NewSignatures);
            LastOccupiedEnd=Segments*Slots;
            while (LastOccupiedEnd>0 && NewSamples[LastOccupiedEnd-1].W<=0) --LastOccupiedEnd;
            First = Capacity;
            for (int32 K=0; K<Capacity; ++K)
            {
                if (bFull || !Samples.IsValidIndex(K) || NewSamples[K] != Samples[K] ||
                    NewTangents[K] != Tangents[K] || !EndpointSides.IsValidIndex(K) || NewSides[K] != EndpointSides[K])
                {
                    First = FMath::Min(First, K);
                    End = K+1;
                }
            }
            if (First < End)
            {
                UploadSlice(I,TEXT("Samples"),NewSamples,First,End-First);
                UploadSlice(I,TEXT("Tangents"),NewTangents,First,End-First);
                if (P->FindResource(TEXT("EndpointSides"))) UploadSlice(I,TEXT("EndpointSides"),NewSides,First,End-First);
                if (bFull || Samples.Num()!=Capacity) { Samples=MoveTemp(NewSamples); Tangents=MoveTemp(NewTangents); EndpointSides=MoveTemp(NewSides); }
                else
                {
                    FMemory::Memcpy(Samples.GetData()+First, NewSamples.GetData()+First, (End-First)*sizeof(FVector4f));
                    FMemory::Memcpy(Tangents.GetData()+First, NewTangents.GetData()+First, (End-First)*sizeof(FVector4f));
                    FMemory::Memcpy(EndpointSides.GetData()+First, NewSides.GetData()+First, (End-First)*sizeof(FVector4f));
                }
                I.Changed.Add(TEXT("Path"));
            }
            else First=End=0;
            LastVersion = Path->GetVersion();
            LastSlots = Slots;
        }
        // A scalar change may affect every element of its consuming branch.
        const int32 TouchedEnd=FMath::Max(LastOccupiedEnd,PreviousEnd);
        if (bFull || bParameterChanged) { First=0; End=TouchedEnd; }
        else { End=FMath::Min(End,TouchedEnd); First=FMath::Min(First,End); }
        I.Spans.Add(TEXT("DirtySamples"), FIntPoint(First,End-First));
        const int32 SeamStart = FMath::Max(0, First-1);
        I.Spans.Add(TEXT("DirtySeams"), FIntPoint(SeamStart, End>First ? FMath::Min(Capacity,End+1)-SeamStart : 0));
        I.Spans.Add(TEXT("DirtySuffix"), FIntPoint(First, End>First ? Capacity-First : 0));
        I.Spans.Add(TEXT("AllSamples"), FIntPoint(0, Capacity));
        if (P->FindParam(TEXT("DirtyFirst"))) I.Scalars.Add(TEXT("DirtyFirst"),First);
        if (P->FindParam(TEXT("DirtyEnd"))) I.Scalars.Add(TEXT("DirtyEnd"),End);
        if (P->FindParam(TEXT("SampleLimit"))) I.Scalars.Add(TEXT("SampleLimit"), LastOccupiedEnd);
        if (P->FindParam(TEXT("TouchedLimit"))) I.Scalars.Add(TEXT("TouchedLimit"), TouchedEnd);
    }
    FString Error;
    if (!GatherSceneInputs(*P, I, bFull, Error)) { bFullUpdate = true; return Fail(Error); }
    if (bFull) for (const auto& Pass : P->Passes) for (FName Watch : Pass.Watch) I.Changed.Add(Watch);
    if (bForceOutputRefresh) BindOutputs();
    if (!bFull && I.Changed.IsEmpty()) return true;
    if (!ExecuteWithEvents(I, Error)) { bFullUpdate = true; return Fail(Error); }
    PreviousParameters = MakeInvocation(TEXT("changed")).Scalars;
    bFullUpdate = false;
    PublishOutputs(I);
    return true;
}

void ADreamPipelineActor::DetachActionPlayer()
{
    if (APlayerController* Player = ActionPlayer.Get())
    {
        RemoveTickPrerequisiteActor(Player);
        if (ActionInput) Player->PopInputComponent(ActionInput);
    }
    if (ActionInput) ActionInput->DestroyComponent();
    ActionInput = nullptr;
    ActionPlayer.Reset();
    PendingButtonEvents.Reset();
}

void ADreamPipelineActor::RefreshActionPlayer()
{
    const FDreamPipelinePlan* Plan = GPU.GetPlan();
    if (!Plan || Plan->Actions.IsEmpty() || !HasActorBegunPlay()) return;
    UGameInstance* Game = GetGameInstance();
    APlayerController* Player = Game ? Game->GetFirstLocalPlayerController(GetWorld()) : nullptr;
    if (Player == ActionPlayer.Get() && (Player || !ActionInput)) return;
    DetachActionPlayer();
    if (!Player) return;
    ActionPlayer = Player;
    AddTickPrerequisiteActor(Player);
    ActionInput = NewObject<UInputComponent>(this, NAME_None, RF_Transient);
    ActionInput->RegisterComponent();
    for (const FDreamButtonAction& Action : Plan->Actions)
    {
        if (Action.Mode == EDreamButtonMode::Held) continue;
        const EInputEvent Event = Action.Mode == EDreamButtonMode::Pressed ? IE_Pressed : IE_Released;
        for (FName Key : Action.Keys)
        {
            FInputKeyBinding Binding(FInputChord(FKey(Key)), Event);
            Binding.bConsumeInput = false;
            Binding.KeyDelegate.GetDelegateForManualSet().BindUObject(this, &ADreamPipelineActor::CountButtonEvent, Action.Name);
            ActionInput->KeyBindings.Add(MoveTemp(Binding));
        }
    }
    Player->PushInputComponent(ActionInput);
}

void ADreamPipelineActor::CountButtonEvent(FName Action)
{
    uint32& Count = PendingButtonEvents.FindOrAdd(Action);
    if (Count < MAX_uint32) ++Count;
}

void ADreamPipelineActor::EndPlay(const EEndPlayReason::Type Reason)
{
    DetachActionPlayer();
    Super::EndPlay(Reason);
}

FDreamPipelineInvocation ADreamPipelineActor::MakeTickInvocation(float DeltaSeconds)
{
    auto I = MakeInvocation(TEXT("tick"));
    BindCursorRay(I, *this);
    RefreshActionPlayer();
    if (APlayerController* Player = ActionPlayer.Get())
    {
        for (const FDreamButtonAction& Action : GPU.GetPlan()->Actions)
        {
            I.Scalars.FindChecked(Action.Name) = Action.Mode == EDreamButtonMode::Held
                ? Action.Keys.ContainsByPredicate([Player](FName Key) { return Player->IsInputKeyDown(FKey(Key)); })
                : PendingButtonEvents.FindRef(Action.Name);
        }
    }
    if (GPU.GetPlan()->FindParam(TEXT("DeltaTime"))) I.Scalars.Add(TEXT("DeltaTime"), FMath::Max(0.f, DeltaSeconds));
    return I;
}

bool ADreamPipelineActor::StepSimulation(float DeltaSeconds)
{
    if ((!GPU.GetPlan() || bNeedsInitialization) && !ReloadPipeline()) return false;
    auto I = MakeTickInvocation(DeltaSeconds);
    FString Error;
    if (!ExecuteWithEvents(I,Error)) return Fail(Error);
    PendingButtonEvents.Reset();
    PublishOutputs(I);
    return true;
}

bool ADreamPipelineActor::AdvanceSimulation(float ElapsedSeconds)
{
    if (!FMath::IsFinite(ElapsedSeconds) || ElapsedSeconds<0) return Fail(TEXT("Expected a finite, nonnegative frame delta."));
    if (FixedStepHz<=0) { StepRemainder=0; return StepSimulation(ElapsedSeconds); }
    if ((!GPU.GetPlan() || bNeedsInitialization) && !ReloadPipeline()) return false;
    const double Step=1.0/FMath::Clamp(FixedStepHz,1,480);
    const double Total=StepRemainder+ElapsedSeconds;
    const double Due=FMath::FloorToDouble(Total/Step+1.e-6);
    const int32 Steps=int32(FMath::Min(Due,double(FMath::Clamp(MaxCatchUpSteps,1,32))));
    const double Fraction=FMath::Max(0.,Total-Due*Step);
    DroppedSimulationSeconds+=(Due-Steps)*Step;
    StepRemainder=Fraction+Steps*Step;
    if (!Steps) return true;
    // Event subscriptions and one-shot snapshots preserve their individual submission boundaries.
    if (Steps==1 || OnGPUEvent.IsBound() || !RequestedEvents.IsEmpty())
    {
        for (int32 I=0; I<Steps; ++I)
        {
            if (!StepSimulation(float(Step))) return false;
            StepRemainder=Fraction+(Steps-I-1)*Step;
        }
        return true;
    }
    auto First=MakeTickInvocation(float(Step));
    FString Error;
    if (!BindSimulationResources(*GPU.GetPlan(), First, Error)) return Fail(Error);
    TArray<FDreamPipelineInvocation> Batch;
    Batch.Reserve(Steps);
    Batch.Add(First);
    if (ActionPlayer.IsValid()) for (const auto& Action:GPU.GetPlan()->Actions)
        if (Action.Mode!=EDreamButtonMode::Held) First.Scalars.FindChecked(Action.Name)=0;
    for (int32 I=1; I<Steps; ++I) Batch.Add(First);
    if (!GPU.ExecuteBatch(MoveTemp(Batch),Error)) return Fail(Error);
    PendingButtonEvents.Reset();
    StepRemainder=Fraction;
    PublishOutputs(First);
    return true;
}

void ADreamPipelineActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (IsTemplate() || !GetWorld() || !FApp::CanEverRender() || IsRunningCommandlet()) return;
    const double Now = FPlatformTime::Seconds();
    if (Now >= NextReloadTime)
    {
        NextReloadTime = Now + 0.75;
        Load(false);
    }
    if (const auto* P = GPU.GetPlan())
    {
        UpdateInputs();
        if (!bRunSimulation) RefreshActionPlayer();
        if (bRunSimulation && P->Passes.ContainsByPredicate([](const FDreamPassDecl& Pass){ return Pass.Trigger == TEXT("tick"); }))
            AdvanceSimulation(DeltaSeconds);
    }
}

void ADreamPipelineActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    bForceOutputRefresh = true;
}

#if WITH_EDITOR
void ADreamPipelineActor::PostEditUndo()
{
    Super::PostEditUndo();
    bFullUpdate = bForceOutputRefresh = true;
}
#endif

FString ADreamPipelineActor::DumpPlan() const
{
    return GPU.GetPlan() ? GPU.GetPlan()->Dump()+TEXT("\n")+GPU.DumpLastSubmission() : LastError;
}

TArray<float> ADreamPipelineActor::InspectFloats(FName Resource) const
{
    TArray<uint8> Bytes;
    FString Error;
    TArray<float> Result;
    if (GPU.SnapshotSync(Resource,Bytes,Error) && Bytes.Num()%sizeof(float)==0)
    {
        Result.SetNumUninitialized(Bytes.Num()/sizeof(float));
        if (Bytes.Num()) FMemory::Memcpy(Result.GetData(),Bytes.GetData(),Bytes.Num());
    }
    return Result;
}

TArray<int32> ADreamPipelineActor::InspectIntegers(FName Resource) const
{
    TArray<uint8> Bytes;
    FString Error;
    TArray<int32> Result;
    if (GPU.SnapshotSync(Resource,Bytes,Error) && Bytes.Num()%sizeof(int32)==0)
    {
        Result.SetNumUninitialized(Bytes.Num()/sizeof(int32));
        if (Bytes.Num()) FMemory::Memcpy(Result.GetData(),Bytes.GetData(),Bytes.Num());
    }
    return Result;
}
