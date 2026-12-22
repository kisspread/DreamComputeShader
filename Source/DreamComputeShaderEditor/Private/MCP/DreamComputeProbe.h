#pragma once
#include "MCP/DreamComputeMCPEndpoint.h"
#include "DreamPipelineLanguage.h"

namespace UE::DreamCompute::Editor::MCP
{
    FResult RunProbe(const FActionCall& Call, const FDreamPipelinePlan& Plan, bool bLocal);
    void ResetProbes();
}
