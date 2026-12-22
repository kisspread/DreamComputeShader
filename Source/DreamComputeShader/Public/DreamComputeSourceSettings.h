// SPDX-License-Identifier: MIT
#pragma once

#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "DreamComputeSourceSettings.generated.h"

/** One section of the shared DefaultDreamSource.ini. Plugin roots are fixed. */
UCLASS(Config=DreamSource, DefaultConfig, meta=(DisplayName="Compute"))
class DREAMCOMPUTESHADER_API UDreamComputeSourceSettings : public UDeveloperSettings
{
    GENERATED_BODY()
public:
    UDreamComputeSourceSettings();

    UPROPERTY(Config, EditAnywhere, Category="Source", meta=(RelativeToGameDir))
    FDirectoryPath SourceDirectory;

    /** Watch .dcomp files and their external kernels in the editor only. */
    UPROPERTY(Config, EditAnywhere, Category="Source")
    bool bAutoReload = true;

    /** Allow local Dream MCP requests. -NoDreamMCP always takes precedence. */
    UPROPERTY(Config, EditAnywhere, Category="Tools")
    bool bEnableMCP = true;

    virtual FName GetContainerName() const override { return TEXT("Project"); }
    virtual FName GetCategoryName() const override { return TEXT("Dream Source"); }
    virtual FName GetSectionName() const override { return TEXT("Compute"); }
};
