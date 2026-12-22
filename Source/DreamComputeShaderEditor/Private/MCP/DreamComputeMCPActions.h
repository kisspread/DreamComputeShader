// SPDX-License-Identifier: MIT
#pragma once
#include "MCP/DreamComputeMCPEndpoint.h"

namespace UE::DreamCompute::Editor::MCP
{
    /** The CLI and endpoint use the same action implementation. Only the CLI accepts local paths. */
    FResult RunAction(const FActionCall& Call, bool bLocalCLI = false);
    void RegisterDreamComputeMCPActions(FEndpoint& Endpoint);
    void ResetDreamComputeMCPActionState();
}
