// SPDX-License-Identifier: MIT
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Features/IModularFeature.h"
#include "GameFramework/Actor.h"
#include "DreamWaterProvider.generated.h"

class ADreamGridSurface;
class ADreamReservoirDevice;
class UMaterialInterface;

/** Optional coupling to a CPU circuit. Lengths in cm, water in litres, positive outflow in L/s. */
struct DREAMCOMPUTESHADER_API IDreamWaterCircuit
{
    virtual ~IDreamWaterCircuit() = default;
    double Effluent=0, Initial=0, InTray=0, InAir=0, InPots=0, Flow=0, Captured=0;
    double CrateZ=0, Travel=0;
    int32 DetailSteps=0, FloorSteps=0;
    bool bRemote=false;

    virtual void Install(ADreamReservoirDevice& Lab) = 0;
    virtual void Reset(ADreamReservoirDevice& Lab) = 0;
    virtual void SetRemote(ADreamReservoirDevice& Lab, bool Far) = 0;
    virtual double Accept(ADreamReservoirDevice& Lab, double Litres) = 0;
    virtual void Step(ADreamReservoirDevice& Lab) = 0;
    virtual void Present(ADreamReservoirDevice& Lab, double Dt, double Reservoir, double ToSource,
                         double ToReserve, bool Pumping, bool High) = 0;
    virtual void Drag(ADreamReservoirDevice& Lab, int32 Pot, FVector2D Point) = 0;
    virtual double OnSite(const ADreamReservoirDevice& Lab) const = 0;
};

/** Runtime interface. A provider owns its own solver, mesh components and materials. */
UCLASS(Abstract, Transient)
class DREAMCOMPUTESHADER_API UDreamReservoirComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    virtual void Setup() PURE_VIRTUAL(UDreamReservoirComponent::Setup, );
    virtual bool IsReady() const PURE_VIRTUAL(UDreamReservoirComponent::IsReady, return false;);
    virtual void Advance(float DeltaSeconds) PURE_VIRTUAL(UDreamReservoirComponent::Advance, );
    virtual void ResetWater() PURE_VIRTUAL(UDreamReservoirComponent::ResetWater, );
    virtual void ReloadWater() PURE_VIRTUAL(UDreamReservoirComponent::ReloadWater, );
    virtual double StoredLiters() const PURE_VIRTUAL(UDreamReservoirComponent::StoredLiters, return 0;);
    virtual double FloorLiters() const PURE_VIRTUAL(UDreamReservoirComponent::FloorLiters, return 0;);
    virtual double ContainerLiters(int32 Index) const PURE_VIRTUAL(UDreamReservoirComponent::ContainerLiters, return 0;);
    virtual double BalanceErrorLiters() const PURE_VIRTUAL(UDreamReservoirComponent::BalanceErrorLiters, return 0;);
    virtual FVector ContainerLocation(int32 Index) const PURE_VIRTUAL(UDreamReservoirComponent::ContainerLocation, return {};);
    virtual double OutletLitersPerSecond() const { return 0; }
    virtual bool TryGetImpact(FVector& WorldPoint, float& LitersPerSecond) const { return false; }
    virtual TSharedPtr<IDreamWaterCircuit> CreateCircuit() { return {}; }
};

/** Shared control surface. A custom circuit can take ownership of stepping without advancing the default clock. */
UCLASS(Abstract, Blueprintable)
class DREAMCOMPUTESHADER_API ADreamReservoirDevice : public AActor
{
    GENERATED_BODY()
public:
    ADreamReservoirDevice();
    virtual void Tick(float Delta) override;
    virtual bool ShouldTickIfViewportsOnly() const override { return true; }
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics",meta=(ClampMin="0",ClampMax="1"))
    float Valve=0;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics") bool bSupply=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics") bool bDrain=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics") bool bPaused=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics") bool bBypass=false;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Hydraulics",meta=(ClampMin="1",ClampMax="20")) int32 TankCount=1;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Hydraulics") FString PipelineError;
    UFUNCTION(BlueprintCallable,CallInEditor,Category="Hydraulics") void ResetWater();
    UFUNCTION(BlueprintCallable,CallInEditor,Category="Hydraulics") void ReloadWater();
    UFUNCTION(BlueprintPure,Category="Hydraulics") double StoredLiters() const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") double FloorLiters() const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") double ContainerLiters(int32 Index) const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") double BalanceErrorLiters() const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") FVector ContainerLocation(int32 Index) const;
    UFUNCTION(BlueprintPure, Category="Hydraulics") double OutletLitersPerSecond() const;
    /** Strongest current contact of the main outlet. Pure CPU data, no GPU fence. */
    UFUNCTION(BlueprintPure, Category="Hydraulics") bool TryGetImpact(FVector& WorldPoint, float& LitersPerSecond) const;
    UDreamReservoirComponent* GetReservoir() const { return Reservoir; }

protected:
    virtual bool DriveCircuit(double Delta) { return false; }
private:
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UDreamReservoirComponent> Reservoir;
};

/** Optional provider. A consumer can be built against the runtime API without linking scene examples. */
struct DREAMCOMPUTESHADER_API IDreamWaterProvider : IModularFeature
{
    static FName Feature();
    static IDreamWaterProvider* Find();
    virtual UClass* ReservoirClass() const = 0;
    virtual UClass* FlowClass() const = 0;
    virtual bool InitializeBed(ADreamGridSurface& Surface, UMaterialInterface* Terrain, FString& Error) const = 0;
    virtual float SampleBed(const ADreamGridSurface& Surface, FVector2D Point) const = 0;
};
