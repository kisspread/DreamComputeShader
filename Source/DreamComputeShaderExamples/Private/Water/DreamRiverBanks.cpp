// SPDX-License-Identifier: MIT
#if WITH_DREAM_MAP_RIVERS
#include "DreamMapRiver.h"
#include "DreamComputeSources.h"
#include "DreamInstanceComponent.h"
#include "DreamPipelineGPU.h"
#include "DreamTriangleMeshComponent.h"
#include "CollisionShape.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Hash/xxhash.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/UObjectGlobals.h"
#if WITH_EDITOR
#include "StaticMeshCompiler.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

namespace DreamRiverBanks
{
using DreamMapRiver::FBankSurvey;

constexpr int32 MaxIntervals = 512;
constexpr int32 MaxColumns = 64;
constexpr int32 MaxSites = 128;
constexpr int32 MaxExclusions = 2048;
constexpr int32 Sectors = (MaxSites + MaxIntervals / 4) * 12;
constexpr auto ComponentFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;

struct FAnchor
{
    FVector4f BottomRadius;
    FVector4f Profile;
};
static_assert(sizeof(FAnchor) == 32);

static bool Check(const FBankSurvey& Data, FString& Problem)
{
    if (!FApp::CanEverRender() || !GDynamicRHI)
    {
        Problem = TEXT("河岸生成需要渲染设备");
        return false;
    }
    if (Data.Rows < 2 || Data.Rows > 2048 || Data.Columns < 3 || Data.Columns > MaxColumns ||
        Data.Samples.Num() != Data.Rows * Data.Columns || Data.Samples.Num() != Data.Mask.Num() ||
        Data.Sites.Num() > MaxExclusions || !FMath::IsFinite(Data.Density) ||
        Data.Samples.ContainsByPredicate([](const auto& P) { return P.ContainsNaN(); }) ||
        Data.Mask.ContainsByPredicate([](float V) { return !FMath::IsFinite(V); }) ||
        Data.Sites.ContainsByPredicate([](const auto& S) {
            return !FMath::IsFinite(S.Radius) || S.Radius <= 0.f || S.Position.ContainsNaN() || S.Kind < 0 || S.Kind > 2;
        }))
    {
        Problem = TEXT("岸线采样无效或超出规格");
        return false;
    }
    return true;
}

struct FInputs
{
    TArray<FVector4f> Exclusions;
    TArray<FTransform> Colliders;
    TArray<TArray<FAnchor>> Runs;

    explicit FInputs(const FBankSurvey& Data)
    {
        Runs.SetNum(FMath::DivideAndRoundUp(Data.Rows - 1, MaxIntervals));
        // Only authored controls touch the CPU. Find a reference stage for their wet
        // collars from the survey. Neither a flow-field readback nor a scene trace is needed.
        for (const auto& Site : Data.Sites)
        {
            const FVector4f Base(Site.Position.X, Site.Position.Y, Site.Position.Z, Site.Radius);
            const FVector2f XY(Base.X, Base.Y);
            float Best = UE_BIG_NUMBER;
            int32 Row = 0;
            for (int32 R = 0; R < Data.Rows; ++R)
            {
                const auto& P = Data.Samples[R * Data.Columns + Data.Columns / 2];
                const float DistSq = (XY - FVector2f(P.X, P.Y)).SizeSquared();
                if (DistSq < Best) { Best = DistSq; Row = R; }
            }
            const auto& Axis = Data.Samples[Row * Data.Columns + Data.Columns / 2];
            // A sculptor moving or scaling a chosen stone should recognize it
            // after the edit, including after regenerating the automatic scatter.
            const uint32 Seed = Site.Id.IsValid() ? GetTypeHash(Site.Id) :
                HashCombineFast(uint32(Data.Seed), GetTypeHash(XY));
            const float Variation = float(Seed & 0x00ffffffu) / 16777216.f;
            Runs[FMath::Min(Row / MaxIntervals, Runs.Num() - 1)].Add(
                FAnchor{Base, FVector4f(float(Site.Kind), Axis.Z + Axis.W, Variation, 1.6f)});
            Exclusions.Add(Base);
            // The reusable hull has the same bottom origin and yaw as the GPU rock.
            // Skip submerged stones, low lips and all draft geometry.
            if (!Data.bPreview && Site.Kind == 0 && Site.Radius >= 24.f &&
                Site.Position.Z + 1.6 * Site.Radius >= Axis.Z + Axis.W + 20.)
            {
                Colliders.Emplace(FRotator(0., 360.*Variation, 0.), Site.Position, FVector(Site.Radius * .01));
            }
        }
    }
};

template<typename T>
static void Supply(FDreamPipelineInvocation& Call, FName Key, const T* Values, int32 Count)
{
    if (!Count) return;
    auto& Upload = Call.Uploads.AddDefaulted_GetRef();
    Upload.Name = Key;
    Upload.Bytes.Append(reinterpret_cast<const uint8*>(Values), Count * sizeof(T));
}

static bool CheckContract(const FDreamPipelinePlan& Plan)
{
    const auto Capacity = [&](const TCHAR* Key, int32 Count) {
        const auto* R = Plan.FindResource(Key);
        return R && R->Capacity == Count;
    };
    return Plan.Outputs.Num() == 4 && Plan.TriangleMeshOutputs.Num() == 1 &&
        Capacity(TEXT("Survey"), MaxColumns * (MaxIntervals + 1)) &&
        Capacity(TEXT("Suitability"), MaxColumns * (MaxIntervals + 1)) &&
        Capacity(TEXT("Painted"), MaxSites) && Capacity(TEXT("Exclusions"), MaxExclusions) &&
        Capacity(TEXT("Positions"), Sectors * 18) && Capacity(TEXT("Normals"), Sectors * 18) &&
        Capacity(TEXT("Indices"), Sectors * 24) && Capacity(TEXT("Gravel"), MaxIntervals * 18 + MaxSites) &&
        Capacity(TEXT("Reeds"), MaxIntervals * 4 + MaxSites) && Capacity(TEXT("Sedge"), MaxIntervals * 8) &&
        Capacity(TEXT("Willow"), MaxIntervals * 2);
}

template<typename T>
static T* Asset(FName Name)
{
    const FString Slot = Name.ToString();
    const FString Path = TEXT("/DreamComputeShader/Examples/PipelineLab/RiverBanks/") + Slot + TEXT(".") + Slot;
    return LoadObject<T>(nullptr, *Path);
}

// A renewal owns the new proxies until the whole batch has succeeded. Transient
// attachments are released on preview cancellation, level change or replacement.
struct FRun
{
    FDreamPipelineGPU GPU;
    TArray<TWeakObjectPtr<UPrimitiveComponent>> Parts;
    FXxHash64 Signature;
    FBox Bounds = FBox(ForceInit);

    ~FRun()
    {
        if (IsGarbageCollecting() || IsEngineExitRequested()) return;
        for (const auto& Ref : Parts)
            if (auto* Part = Ref.Get(); Part && Part->GetOwner() && !Part->GetOwner()->IsActorBeingDestroyed())
                Part->DestroyComponent();
    }

    FDreamPipelineInvocation Prepare(const FBankSurvey& Data, const FInputs& Input, int32 Run,
                                     TConstArrayView<FAnchor> Anchors, bool bSitesOnly)
    {
        const int32 First = Run * MaxIntervals;
        const int32 Count = bSitesOnly ? 0 : FMath::Min(MaxIntervals, Data.Rows - 1 - First);
        const int32 Start = First * Data.Columns, N = Count ? (Count + 1) * Data.Columns : 0;
        Bounds = FBox(ForceInit);
        for (int32 I = Start; I < Start+N; ++I)
        {
            const auto& P = Data.Samples[I];
            Bounds += FVector(P.X, P.Y, P.Z);
        }
        // Only anchors that can affect a placement in this chunk enter its signature.
        // Include a halo wider than the shader's largest extra exclusion margin (53 cm).
        TArray<FVector4f> Local;
        if (!bSitesOnly)
            for (const auto& P : Input.Exclusions)
            {
                const double R = P.W + 60.;
                if (P.X+R >= Bounds.Min.X && P.X-R <= Bounds.Max.X &&
                    P.Y+R >= Bounds.Min.Y && P.Y-R <= Bounds.Max.Y)
                    Local.Add(P);
            }
        const uint32 Header[] = {
            uint32(Count), uint32(Data.Columns), uint32(First), uint32(Data.Seed),
            uint32(Data.Preset), uint32(FMath::RoundToInt(1000.f * FMath::Clamp(Data.Density, 0.f, 3.f))),
            uint32(Anchors.Num()), uint32(Local.Num())
        };
        for (const auto& A : Anchors)
        {
            const auto& P = A.BottomRadius;
            Bounds += FBox::BuildAABB(FVector(P.X, P.Y, P.Z), FVector(P.W * 2.f));
        }
        Bounds = Bounds.ExpandBy(240.);
        FDreamPipelineInvocation Call;
        Call.Trigger = TEXT("init");
        Supply(Call, TEXT("Header"), Header, UE_ARRAY_COUNT(Header));
        Supply(Call, TEXT("Survey"), Data.Samples.GetData() + Start, N);
        Supply(Call, TEXT("Suitability"), Data.Mask.GetData() + Start, N);
        Supply(Call, TEXT("Painted"), Anchors.GetData(), Anchors.Num());
        Supply(Call, TEXT("Exclusions"), Local.GetData(), Local.Num());
        FXxHash64Builder Hash;
        for (const auto& Buffer : Call.Uploads)
            Hash.Update(Buffer.Bytes.GetData(), Buffer.Bytes.Num());
        Signature = Hash.Finalize();
        return Call;
    }

    void Finish(AActor& Terrain, UPrimitiveComponent* Part, FName Layer)
    {
        Part->SetupAttachment(Terrain.GetRootComponent());
        Part->ComponentTags.Add(TEXT("DreamMapRiverBanks"));
        Part->ComponentTags.Add(Layer);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
#if WITH_EDITOR
        Part->bSelectable = false;
#endif
        Parts.Add(Part);
        Part->RegisterComponent();
    }

    bool Publish(AActor& Terrain, FString& Error)
    {
        const FDreamPipelinePlan& Plan = *GPU.GetPlan();
        const auto& Rock = Plan.TriangleMeshOutputs[0];
        auto* Material = Asset<UMaterialInterface>(Rock.Material);
        if (!Material)
        {
            Error = TEXT("找不到河岸岩石材质");
            return false;
        }
        auto* Topology = NewObject<UDreamTriangleMeshComponent>(&Terrain, NAME_None, ComponentFlags);
        Topology->SetMaterial(0, Material);
        Topology->SetMeshSource(GPU.GetRenderState(), Rock, Plan.FindResource(Rock.Positions)->Capacity,
                                Plan.FindResource(Rock.Indices)->Capacity, Bounds);
        Finish(Terrain, Topology, Rock.Name);
        for (const auto& Output : Plan.Outputs)
        {
            auto* Mesh = Asset<UStaticMesh>(Output.Mesh);
            if (!Mesh)
            {
                Error = TEXT("找不到河岸网格 ") + Output.Mesh.ToString();
                return false;
            }
            auto* Layer = NewObject<UDreamInstanceComponent>(&Terrain, NAME_None, ComponentFlags);
            Layer->SetStaticMesh(Mesh);
            Layer->SetCastShadow(Output.Instances == TEXT("Willow") || Output.Instances == TEXT("Reeds"));
            Layer->SetInstanceSource(GPU.GetRenderState(), Output.Instances, Output.Count,
                                     Plan.FindResource(Output.Instances)->Capacity, Bounds);
            Finish(Terrain, Layer, Output.Name);
        }
        return true;
    }
};

class FBanks final : public DreamMapRiver::IBanks
{
public:
    TArray<TSharedPtr<FRun>> Chunks;
    TWeakObjectPtr<AActor> Owner;
    FGuid Id;
    TWeakObjectPtr<UInstancedStaticMeshComponent> Hulls;

    ~FBanks()
    {
        if (IsGarbageCollecting() || IsEngineExitRequested()) return;
        if (auto* C = Hulls.Get(); C && C->GetOwner() && !C->GetOwner()->IsActorBeingDestroyed())
            C->DestroyComponent();
    }

    void PlaceHulls(AActor& Terrain, const TArray<FTransform>& Transforms, FString& Error)
    {
        if (Transforms.IsEmpty()) return;
        auto* Hull = Asset<UStaticMesh>(TEXT("SM_StoneHull"));
        if (!Hull)
        {
            Error = TEXT("缺少主石碰撞网格，保留河岸显示");
            return;
        }
        // A cold editor can still be compiling this asset. An ISM skips physics
        // entirely while its mesh compiles, and component registration can defer
        // bodies without overlaps until the first physics mesh is initialized.
        // Synchronize only this tiny reusable hull, never the visual assets.
#if WITH_EDITOR
        if (Hull->IsCompiling())
            FStaticMeshCompilingManager::Get().FinishCompilation({Hull});
#endif
        auto* Setup = Hull->GetBodySetup();
        if (Setup && !Setup->bCreatedPhysicsMeshes)
            Setup->CreatePhysicsMeshes();
        if (!Setup || !Setup->bCreatedPhysicsMeshes || Setup->bFailedToCreatePhysicsMeshes)
        {
            Error = TEXT("主石碰撞数据无法读取，保留河岸显示");
            return;
        }
        // One CPU-owned, non-rendering component per reach. All the decorative
        // instances stay GPU-only. Visibility traces still find the river bed.
        auto* C = NewObject<UInstancedStaticMeshComponent>(&Terrain, NAME_None, ComponentFlags);
        C->SetupAttachment(Terrain.GetRootComponent());
        C->SetStaticMesh(Hull);
        C->ComponentTags.Add(TEXT("DreamMapRiverBoulderCollision"));
        C->SetVisibility(false);
        C->SetHiddenInGame(true);
        C->SetCastShadow(false);
        C->SetRenderInMainPass(false);
        C->SetRenderInDepthPass(false);
        C->SetCanEverAffectNavigation(false);
        C->SetGenerateOverlapEvents(false);
        C->SetCollisionObjectType(ECC_WorldStatic);
        C->SetCollisionResponseToAllChannels(ECR_Ignore);
        C->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
#if WITH_EDITOR
        C->bSelectable = false;
#endif
        C->AddInstances(Transforms, false, false, false);
        Hulls = C;
        C->RegisterComponent();
    }

    bool Build(AActor& Terrain, const FBankSurvey& Data, FString& Error, const FBanks* Prior = nullptr)
    {
        if (!Check(Data, Error) || !Terrain.GetWorld() || !Terrain.GetRootComponent() ||
            Terrain.IsActorBeingDestroyed() || Terrain.GetWorld()->bIsTearingDown) return false;
        FDreamPipelineGPU Program;
        if (!Program.LoadSharedFile(DreamCompute::Sources::Resolve(TEXT("plugin:RiverBanks.dcomp")), Error))
            return false;
        if (!CheckContract(*Program.GetPlan()))
        {
            Error = TEXT("河岸着色器与宿主规格不一致");
            return false;
        }
        Owner = &Terrain;
        Id = Data.Id;
        FInputs Inputs(Data);
        TArray<FDreamPipelineCall> Calls;
        Calls.Reserve(Inputs.Runs.Num());
        for (int32 Index = 0; Index < Inputs.Runs.Num(); ++Index)
        {
            const TConstArrayView<FAnchor> Sites(Inputs.Runs[Index]);
            for (int32 Offset = 0; Offset == 0 || Offset < Sites.Num(); Offset += MaxSites)
            {
                const auto Group = Sites.Slice(Offset, FMath::Min(Sites.Num()-Offset, MaxSites));
                auto Run = MakeShared<FRun>();
                auto Call = Run->Prepare(Data, Inputs, Index, Group, Offset != 0);
                const auto* Unchanged = Prior ? Prior->Chunks.FindByPredicate([&](const auto& Old) {
                    return Old->Signature == Run->Signature &&
                           Old->GPU.GetPlan()->ProgramHash == Program.GetPlan()->ProgramHash &&
                           !Old->Parts.ContainsByPredicate([](const auto& Ref) {
                               return !Ref.IsValid() || !Ref->IsRegistered();
                           });
                }) : nullptr;
                if (Unchanged)
                {
                    Chunks.Add(*Unchanged);
                    continue;
                }
                Run->GPU = Program.CreateInstance();
                Calls.Emplace(Run->GPU, MoveTemp(Call));
                Chunks.Add(Run);
            }
        }
        if (!FDreamPipelineGPU::ExecuteTogether(MoveTemp(Calls), Error)) return false;
        for (const auto& Run : Chunks)
            if (Run->Parts.IsEmpty() && !Run->Publish(Terrain, Error)) return false;
        PlaceHulls(Terrain, Inputs.Colliders, Error);
        return true;
    }
};

class FProvider final : public DreamMapRiver::IBankProvider
{
    // The terrain is the sole lifetime owner. Never extend a cancelled display's
    // lifetime or share rendering components across worlds, e.g. editor and PIE.
    mutable TArray<TWeakPtr<FBanks>> Active;

    TSharedPtr<DreamMapRiver::IBanks> Create(AActor& Terrain, const FBankSurvey& Data, FString& Problem) const override
    {
        check(IsInGameThread());
        TSharedPtr<FBanks> Prior;
        Active.RemoveAllSwap([&](const auto& Ref) {
            const auto View = Ref.Pin();
            if (!View || !View->Owner.IsValid()) return true;
            if (View->Owner.Get() == &Terrain && Data.Id.IsValid() && View->Id == Data.Id)
                Prior = View;
            return false;
        });
        auto Result = MakeShared<FBanks>();
        if (!Result->Build(Terrain, Data, Problem, Prior.Get())) return nullptr;
        if (Prior) Active.RemoveAllSwap([&](const auto& Ref) { return Ref.Pin() == Prior; });
        Active.Add(Result);
        return Result;
    }
};

static FProvider Provider;
void Register() { IModularFeatures::Get().RegisterModularFeature(FProvider::Feature(), &Provider); }
void Unregister() { IModularFeatures::Get().UnregisterModularFeature(FProvider::Feature(), &Provider); }

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRiverBankPCGTest, "DreamWorkshop.Rivers.BankPCG",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FRiverBankPCGTest::RunTest(const FString&)
{
    UWorld* World = GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("Editor world"), World) ||
        !TestNotNull(TEXT("Registered bank provider"), DreamMapRiver::IBankProvider::Get())) return false;
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    auto* Host = World->SpawnActor<AActor>(AActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Transient fixture"), Host)) return false;
    ON_SCOPE_EXIT { Host->Destroy(); };
    Host->SetRootComponent(NewObject<USceneComponent>(Host, NAME_None, RF_Transient));
    Host->GetRootComponent()->RegisterComponent();
    FBankSurvey Data;
    Data.Seed = 1163;
    Data.Rows = 96;
    Data.Columns = 49;
    Data.Id = FGuid::NewGuid();
    Data.bPreview = true;
    for (int32 I = 0; I < Data.Rows; ++I)
        for (int32 J = 0; J < Data.Columns; ++J)
        {
            const float Y = (J-24)*30.f;
            const float Depth = (245.f-FMath::Abs(Y)) * .34f;
            Data.Samples.Add(FVector4f(I*50.f, Y, -Depth, Depth));
            Data.Mask.Add(I >= 28 && I <= 40 ? 0.f : 1.f);
        }
    Data.Sites.Add({FVector(3200., 0., -55.), 75.f, 0});
    FString Error;
    FBanks Banks;
    if (!Banks.Build(*Host, Data, Error)) { AddError(Error); return false; }
    TestFalse(TEXT("Draft has no stone collision"), Banks.Hulls.IsValid());
    if (!TestTrue(TEXT("One output set"), Banks.Chunks.Num()==1 && Banks.Chunks[0]->Parts.Num()==5)) return false;
    auto& Run = *Banks.Chunks[0];
    const auto Parts = Run.Parts;
    for (auto Ref : Parts)
    {
        auto* C = Ref.Get();
        TestTrue(TEXT("Generated components are disposable and non-blocking"),
            C && C->IsRegistered() && C->HasAllFlags(ComponentFlags) &&
            C->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
    }
    const auto Read = [&](FName Key, auto& Values) {
        TArray<uint8> Bytes;
        if (!Run.GPU.SnapshotSync(Key, Bytes, Error)) { AddError(Error); return false; }
        const int32 Stride = sizeof(Values[0]);
        if (!Bytes.Num() || Bytes.Num()%Stride) return false;
        Values.SetNumUninitialized(Bytes.Num()/Stride);
        FMemory::Memcpy(Values.GetData(), Bytes.GetData(), Bytes.Num());
        return true;
    };
    TArray<FVector4f> Pebbles, Repeat, Shrubs, Reeds, Grass, Verts;
    TArray<uint32> Count, Faces;
    if (!Read(TEXT("Gravel"), Pebbles) || !Read(TEXT("Willow"), Shrubs) || !Read(TEXT("Reeds"), Reeds) ||
        !Read(TEXT("Sedge"), Grass) || !Read(TEXT("Positions"), Verts) || !Read(TEXT("Indices"), Faces) ||
        !Read(TEXT("IndexCount"), Count)) return false;
    const auto Placed = [](const TArray<FVector4f>& Stream) {
        int32 N = 0;
        for (int32 I=0; I<Stream.Num(); I+=3)
        {
            const auto& P = Stream[I];
            if (P.W <= 0.f) continue;
            if (P.ContainsNaN() || (P.X >= 1400.f && P.X <= 2000.f) ||
                FMath::Abs(P.Y) < 180.f || Stream[I+2].Z <= 0.f) return -1;
            ++N;
        }
        return N;
    };
    AddInfo(FString::Printf(TEXT("GPU banks: gravel %d, reeds %d, sedges %d, willows %d, rock indices %u"),
        Placed(Pebbles), Placed(Reeds), Placed(Grass), Placed(Shrubs), Count[0]));
    TestTrue(TEXT("GPU scatter respects the protected crossing and stays out of deep water"),
        Placed(Pebbles)>30 && Placed(Grass)>20 && Placed(Reeds)>0 && Placed(Shrubs)>0);
    if (!TestTrue(TEXT("Bounded real topology"), Count[0]>288 && Count[0]%24==0 &&
                  Count[0]<=uint32(Faces.Num()))) return false;
    for (uint32 I=0; I<Count[0]; ++I)
    {
        const uint32 V = Faces[I];
        if (V>=Count[0]/24*18 || V>=uint32(Verts.Num()) || Verts[V].ContainsNaN())
        {
            AddError(TEXT("Invalid generated triangle"));
            return false;
        }
    }
    const auto Draw = CastChecked<UDreamTriangleMeshComponent>(Parts[0].Get())->InspectDrawArgs();
    TestTrue(TEXT("Rendered index count matches the GPU scan"), Draw.Num()==5 && Draw[0]==int32(Count[0]));
    const auto Refresh = [&]() {
        FInputs Input(Data);
        if (!Run.GPU.Execute(Run.Prepare(Data, Input, 0, Input.Runs[0], false), Error))
        {
            AddError(Error);
            return false;
        }
        return Read(TEXT("Gravel"), Repeat);
    };
    if (!Refresh()) return false;
    TestTrue(TEXT("Preview and committed placement share a repeatable seed"), Repeat==Pebbles);
    Data.Seed++;
    if (!Refresh()) return false;
    TestTrue(TEXT("Reseeding changes the placement"), Repeat!=Pebbles);
    Data.Mask.Init(0.f, Data.Samples.Num());
    if (!Refresh() || !Read(TEXT("IndexCount"), Count) || !Read(TEXT("Positions"), Verts)) return false;
    TestTrue(TEXT("A full exclusion removes automatic sites but keeps one manual boulder"),
        Placed(Repeat)==0 && Count[0]>=240 && Count[0]<=288);
    // The last triangle in each sector begins at the rock crown.
    const auto& Peak = Verts[15];
    TestTrue(TEXT("Exact hydraulic stone centre and height"),
        Peak.X==3200.f && Peak.Y==0.f && FMath::IsNearlyEqual(Peak.Z,65.f,.001f));
    Banks.Chunks.Reset();
    for (const auto& Ref : Parts)
        TestTrue(TEXT("No preview leaked after cancellation"), !Ref.IsValid() || !Ref->IsRegistered());
    Data.bPreview = false;
    Data.Sites.Add({FVector(2900.,0.,-190.), 60.f, 0});
    Data.Sites.Add({FVector(3500.,0.,-3.), 17.f, 0});
    Data.Sites.Add({FVector(4300.,0.,-3.), 55.f, 2});
    const auto StoneHit = [Host](ECollisionChannel Channel) {
        FHitResult Hit;
        return Host->ActorLineTraceSingle(Hit,FVector(3200.,0.,250.),FVector(3200.,0.,-250.),
                                          Channel, FCollisionQueryParams::DefaultQueryParam);
    };
    {
        FBanks Committed;
        if (!Committed.Build(*Host,Data,Error)) { AddError(Error); return false; }
        auto* C = Committed.Hulls.Get();
        if (!TestTrue(TEXT("Only the large, exposed main stone blocks a pawn"),
            C && C->GetInstanceCount()==1 && C->GetCollisionEnabled()==ECollisionEnabled::QueryOnly)) return false;
        TestTrue(TEXT("Cold-load contact is ready on the same frame as the commit"),
            C->IsRegistered() && C->IsPhysicsStateCreated() && !C->GetStaticMesh()->IsCompiling());
        TestTrue(TEXT("The host world supports collision queries"),
            Host->GetActorEnableCollision() && World->GetPhysicsScene()!=nullptr);
        TestTrue(TEXT("Pawn queries hit the exposed boulder"), StoneHit(ECC_Pawn));
        FHitResult Contact;
        const bool bCapsule = C->SweepComponent(Contact, FVector(2980.,0.,16.), FVector(3200.,0.,16.),
                                               FQuat::Identity, FCollisionShape::MakeCapsule(20.f,36.f), false);
        TestTrue(TEXT("A horizontal character sweep meets the rock at its outer flank"),
            bCapsule && Contact.ImpactPoint.X > 3120. && Contact.ImpactPoint.X < 3180.);
        TestFalse(TEXT("Terrain brush visibility passes through the boulder"), StoneHit(ECC_Visibility));
    }
    TestFalse(TEXT("Removing the reach also removes its query geometry"), StoneHit(ECC_Pawn));
    {
        Data.Sites[0].Id = FGuid::NewGuid();
        const FInputs Initial(Data);
        Data.Sites[0].Position.Y += 75.;
        Data.Sites[0].Radius *= 1.3f;
        ++Data.Seed;
        const FInputs Moved(Data);
        TestTrue(TEXT("Moving a painted rock or reseeding its neighbours retains the stone shape and yaw"),
            Initial.Runs[0][0].Profile.Z == Moved.Runs[0][0].Profile.Z);
    }
    // One more interval than a full run exercises the shared boundary and
    // reuse of an unchanged GPU producer after a local edit downstream.
    Data.Rows = MaxIntervals + 2;
    Data.bPreview = true;
    Data.Sites.Reset();
    Data.Samples.Reset();
    Data.Mask.Init(1.f, Data.Rows * Data.Columns);
    for (int32 I=0; I<Data.Rows; ++I)
        for (int32 J=0; J<Data.Columns; ++J)
        {
            const float Y=(J-24)*30.f, Depth=(245.f-FMath::Abs(Y))*.34f;
            Data.Samples.Add(FVector4f(I*50.f,Y,-Depth,Depth));
        }
    FBanks Before, After;
    if (!Before.Build(*Host,Data,Error)) { AddError(Error); return false; }
    Data.Mask.Last() = 0.f;
    if (!After.Build(*Host,Data,Error,&Before)) { AddError(Error); return false; }
    TestTrue(TEXT("A one-row edit reuses the first run and refreshes the short tail"),
             Before.Chunks.Num()==2 && After.Chunks.Num()==2 &&
             Before.Chunks[0]==After.Chunks[0] && Before.Chunks[1]!=After.Chunks[1]);
    // The new stone overlaps the first batch's exclusion halo, so update both.
    Data.Sites.Add({FVector(MaxIntervals*50.f+44.,0.,-55.), 75.f, 0});
    FBanks Overlap;
    if (!Overlap.Build(*Host,Data,Error,&After)) { AddError(Error); return false; }
    TestTrue(TEXT("A stone next to the batched edge also updates the adjacent bank"),
        After.Chunks.Num()==2 && Overlap.Chunks.Num()==2 &&
        After.Chunks[0]!=Overlap.Chunks[0] && After.Chunks[1]!=Overlap.Chunks[1]);
    return true;
}
#endif
} // namespace DreamRiverBanks
#endif
