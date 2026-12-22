#include "DreamFireRing.h"
#include "DreamFireProps.h"
#include "DreamPipelineGPU.h"
#include "Components/PointLightComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "RHI.h"

ADreamFireRing::ADreamFireRing()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("DrumMouth")));
}

void ADreamFireRing::Initialize()
{
    auto Mesh = [this](const TCHAR* Name, bool bShadows)
    {
        auto* Part = NewObject<UProceduralMeshComponent>(this, Name, RF_Transient | RF_DuplicateTransient);
        Part->SetupAttachment(RootComponent);
        Part->SetCastShadow(bShadows);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetCanEverAffectNavigation(false);
        Part->RegisterComponent();
        return Part;
    };
    auto Surface = [](const TCHAR* Name)
    {
        const FString Path = FString::Printf(TEXT("/DreamComputeShader/Examples/PipelineLab/FireRing/%s.%s"),Name,Name);
        return LoadObject<UMaterialInterface>(nullptr,*Path);
    };
    auto Target = [this]()
    {
        auto* RT = NewObject<UTextureRenderTarget2D>(this,NAME_None,RF_Transient);
        RT->ClearColor = FLinearColor::Transparent;
        RT->bSupportsUAV = true;
        RT->AddressX = RT->AddressY = TA_Clamp;
        RT->Filter = TF_Bilinear;
        RT->InitCustomFormat(352,416,PF_FloatRGBA,true);
        RT->UpdateResourceImmediate(true);
        return RT;
    };
    Gas = Target();
    Cut = Target();
    BuildDreamBarrel(Mesh(TEXT("Brazier"),true), Surface(TEXT("M_Drum")));
    Ring = Mesh(TEXT("SilverRing"),false);
    BuildDreamRing(Ring,Surface(TEXT("M_Ring")));
    Card = Mesh(TEXT("Fire"),false);
    SectionOverlay = Mesh(TEXT("TorusSection"),false);
    for (auto* Sheet : {Card.Get(), SectionOverlay.Get()})
    {
        Sheet->CreateMeshSection(0, {{0,-88,-13},{0,88,-13},{0,88,195},{0,-88,195}},
            {0,1,2,0,2,3}, {}, {{0,0},{1,0},{1,1},{0,1}}, {}, {}, false);
    }
    auto* Flame = Surface(TEXT("M_RingFlame"));
    auto* Outline = Surface(TEXT("M_Cut"));
    if (!Flame || !Outline)
    {
        UE_LOG(LogTemp,Error,TEXT("Missing FireRing materials. Run BuildFireRing.py"));
        return;
    }
    Display = UMaterialInstanceDynamic::Create(Flame,this);
    Display->SetTextureParameterValue(TEXT("Flow"),Gas);
    Card->SetMaterial(0,Display);
    auto* Debug = UMaterialInstanceDynamic::Create(Outline,this);
    Debug->SetTextureParameterValue(TEXT("Cut"),Cut);
    SectionOverlay->SetMaterial(0,Debug);
    SectionOverlay->SetTranslucentSortPriority(2);

    Light = NewObject<UPointLightComponent>(this,TEXT("FireLight"),RF_Transient|RF_DuplicateTransient);
    Light->SetupAttachment(RootComponent);
    Light->SetMobility(EComponentMobility::Movable);
    // The floor material softens the drum footprint. Avoid enclosing the point light
    // inside the moving ring and shadowing the entire courtyard.
    Light->SetCastShadows(false);
    Light->SetIntensityUnits(ELightUnits::Candelas);
    Light->SetLightColor(FLinearColor(1.f,.42f,.135f),true);
    Light->SetAttenuationRadius(550);
    Light->SetSourceRadius(9);
    Light->RegisterComponent();
    LastCenter = RingOffset;
    LastRotation = RingAngles.Quaternion();
    ReloadPipeline();
}

void ADreamFireRing::ReloadPipeline()
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (!Plugin) return;
    FDreamPipelinePlan Plan;
    const FString Path = Plugin->GetBaseDir() / TEXT("DreamSource/Compute/FireRing/FireRing.dcomp");
    if (DreamPipelineLanguage::CompileFile(Path,Plan,LastPipelineError))
    {
        auto TargetOK = [&Plan](FName Name)
        {
            const auto* R = Plan.FindResource(Name);
            return R && R->Kind == EDreamResourceKind::Texture2D && R->Life == EDreamResourceLife::State &&
                   R->Size == FIntPoint(352,416) && R->ElementType == TEXT("half4");
        };
        const auto* Pose = Plan.FindResource(TEXT("Pose"));
        if (!TargetOK(TEXT("Gas")) || !TargetOK(TEXT("Cut")) || !Pose ||
            Pose->Kind != EDreamResourceKind::Buffer || Pose->ElementType != TEXT("float4") || Pose->Capacity != 4)
            LastPipelineError = TEXT("Expected half4 Gas and Cut 352x416 and Pose float4[4]");
        else
        {
            if (!Pipeline) Pipeline = MakeShared<FDreamPipelineGPU>();
            if (Pipeline->LoadPlan(Plan, LastPipelineError))
            {
                bLogged = false;
                UE_LOG(LogTemp,Display,TEXT("FIRE_RING_COMPILED passes=%d hash=%s"),Plan.Passes.Num(),*Plan.ProgramHash);
                return;
            }
        }
    }
    UE_LOG(LogTemp,Warning,TEXT("FIRE_RING_RELOAD_FAILED %s"),*LastPipelineError);
}

void ADreamFireRing::Simulate(float Delta, const FQuat& SheetRotation)
{
    if (!Pipeline || !Pipeline->GetPlan()) return;
    constexpr double Dt = 1.0/60;
    Accumulator = FMath::Min(Accumulator+Delta,4*Dt);
    const int32 Count = FMath::FloorToInt((Accumulator+1.e-8)/Dt);
    if (!Count) return;
    Accumulator = FMath::Max(0.0,Accumulator-Count*Dt);

    // A right-handed frame: horizontal, vertical, normal. Transform motion
    // separately so an orbiting camera does not generate a fictitious gust.
    auto InSheet = [&SheetRotation](FVector Local)
    {
        const FVector V = SheetRotation.UnrotateVector(Local);
        return FVector3f(V.Y,V.Z,V.X);
    };
    const FQuat Rot = RingAngles.Quaternion();
    FQuat DeltaRot = Rot * LastRotation.Inverse();
    DeltaRot.EnforceShortestArcWith(FQuat::Identity);
    const FVector3f Velocity = InSheet(((RingOffset - LastCenter)/(Count*Dt)).GetClampedToMaxSize(220));
    const FVector3f Omega = InSheet((DeltaRot.ToRotationVector()/(Count*Dt)).GetClampedToMaxSize(5));
    TArray<FDreamPipelineInvocation> Steps;
    Steps.Reserve(Count);
    for (int32 i=1; i<=Count; ++i)
    {
        const double Alpha = double(i)/Count;
        Clock += Dt;
        const FVector4f Controls[] = {
            FVector4f(InSheet(FMath::Lerp(LastCenter,RingOffset,Alpha)), bObstacle ? 1.f : 0.f),
            FVector4f(InSheet(FQuat::Slerp(LastRotation,Rot,Alpha).GetUpVector()),float(Clock)),
            FVector4f(Velocity,Wind), FVector4f(Omega,float(Dt))
        };
        auto& Step = Steps.AddDefaulted_GetRef();
        Step.Trigger = TEXT("tick");
        Step.ExternalTextures.Add(TEXT("Gas"),Gas);
        Step.ExternalTextures.Add(TEXT("Cut"),Cut);
        auto& Data = Step.Uploads.AddDefaulted_GetRef();
        Data.Name = TEXT("Pose");
        Data.Bytes.Append(reinterpret_cast<const uint8*>(Controls),sizeof(Controls));
    }
    LastCenter = RingOffset;
    LastRotation = Rot;
    FString Error;
    if (!Pipeline->ExecuteBatch(MoveTemp(Steps),Error))
    {
        LastPipelineError = Error;
        UE_LOG(LogTemp,Error,TEXT("FIRE_RING_DISPATCH_FAILED %s"),*Error);
        Pipeline.Reset();
    }
    else if (!bLogged)
    {
        UE_LOG(LogTemp,Display,TEXT("FIRE_RING_ACTIVE obstacle=%d\n%s"),bObstacle,*Pipeline->DumpLastSubmission());
        bLogged=true;
    }
}

void ADreamFireRing::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UWorld* World = GetWorld();
    if (!FApp::CanEverRender() || GUsingNullRHI || GetNetMode()==NM_DedicatedServer ||
        (!World->IsGameWorld() && World->WorldType!=EWorldType::Editor)) return;
    if (!Ring) Initialize();
    if (!Display) return;
    if (bFaceCamera)
    {
        FVector Eye = GetActorLocation()-GetActorForwardVector()*460;
        if (World->IsGameWorld() && World->GetFirstPlayerController())
        {
            FRotator View;
            World->GetFirstPlayerController()->GetPlayerViewPoint(Eye,View);
        }
        else if (!World->ViewLocationsRenderedLastFrame.IsEmpty()) Eye=World->ViewLocationsRenderedLastFrame[0];
        const FVector Ray = GetActorTransform().InverseTransformPosition(Eye);
        if (Ray.SizeSquared2D()>1) SheetYaw=(-Ray).Rotation().Yaw;
    }
    const FQuat Facing = FRotator(-9,SheetYaw,0).Quaternion();
    Ring->SetRelativeLocationAndRotation(RingOffset,RingAngles);
    Card->SetRelativeRotation(Facing);
    SectionOverlay->SetRelativeRotation(Facing);
    SectionOverlay->SetVisibility(bInspect && bObstacle);
    Display->SetScalarParameterValue(TEXT("Inspect"),bInspect?1.f:0.f);
    Simulate(DeltaSeconds,Facing);
    const float T=float(Clock);
    const float Strength = 1.f + 0.115f*FMath::Sin(12*T)+0.095f*FMath::Sin(7.41f*T)+0.075f*FMath::Cos(23.4f*T);
    Light->SetRelativeLocation(FVector(2*FMath::Cos(T*5.3),3*FMath::Sin(T*6.1),31*Strength));
    Light->SetIntensity(10.3f*Strength);
}
