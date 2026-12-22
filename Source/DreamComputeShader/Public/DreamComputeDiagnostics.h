// SPDX-License-Identifier: MIT
#pragma once

#include "DreamPipelineLanguage.h"

namespace DreamCompute
{
    enum class ECode : uint16
    {
        None = 0,
#define DCS_DIAGNOSTIC(Name, Number, Stage, Cause, Fix) Name = Number,
#include "DreamComputeDiagnostics.def"
#undef DCS_DIAGNOSTIC
    };

    struct FDiagnosticInfo
    {
        ECode Code;
        const TCHAR* Name;
        const TCHAR* Stage;
        const TCHAR* Cause;
        const TCHAR* Fix;
    };

    DREAMCOMPUTESHADER_API TConstArrayView<FDiagnosticInfo> Catalog();

    struct DREAMCOMPUTESHADER_API FDiagnostic
    {
        ECode Code = ECode::None;
        FDreamSourceSpan Span;
        FString Message;
        const FDiagnosticInfo& Info() const;
        FString Id() const;
        FString Format() const;
    };

    struct FCompileOptions
    {
        int32 BatchSize = 1;
        // For protocol clients restrict the unit and its imports to this source root.
        FString RestrictedRoot;
        // Includes failed imports, so creating a missing file can trigger a retry.
        TArray<FString>* Dependencies = nullptr;
    };

    /** Front end only. An error leaves the caller's previous plan intact. */
    DREAMCOMPUTESHADER_API bool CheckFile(const FString& Filename, FDreamPipelinePlan& Plan,
        FDiagnostic& Diagnostic, const FCompileOptions& Options = {});
}
