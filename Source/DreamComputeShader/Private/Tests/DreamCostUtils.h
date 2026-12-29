#pragma once

#include "RenderGraphUtils.h"
#pragma push_macro("FindResource")
#include "ID3D12DynamicRHI.h"
#pragma pop_macro("FindResource")

namespace DreamCost
{
// Distinct placed address ranges, not a sum of per-pass allocation requests.
struct FFootprint
{
    TMap<uint64,uint64> Sizes;
    void Record(FRHIBuffer* Buffer)
    {
        auto* RHI=GetID3D12DynamicRHI();
        auto* Native=RHI->RHIGetResource(Buffer);
        auto* Device=RHI->RHIGetDevice(RHI->RHIGetResourceDeviceIndex(Buffer));
        const auto Desc=Native->GetDesc();
        Sizes.Add(Native->GetGPUVirtualAddress(),Device->GetResourceAllocationInfo(0,1,&Desc).SizeInBytes);
    }
    uint64 Bytes() const
    {
        uint64 Total=0;
        for (const auto& Pair:Sizes) Total+=Pair.Value;
        return Total;
    }
};

inline void Stamp(FRDGBuilder& Graph,FRenderQueryRHIRef Query)
{
    Graph.AddPass(RDG_EVENT_NAME("Dcs.CostStamp"),ERDGPassFlags::None,
        [Query](FRHICommandList& Cmd){ Cmd.EndRenderQuery(Query); });
}
}
