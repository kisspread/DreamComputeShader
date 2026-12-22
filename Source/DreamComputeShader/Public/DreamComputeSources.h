// SPDX-License-Identifier: MIT
#pragma once

#include "CoreMinimal.h"

namespace DreamCompute::Sources
{
    /** Empty prefix for project sources, Plugin.Name: for a plugin. */
    struct FRoot
    {
        FString Prefix;
        FString Directory;
    };

    DREAMCOMPUTESHADER_API FString ProjectRoot();
    DREAMCOMPUTESHADER_API TArray<FRoot> Roots();
    /** Resolve project, plugin: (DCS), Plugin.Name: and legacy filesystem paths. */
    DREAMCOMPUTESHADER_API FString Resolve(const FString& Source);

#if WITH_EDITOR
    DREAMCOMPUTESHADER_API void OpenExternalEditor(const FString& File);
#endif

    /** Remote requests can only read .dcs from registered source roots. */
    DREAMCOMPUTESHADER_API bool ResolveRequest(const FString& Source, FString& File, FString& Root);
    DREAMCOMPUTESHADER_API bool IsAllowedFile(const FString& File, const FString& Root, const TCHAR* Extension);
    DREAMCOMPUTESHADER_API FString DisplayName(const FString& File);
}
