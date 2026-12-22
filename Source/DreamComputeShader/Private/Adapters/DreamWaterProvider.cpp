// SPDX-License-Identifier: MIT
#include "Adapters/DreamWaterProvider.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "Misc/App.h"
#include "RHI.h"

FName IDreamWaterProvider::Feature()
{
    static const FName Water(TEXT("DreamCompute.Water"));
    return Water;
}

IDreamWaterProvider* IDreamWaterProvider::Find()
{
    IModularFeatures& Features = IModularFeatures::Get();
    return Features.IsModularFeatureAvailable(Feature()) ? &Features.GetModularFeature<IDreamWaterProvider>(Feature()) : nullptr;
}

ADreamReservoirDevice::ADreamReservoirDevice()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Tray")));
}

void ADreamReservoirDevice::Tick(float Delta)
{
    Super::Tick(Delta);
    if (!FApp::CanEverRender() || GUsingNullRHI || GetNetMode()==NM_DedicatedServer ||
        (!GetWorld()->IsGameWorld() && GetWorld()->WorldType!=EWorldType::Editor)) return;
    if (!Reservoir)
    {
        auto* Provider = IDreamWaterProvider::Find();
        UClass* Type = Provider ? Provider->ReservoirClass() : nullptr;
        if (!Type || !Type->IsChildOf(UDreamReservoirComponent::StaticClass()))
        {
            PipelineError = TEXT("No Dream Compute reservoir provider has registered.");
            return;
        }
        Reservoir = NewObject<UDreamReservoirComponent>(this, Type, NAME_None, RF_Transient | RF_DuplicateTransient);
        Reservoir->RegisterComponent();
        PipelineError.Reset();
        Reservoir->Setup();
    }
    if (Reservoir->IsReady() && !DriveCircuit(Delta) && !bPaused) Reservoir->Advance(Delta);
}

void ADreamReservoirDevice::ResetWater() { if (Reservoir) Reservoir->ResetWater(); }
void ADreamReservoirDevice::ReloadWater() { if (Reservoir) Reservoir->ReloadWater(); }
double ADreamReservoirDevice::StoredLiters() const { return Reservoir ? Reservoir->StoredLiters() : 0; }
double ADreamReservoirDevice::FloorLiters() const { return Reservoir ? Reservoir->FloorLiters() : 0; }
double ADreamReservoirDevice::ContainerLiters(int32 Index) const { return Reservoir ? Reservoir->ContainerLiters(Index) : 0; }
double ADreamReservoirDevice::BalanceErrorLiters() const { return Reservoir ? Reservoir->BalanceErrorLiters() : 0; }
FVector ADreamReservoirDevice::ContainerLocation(int32 Index) const
{
    return Reservoir ? Reservoir->ContainerLocation(Index) : FVector::ZeroVector;
}

double ADreamReservoirDevice::OutletLitersPerSecond() const
{
    return Reservoir ? Reservoir->OutletLitersPerSecond() : 0;
}

bool ADreamReservoirDevice::TryGetImpact(FVector& WorldPoint, float& LitersPerSecond) const
{
    WorldPoint = FVector::ZeroVector;
    LitersPerSecond = 0;
    return Reservoir && Reservoir->TryGetImpact(WorldPoint, LitersPerSecond);
}
