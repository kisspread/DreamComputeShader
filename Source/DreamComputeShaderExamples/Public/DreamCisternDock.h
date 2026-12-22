#pragma once
#include "CoreMinimal.h"

#include "Adapters/DreamWaterProvider.h"
struct FSpillDetail;

// Circuit interface, litres and centimetres. Only the CPU model owns water.
// The host steps at 60 Hz and presents once after all substeps.
struct DREAMCOMPUTESHADEREXAMPLES_API FCisternDock final : IDreamWaterCircuit
{
    TSharedPtr<FSpillDetail> View;
    void Install(ADreamReservoirDevice& Lab) override;
    void Reset(ADreamReservoirDevice& Lab) override;
    void SetRemote(ADreamReservoirDevice& Lab,bool Far) override;
    double Accept(ADreamReservoirDevice& Lab,double Litres) override;
    void Step(ADreamReservoirDevice& Lab) override;
    void Present(ADreamReservoirDevice& Lab,double Dt,double Reservoir,double ToSource,double ToReserve,bool Pumping,bool High) override;
    void Drag(ADreamReservoirDevice& Lab,int32 Pot,FVector2D Point) override;
    double OnSite(const ADreamReservoirDevice& Lab) const override;
};
