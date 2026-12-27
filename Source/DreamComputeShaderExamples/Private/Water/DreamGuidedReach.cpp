// SPDX-License-Identifier: MIT
#if WITH_DREAM_MAP_RIVERS
#include "DreamMapRiver.h"
#include "DreamComputeSources.h"
#include "DreamPipelineGPU.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Tickable.h"
#include "UObject/StrongObjectPtr.h"
#if WITH_EDITOR
#include "Editor.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "GameFramework/WorldSettings.h"
#endif

namespace DreamGuidedReach
{
constexpr int32 Rows = 192, Cols = 128, N = Rows * Cols;
constexpr float Dt = 1.f / 60.f;

static UTextureRenderTarget2D* Target()
{
    auto* RT = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
    RT->bCanCreateUAV = true;
    RT->bAutoGenerateMips = false;
    RT->ClearColor = FLinearColor::Transparent;
    RT->AddressX = TA_Clamp;
    RT->AddressY = TA_Clamp;
    RT->Filter = TF_Bilinear;
    RT->InitCustomFormat(Rows, Cols, PF_A32B32G32R32F, true);
    RT->UpdateResourceImmediate(true);
    return RT;
}

template<typename T>
static void Supply(FDreamPipelineInvocation& Init, FName Name, const TArray<T>& Source)
{
    auto& Upload = Init.Uploads.AddDefaulted_GetRef();
    Upload.Name = Name;
    Upload.Bytes.Append(reinterpret_cast<const uint8*>(Source.GetData()), Source.Num() * sizeof(T));
}

// The reach has its own GPU state. Only the immutable compiled graph is shared.
// There are no CPU readbacks or per-frame terrain/actor queries in the update.
class FReach final : public DreamMapRiver::ISurface, public FTickableGameObject
{
    TWeakObjectPtr<AActor> Owner;
    FDreamPipelineGPU Simulation;
    TStrongObjectPtr<UTextureRenderTarget2D> Offset, Normal, Flow;
    TStrongObjectPtr<UMaterialInstanceDynamic> Shader;
    float Length = 1.f, Width = 1.f;
    float Remainder = 0.f, Time = 0.f;
    bool bRunning = false;

    void Bind(FDreamPipelineInvocation& Call) const
    {
        Call.ExternalTextures.Add(TEXT("SurfaceOffset"), Offset.Get());
        Call.ExternalTextures.Add(TEXT("SurfaceNormal"), Normal.Get());
        Call.ExternalTextures.Add(TEXT("FlowWet"), Flow.Get());
    }

public:
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
    bool SampleState(TArray<FVector4f>& Values, FString& Error) const
    {
        TArray<uint8> Raw;
        if (!Simulation.SnapshotSync(TEXT("Water"), Raw, Error) || Raw.Num() != N * sizeof(FVector4f))
            return false;
        Values.SetNumUninitialized(N);
        FMemory::Memcpy(Values.GetData(), Raw.GetData(), Raw.Num());
        return true;
    }
#endif
    UMaterialInterface* Material() const override { return Shader.Get(); }
    DreamMapRiver::FVertex Vertex(float S, float T, float Depth, float Motion) const override
    {
        DreamMapRiver::FVertex V;
        V.UV[0] = FVector2f((.5f + (Rows-1) * FMath::Clamp(S / Length, 0.f, 1.f)) / Rows,
                            FMath::Clamp(T / Width + .5f, .5f / Cols, 1.f - .5f / Cols));
        V.UV[1] = FVector2f(Motion, Depth);
        return V;
    }

    bool Start(AActor& Terrain, const DreamMapRiver::FSurvey& Input, FString& Problem)
    {
        if (Input.Rows != Rows || Input.Columns != Cols || Input.Depth.Num() != N ||
            Input.Stations.Num() != Rows || !FApp::CanEverRender() || !GDynamicRHI)
        {
            Problem = TEXT("DCS 需要可用的渲染设备");
            return false;
        }
        auto* Source = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/DreamComputeShader/Examples/PipelineLab/StonewaterReach/M_GuidedReachWater.M_GuidedReachWater"));
        if (!Source || !Simulation.LoadSharedFile(
                DreamCompute::Sources::Resolve(TEXT("plugin:GuidedReach.dcomp")), Problem))
            return false;
        Owner = &Terrain;
        Length = Input.Length;
        Width = Input.Width;
        Offset.Reset(Target());
        Normal.Reset(Target());
        Flow.Reset(Target());

        // The 20 cm Stonewater cell is a simulation coordinate. Fit stage gradients
        // to it, but keep actual water depth for the optical pass and shoreline.
        const float DX = FMath::Max(.01f, Length / (Rows - 1));
        // Rasterise only the hydraulic stones, in the same station chart as
        // HydroLab. A submerged rock reduces depth. An emergent rock is a
        // dry obstacle in the flux solver. Resolve even a sub-row obstruction.
        TArray<float> Channel=Input.Depth, Wake;
        Wake.Init(0.f,N);
        const float DY=FMath::Max(.01f,Width/Cols);
        for(const auto& Rock:Input.Stones)
        {
            if(Rock.Radius<1.f)continue;
            const float RX=FMath::Max(.72f*DX,Rock.Radius);
            const float RY=FMath::Max(.72f*DY,Rock.Radius);
            const int Last=FMath::Min(Rows-1,FMath::CeilToInt((Rock.S+RX*5.f)/DX));
            for(int X=FMath::Max(0,FMath::FloorToInt((Rock.S-RX*1.5f)/DX));X<=Last;++X)
                for(int Y=0;Y<Cols;++Y)
                {
                    const int I=X*Cols+Y;
                    if(Channel[I]<=0.f)continue;
                    const float A=(X*DX-Rock.S)/RX, B=((Y+.5f)*DY-Width*.5f-Rock.T)/RY;
                    const float R=FMath::Sqrt(A*A+B*B);
                    if(R<=1.f)
                        Channel[I]=FMath::Min(Channel[I],FMath::Max(0.f,-Rock.Height));
                    const float Rim=1.f-FMath::SmoothStep(0.f,.44f,FMath::Abs(R-1.05f));
                    const float Trail=A>0 ? FMath::Exp(-.53f*A-3.5f*FMath::Square(FMath::Abs(B)-.77f)) : 0.f;
                    Wake[I]=FMath::Max(Wake[I],.54f*Rim+.66f*Trail);
                }
        }
        TArray<float> Bed;
        TArray<FVector4f> Profile, Frame;
        Bed.SetNumUninitialized(N);
        Profile.SetNumUninitialized(N);
        Frame.SetNumUninitialized(N);
        const float Datum = Input.Stations[0].Level;
        bool bInflow=false;
        for (int32 X = 0; X < Rows; ++X)
        {
            const auto& Cross = Input.Stations[X];
            const float Grade = (Input.Stations[FMath::Max(0,X-1)].Level -
                Input.Stations[FMath::Min(X+1,Rows-1)].Level) / (2.f * DX);
            const float Stage = (Cross.Level - Datum) * FMath::Min(1.f, 20.f / DX);
            float Deepest = 1.f;
            float Area = 0.f;
            for (int32 Y = 0; Y < Cols; ++Y)
            {
                Deepest = FMath::Max(Deepest, Channel[X * Cols + Y]);
                Area += Channel[X*Cols+Y]*DY;
            }
            const float Extra = Area>1.f?Cross.Inflow*1.e6f/Area:0.f;
            bInflow |= Extra>0.f;
            for (int32 Y = 0; Y < Cols; ++Y)
            {
                const int32 K = X + Rows * Y;
                const float Depth = Channel[X * Cols + Y];
                const float H = FMath::Min(135.f, Depth);
                const float Speed = FMath::Clamp((Input.Speed+Extra) * (.60f + .55f * FMath::Sqrt(Depth / Deepest)) *
                    (1.f + FMath::Clamp(Grade * 4.f, -.2f, .8f)), 0.f, 370.f);
                const float Ripple = FMath::SmoothStep(25.f, 220.f, Speed);
                const float Foam = FMath::Clamp(Ripple * (.07f + Wake[X*Cols+Y] + .35f * FMath::Abs(Cross.Curvature)
                    + 3.4f * FMath::Max(Grade, 0.f) + .28f * (1.f - Depth / Deepest)), 0.f, .95f);
                Bed[K] = H > 0.f ? Stage - H : Stage + 50.f;
                Profile[K] = FVector4f(H, H > 0.f ? Speed : 0.f, H > 0.f ? Foam : 0.f, Depth);
                Frame[K] = FVector4f(Cross.Direction.X, Cross.Direction.Y, FMath::Clamp(Grade, -.8f, .8f), Cross.Curvature);
            }
        }
        FDreamPipelineInvocation Init;
        Init.Trigger = TEXT("init");
        Bind(Init);
        Supply(Init, TEXT("Bed"), Bed);
        Supply(Init, TEXT("Profile"), Profile);
        Supply(Init, TEXT("Frame"), Frame);
        if (!Simulation.Execute(Init, Problem)) return false;
        Shader.Reset(UMaterialInstanceDynamic::Create(Source, GetTransientPackage()));
        if (!Shader.IsValid()) return false;
        Shader->SetFlags(RF_Transient);
        Shader->SetTextureParameterValue(TEXT("DisplacementMap"), Offset.Get());
        Shader->SetTextureParameterValue(TEXT("NormalMap"), Normal.Get());
        Shader->SetTextureParameterValue(TEXT("FlowWet"), Flow.Get());
        bRunning = Input.Speed > 0.f || bInflow;
        return true;
    }

    UWorld* GetTickableGameObjectWorld() const override
    {
        const auto* A = Owner.Get();
        return A ? A->GetWorld() : nullptr;
    }
    bool IsTickableInEditor() const override { return true; }
    TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(FReach, STATGROUP_Tickables); }
    bool IsTickable() const override
    {
        const auto* A = Owner.Get();
        if (!bRunning || !A || !A->GetWorld() || A->GetWorld()->bIsTearingDown ||
            A->IsActorBeingDestroyed() || IsEngineExitRequested())
            return false;
#if WITH_EDITOR
        if (A->GetWorld()->WorldType == EWorldType::Editor)
            return !A->IsHiddenEd() && !(GEditor && GEditor->PlayWorld);
#endif
        return A->GetWorld()->IsGameWorld() && !A->IsHidden();
    }

    void Tick(float DeltaSeconds) override
    {
        Remainder = FMath::Min(3.f * Dt, Remainder + FMath::Max(0.f, DeltaSeconds));
        if (Remainder < Dt) return;
        TArray<FDreamPipelineInvocation> Batch;
        while (Remainder >= Dt)
        {
            Remainder -= Dt;
            Time += Dt;
            auto& Call = Batch.AddDefaulted_GetRef();
            Call.Trigger = TEXT("tick");
            Call.Scalars.Add(TEXT("Seconds"), Time);
            Call.Scalars.Add(TEXT("DeltaTime"), Dt);
            Bind(Call);
        }
        FString Problem;
        if (!Simulation.ExecuteBatch(MoveTemp(Batch), Problem))
        {
            bRunning = false;
            UE_LOG(LogTemp, Warning, TEXT("GuidedReach kept its last valid frame: %s"), *Problem);
        }
    }
};

class FProvider final : public DreamMapRiver::IProvider
{
public:
    FName Id() const override { return DreamMapRiver::Stonewater; }
    FIntPoint Resolution(float, float) const override { return {Rows, Cols}; }
    TSharedPtr<DreamMapRiver::ISurface> Create(AActor& Terrain, const DreamMapRiver::FSurvey& Data,
                                             FString& Problem) const override
    {
        auto Reach = MakeShared<FReach>();
        if (Reach->Start(Terrain, Data, Problem)) return Reach;
        return nullptr;
    }
};
static FProvider Provider;
void Register() { IModularFeatures::Get().RegisterModularFeature(FProvider::Feature(), &Provider); }
void Unregister() { IModularFeatures::Get().UnregisterModularFeature(FProvider::Feature(), &Provider); }

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGuidedReachTest, "DreamWorkshop.Rivers.ShallowFlow",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FGuidedReachTest::RunTest(const FString&)
{
    UWorld* World = GEditor && !GEditor->PlayWorld ? GEditor->GetEditorWorldContext().World() : nullptr;
    auto* Owner = World ? World->GetWorldSettings() : nullptr;
    if (!TestNotNull(TEXT("Owner"), Owner)) return false;
    DreamMapRiver::FSurvey Channel;
    Channel.Rows = Rows;
    Channel.Columns = Cols;
    Channel.Length = 6200.f;
    Channel.Width = 700.f;
    Channel.Speed = 165.f;
    Channel.Stations.SetNum(Rows);
    Channel.Depth.SetNumUninitialized(N);
    for (int32 X = 0; X < Rows; ++X)
    {
        Channel.Stations[X].Level = -X * .37f;
        for (int32 Y = 0; Y < Cols; ++Y)
            Channel.Depth[X*Cols + Y] = Y < 9 || Y >= Cols - 9 ? 0.f :
                (X < 83 || X >= 108 ? 74.f : 32.f);
    }
    FString Error;
    FReach Current, Other;
    if (!Current.Start(*Owner, Channel, Error) || !Other.Start(*Owner, Channel, Error))
    {
        AddError(Error);
        return false;
    }
    TArray<FVector4f> Initial, Evolved, Unchanged;
    if (!Current.SampleState(Initial, Error)) { AddError(Error); return false; }
    TestTrue(TEXT("Seeded dry bank and moving centre"), Initial[0].X == 0.f &&
        Initial[64*Rows + 55].X == 74.f && Initial[64*Rows + 55].Y > 0.f);
    Current.Tick(0.f);
    if (!Current.SampleState(Unchanged, Error)) { AddError(Error); return false; }
    TestTrue(TEXT("Zero elapsed time preserves state"), Unchanged == Initial);
    for (int32 Frame = 0; Frame < 45; ++Frame) Current.Tick(2.f*Dt);
    if (!Current.SampleState(Evolved, Error) || !Other.SampleState(Unchanged, Error))
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("Separate rivers have independent state"), Unchanged == Initial);
    int32 Moving = 0;
    double Peak = 0.;
    for (int32 I = 0; I < N; ++I)
    {
        const auto& V = Evolved[I];
        if (V.ContainsNaN() || V.X < 0.f || V.W < 0.f || V.W > 1.001f)
        {
            AddError(FString::Printf(TEXT("Nonphysical state at %d"), I));
            return false;
        }
        Peak = FMath::Max(Peak, double(V.W));
        Moving += FMath::Abs(Initial[I].Y - V.Y) > 1.f;
    }
    AddInfo(FString::Printf(TEXT("GPU: %d/%d cells changed discharge in 90 steps, peak foam %.3f"), Moving, N, Peak));
    TestTrue(TEXT("Flux and foam evolved"), Moving > N / 2 && Peak > .1);
    DreamMapRiver::FStone& Stone=Channel.Stones.AddDefaulted_GetRef();
    Stone.S=Channel.Length*55.f/(Rows-1);
    Stone.Radius=82.f;
    Stone.Height=40.f;
    FReach Blocked;
    if(!Blocked.Start(*Owner,Channel,Error)) { AddError(Error); return false; }
    for(int I=0;I<14;++I)Blocked.Tick(2.f*Dt);
    if(!Blocked.SampleState(Unchanged,Error)) { AddError(Error); return false; }
    TestTrue(TEXT("Stone interrupts discharge and deflects the two shoulders"),
        Unchanged[64*Rows+55].X<.05f && FMath::Abs(Unchanged[46*Rows+54].Z)>1.f &&
        Unchanged[46*Rows+54].Z*Unchanged[81*Rows+54].Z<0.f);
    Channel.Speed = 0.f;
    FReach Pool;
    if (!Pool.Start(*Owner, Channel, Error) || !Pool.SampleState(Initial, Error))
    {
        AddError(Error);
        return false;
    }
    TestFalse(TEXT("Zero speed disables the solver"), Pool.IsTickable());
    TestFalse(TEXT("Still water has no discharge"), Initial.ContainsByPredicate(
        [](const FVector4f& S) { return S.Y != 0.f || S.Z != 0.f; }));
    return true;
}
#endif
}
#endif
