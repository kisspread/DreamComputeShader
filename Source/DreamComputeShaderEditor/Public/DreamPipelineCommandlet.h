#pragma once

#include "Commandlets/Commandlet.h"
#include "DreamPipelineCommandlet.generated.h"

/** Validate a .dcomp execution plan without launching a render device. */
UCLASS()
class DREAMCOMPUTESHADEREDITOR_API UDreamPipelineCommandlet : public UCommandlet
{
    GENERATED_BODY()
  public:
    UDreamPipelineCommandlet();
    virtual int32 Main(const FString &Params) override;
};
