#pragma once

#include "Adapters/DreamWaterProvider.h"
#include "DreamCisternComponent.generated.h"

class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTextureRenderTarget2D;
struct FCisternRuntime;

UCLASS(Transient)
class UDreamCisternComponent final : public UDreamReservoirComponent
{
    GENERATED_BODY()
public:
    virtual void Setup() override;
    virtual void Advance(float Delta) override;
    virtual bool IsReady() const override;
    virtual void ResetWater() override;
    virtual void ReloadWater() override;
    virtual double StoredLiters() const override;
    virtual double FloorLiters() const override;
    virtual double ContainerLiters(int32 Index) const override;
    virtual double BalanceErrorLiters() const override;
    virtual FVector ContainerLocation(int32 Index) const override;
    virtual double OutletLitersPerSecond() const override;
    virtual bool TryGetImpact(FVector& WorldPoint, float& LitersPerSecond) const override;
    virtual TSharedPtr<IDreamWaterCircuit> CreateCircuit() override;

private:
    friend struct FCisternDock;
    ADreamReservoirDevice& Device() const { return *CastChecked<ADreamReservoirDevice>(GetOwner()); }
    TSharedPtr<FCisternRuntime> Runtime;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> DetailAtlas;
    void Present(double Dt);
    void UpdateFloor(double Dt,bool bReset);
    UPROPERTY(Transient,DuplicateTransient) TArray<TObjectPtr<UProceduralMeshComponent>> Parts;
    UPROPERTY(Transient,DuplicateTransient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Liquids;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> HeightMap;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> NormalMap;
};
