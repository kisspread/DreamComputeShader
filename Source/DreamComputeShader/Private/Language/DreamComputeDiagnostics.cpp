// SPDX-License-Identifier: MIT
#include "DreamComputeDiagnostics.h"

namespace DreamCompute
{
TConstArrayView<FDiagnosticInfo> Catalog()
{
    static constexpr FDiagnosticInfo Items[] = {
#define DCS_DIAGNOSTIC(Name, Number, Stage, Cause, Fix) { ECode::Name, TEXT(#Name), TEXT(#Stage), TEXT(Cause), TEXT(Fix) },
#include "DreamComputeDiagnostics.def"
#undef DCS_DIAGNOSTIC
    };
    return MakeArrayView(Items);
}

const FDiagnosticInfo& FDiagnostic::Info() const
{
    for (const auto& Item : Catalog())
        if (Item.Code == Code) return Item;
    static constexpr FDiagnosticInfo Empty{ECode::None, TEXT("None"), TEXT(""), TEXT(""), TEXT("")};
    return Empty;
}

FString FDiagnostic::Id() const
{
    return FString::Printf(TEXT("DCS%04d"), static_cast<int32>(Code));
}

FString FDiagnostic::Format() const
{
    if (Code == ECode::None) return {};
    return FString::Printf(TEXT("%s:%d:%d: error %s: %s"), *Span.File, Span.Line, Span.Column, *Id(), *Message);
}
}
