#pragma once

#include "RenderGraphBuilder.h"
#include "RHICommandList.h"

namespace DreamSubmitTrace
{
// Game thread only. Copied into the render command when submitting the A/B control.
inline bool bControl = false;

// Render thread only. The extra queries run in a separate diagnostic replay,
// never in the samples measuring end-to-end latency.
inline TArray<FRenderQueryRHIRef>* Queries = nullptr;
inline int32 Single = 0, Fused = 0, Pack = 0, Clamp = 0;

inline void Stamp(FRDGBuilder& Graph)
{
    if (!Queries) return;
    auto Query = RHICreateRenderQuery(RQT_AbsoluteTime);
    Queries->Add(Query);
    Graph.AddPass(RDG_EVENT_NAME("Dcs.SubmitStamp"), ERDGPassFlags::None,
        [Query](FRHICommandList& Cmd) { Cmd.EndRenderQuery(Query); });
}
}
