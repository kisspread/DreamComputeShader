#include "DreamFluidTorch.h"
#include "DreamTorchFlowDCS.h"
#include "DreamTorchProp.h"
#include "Components/PointLightComponent.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "RHI.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

ADreamFluidTorch::ADreamFluidTorch()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Wick")));
}

bool ADreamFluidTorch::BindBatch(const TArray<ADreamFluidTorch*>& Group)
{
    if (Group.IsEmpty() || Group.Num() > 64 || !IsValid(Group[0]) || !FApp::CanEverRender() || GUsingNullRHI)
        return false;
    UWorld* World = Group[0]->GetWorld();
    TSet<ADreamFluidTorch*> Seen;
    for (auto* Actor : Group)
    {
        if (!IsValid(Actor) || Actor->GetWorld() != World || Actor->State || Seen.Contains(Actor)) return false;
        Seen.Add(Actor);
    }
    auto* Array = NewObject<UTextureRenderTarget2DArray>(World, NAME_None, RF_Transient);
    Array->ClearColor = FLinearColor::Transparent;
    Array->bSupportsUAV = true;
    Array->bTargetArraySlicesIndependently = true;
    Array->bForceLinearGamma = true;
    Array->Filter = TF_Bilinear;
    Array->Init(256,320,Group.Num(),PF_FloatRGBA);
    Array->UpdateResourceImmediate(true);
    const auto Shared = MakeShared<FTorchFlowDCS>();
    FString Error;
    const bool bReady = Shared->Initialize(World,Array,Error);
    if (!bReady) UE_LOG(LogTemp,Error,TEXT("TORCH_DCS_LOAD_FAILED %s"), *Error);
    for (int32 i = 0; i < Group.Num(); ++i)
    {
        auto* Actor = Group[i];
        Actor->Layer = i;
        Actor->State = Array;
        Actor->Dream = Shared;
        Actor->bDcsFailed = !bReady;
        Actor->LastPipelineError = Error;
    }
    return bReady;
}

void ADreamFluidTorch::InitializeFlow()
{
    // Keep dynamic sections, render targets and MIDs out of the saved level.
    auto Mesh = [this](const TCHAR* Name)
    {
        auto* Part = NewObject<UProceduralMeshComponent>(this, Name, RF_Transient | RF_DuplicateTransient);
        Part->SetupAttachment(RootComponent);
        Part->SetCastShadow(false);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->RegisterComponent();
        return Part;
    };
    auto* Surface = LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/TorchFlow/M_Forge.M_Forge"));
    BuildTorchProp(Mesh(TEXT("Forged torch")), Surface);
    Sheet = Mesh(TEXT("Flame card"));
    Sheet->CreateMeshSection(0, {{0,-48,-18},{0,48,-18},{0,48,102},{0,-48,102}},
        {0,1,2,0,2,3}, {}, {{0,0},{1,0},{1,1},{0,1}}, {}, {}, false);
    auto* Parent = LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/TorchFlow/M_Fluid.M_Fluid"));
    if (Parent)
    {
        Display = UMaterialInstanceDynamic::Create(Parent, this);
        if (!State) BindBatch({this});
        Display->SetTextureParameterValue(TEXT("Flow"), State);
        Display->SetScalarParameterValue(TEXT("SliceIndex"),float(Layer));
        Sheet->SetMaterial(0, Display);
    }
    Sparks = Mesh(TEXT("Cinders"));
    Sparks->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/DreamComputeShader/Examples/PipelineLab/TorchFlow/M_Sparks.M_Sparks")));
    Sparks->SetTranslucentSortPriority(1);
    Light = NewObject<UPointLightComponent>(this, TEXT("Firelight"), RF_Transient | RF_DuplicateTransient);
    Light->SetupAttachment(RootComponent);
    Light->SetMobility(EComponentMobility::Movable);
    Light->SetCastShadows(false);
    Light->SetIntensityUnits(ELightUnits::Candelas);
    Light->SetLightColor(FLinearColor(1.0f,0.38f,0.115f),true);
    Light->SetAttenuationRadius(345);
    Light->SetSourceRadius(5.5f);
    Light->RegisterComponent();
    LastWick = GetActorLocation();
    // Separate the source dynamics and spark streams for independent instances.
    const int32 Seed = FMath::RoundToInt(FMath::Fmod(
        LastWick.X*41.29 + LastWick.Y*13.73 + LastWick.Z*23.09, 8191.0));
    Random.Initialize(1421 + Seed);
    SimTime = Seed * 0.0023;
}

void ADreamFluidTorch::ReloadDCS()
{
    if (!Dream) return;
    LastPipelineError.Reset();
    if (Dream->Reload(LastPipelineError))
    {
        bDcsFailed = false;
    }
    else
    {
        UE_LOG(LogTemp,Warning,TEXT("TORCH_DCS_RELOAD_REJECTED %s"), *LastPipelineError);
    }
}

void ADreamFluidTorch::UpdateCinders(float Dt, const FRotator& View)
{
    // Lightweight ballistic specks in world coordinates, independent of sheet yaw.
    Emission += Dt * (49.f + 27.f * FMath::Sin(SimTime * 4.45));
    while (Emission >= 1)
    {
        Emission -= 1;
        FCinder& C = Cinders.AddDefaulted_GetRef();
        const FVector Radial = FRotator(0,Random.FRandRange(0,360),0).Vector();
        C.Position = GetActorLocation() + Radial * Random.FRandRange(0.7f,4.5f);
        C.Velocity = Radial * Random.FRandRange(4,30) + FVector::UpVector * Random.FRandRange(40,107);
        C.Age = 0;
        C.Lifetime = Random.FRandRange(0.38f,1.38f);
        C.Radius = Random.FRandRange(0.095f,0.36f);
        C.Brightness = Random.FRandRange(0.06f,0.87f);
    }
    FProcMeshSection Batch;
    const FRotator Facing(0,View.Yaw,0);
    const FVector Right = Facing.RotateVector(FVector::RightVector);
    const FVector Up = View.RotateVector(FVector::UpVector);
    for (int32 i = Cinders.Num()-1; i >= 0; --i)
    {
        FCinder& C = Cinders[i];
        C.Age += Dt;
        if (C.Age > C.Lifetime)
        {
            Cinders.RemoveAtSwap(i,1,EAllowShrinking::No);
            continue;
        }
        C.Velocity += Dt * (Right * (Wind + 45*FMath::Sin(SimTime*8.8+C.Position.Z*0.18)) - FVector(0,0,36));
        C.Velocity *= FMath::Exp(-0.5f*Dt);
        C.Position += C.Velocity*Dt;
        const float A = C.Brightness * (1-C.Age/C.Lifetime) * (0.76f+0.24f*FMath::Sin(38*C.Age));
        const int32 First = Batch.ProcVertexBuffer.Num();
        for (const FVector2D Corner : { FVector2D(-1,-1), FVector2D(1,-1), FVector2D(1,1), FVector2D(-1,1) })
        {
            FProcMeshVertex& V = Batch.ProcVertexBuffer.AddDefaulted_GetRef();
            V.Position = GetActorTransform().InverseTransformPosition(C.Position +
                (Right*Corner.X + Up*(1.4*Corner.Y))*C.Radius);
            V.UV0 = (Corner+FVector2D(1,1))*0.5;
            V.Color = FColor(255,255,255,uint8(FMath::Clamp(A,0.f,1.f)*255));
            Batch.SectionLocalBox += V.Position;
        }
        for (int32 J : {0,1,2,0,2,3}) Batch.ProcIndexBuffer.Add(First+J);
    }
    Sparks->SetProcMeshSection(0, Batch);
}

void ADreamFluidTorch::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UWorld* World = GetWorld();
    if (!FApp::CanEverRender() || GUsingNullRHI || GetNetMode() == NM_DedicatedServer) return;
    if (World->WorldType != EWorldType::Editor && !World->IsGameWorld()) return;
    if (!Sheet) InitializeFlow();
    if (!Display || !Dream) return;

    const FVector Origin = GetActorLocation();
    FVector Eye = Origin + FVector(-220,0,75);
    if (World->IsGameWorld() && World->GetFirstPlayerController())
    {
        FRotator Rotation;
        World->GetFirstPlayerController()->GetPlayerViewPoint(Eye,Rotation);
    }
    else if (!World->ViewLocationsRenderedLastFrame.IsEmpty())
    {
        Eye = World->ViewLocationsRenderedLastFrame[0];
    }
    const FRotator View = (Origin - Eye).Rotation();
    if (bFaceCamera && (Origin-Eye).SizeSquared2D() > 1.0) Heading = View.Yaw;
    const float Tilt = FMath::Clamp(float(View.Pitch),-32.f,32.f);
    const FRotator Card(Tilt,DemoYaw.Get(Heading),0);
    Sheet->SetWorldRotation(Card);
    Sheet->SetWorldLocation(Origin - Card.Vector() * (bInspect ? 7.5 : 0.0));
    Display->SetScalarParameterValue(TEXT("Inspect"), bInspect ? 1.f : 0.f);

    // Bounded fixed-step catch-up. Displacement is accumulated even above 60 FPS.
    constexpr double Step = 1.0/60.0;
    Accumulator = FMath::Min(Accumulator + DeltaSeconds, 4*Step);
    const int32 Count = FMath::FloorToInt((Accumulator+1.e-8)/Step);
    if (Count > 0)
    {
        Accumulator = FMath::Max(0.0, Accumulator-Count*Step);
        SimTime += Count*Step;
        const FVector Motion = (Origin-LastWick)/(Count*Step);
        LastWick = Origin;
        const FVector Right = Card.RotateVector(FVector::RightVector);
        const FVector2f Drift(FMath::Clamp(0.69f*float(Motion.Dot(Right))-Wind,-230.f,230.f),
                              FMath::Clamp(0.82f*float(Motion.Z),-170.f,170.f));
        FString SubmitError;
        if (!bDcsFailed && !Dream->Step(Layer,float(SimTime),float(Step),Drift,Count,SubmitError))
        {
            LastPipelineError = MoveTemp(SubmitError);
            bDcsFailed = true;
            UE_LOG(LogTemp,Error,TEXT("TORCH_DCS_SUBMIT_FAILED %s"), *LastPipelineError);
        }
        if (bEmbers) UpdateCinders(Count*Step, View);
    }
    Sparks->SetVisibility(bEmbers);
    Light->SetVisibility(bEnableLight);
    const float T = SimTime;
    const float Flicker = 1.f + .11f*FMath::Sin(12.7f*T) + .09f*FMath::Sin(25.43f*T+1)
                          + .13f*FMath::Sin(4.94f*T);
    Light->SetRelativeLocation(FVector(1.6*FMath::Cos(T*9.0),2.5*FMath::Sin(6.73*T),12*Flicker));
    Light->SetIntensity(3.65f*Flicker);
}
