#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DreamPipelineGPU.h"
#include "DreamPipelineActor.generated.h"

class USplineComponent;
class UInputComponent;
class APlayerController;
class UStaticMesh;
class UMaterialInterface;
class UDreamInstanceComponent;

USTRUCT(BlueprintType)
struct FDreamSceneEventPacket
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly) FName Channel;
    UPROPERTY(BlueprintReadOnly) int32 Count = 0;
    UPROPERTY(BlueprintReadOnly) int64 AvailableCount = 0;
    UPROPERTY(BlueprintReadOnly) int32 Stride = 0;
    UPROPERTY(BlueprintReadOnly) FString Error;
    UPROPERTY(BlueprintReadOnly) TArray<uint8> Bytes;
};
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDreamSceneEventReceived, const FDreamSceneEventPacket&, Packet);

/** A host for a .dcs instance. The program owns the algorithm and named scene outputs. */
UCLASS()
class DREAMCOMPUTESHADER_API ADreamPipelineActor : public AActor
{
    GENERATED_BODY()
public:
    ADreamPipelineActor();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipeline")
    TObjectPtr<USplineComponent> Path;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    FString PipelineFile = TEXT("plugin:SplineStairs.dcs");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    TMap<FName, double> Parameters;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    TMap<FName, TObjectPtr<UStaticMesh>> MeshSlots;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    TMap<FName, TObjectPtr<UMaterialInterface>> MaterialSlots;

    /** Fixed addressing per spline segment preserves subsequent segment IDs when a segment changes length. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline|Spline", meta=(ClampMin="1",ClampMax="1024"))
    int32 SlotsPerSegment = 64;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    FVector LocalBoundsExtent = FVector(20000);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    bool bRunSimulation = true;

    UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category="Pipeline")
    FString LastError;

    UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category="Pipeline")
    FString LastWork;

    UPROPERTY(BlueprintAssignable, Category="Pipeline|Events") FDreamSceneEventReceived OnGPUEvent;
    UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category="Pipeline|Events") FDreamSceneEventPacket LastPacket;
    UPROPERTY(VisibleAnywhere, Transient, BlueprintReadOnly, Category="Pipeline|Events") int32 ReceivedPackets = 0;
    UFUNCTION(BlueprintCallable, Category="Pipeline|Events") bool RequestNextEvents(FName Channel);

    UFUNCTION(BlueprintCallable, CallInEditor, Category="Pipeline") bool ReloadPipeline();
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Pipeline") bool ResetPipeline();
#if WITH_EDITOR
    UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Open Pipeline File", ToolTip="Open this actor's current pipeline source in a text editor."))
    void OpenPipelineFile() const;
#endif
    UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Reload .dcs and keep state")) void ApplyPipelineChanges() { ReloadPipeline(); }
    UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Reset GPU state and rebuild")) void ReinitializePipeline() { ResetPipeline(); }
    UFUNCTION(BlueprintCallable, Category="Pipeline") bool UpdateInputs(bool bFull = false);
    UFUNCTION(BlueprintCallable, Category="Pipeline") bool StepSimulation(float DeltaSeconds);
    UFUNCTION(BlueprintCallable, Category="Pipeline") FString DumpPlan() const;
    UFUNCTION(BlueprintCallable, Category="Pipeline|Inspection") TArray<float> InspectFloats(FName Resource) const;
    UFUNCTION(BlueprintCallable, Category="Pipeline|Inspection") TArray<int32> InspectIntegers(FName Resource) const;

    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual bool ShouldTickIfViewportsOnly() const override { return true; }
    virtual void OnConstruction(const FTransform& Transform) override;
#if WITH_EDITOR
    virtual void PostEditUndo() override;
#endif

protected:
    /** Populate project-defined named uploads and dirty spans before a changed graph executes. */
    virtual bool GatherSceneInputs(const FDreamPipelinePlan&, FDreamPipelineInvocation&, bool bFull, FString& Error) { return true; }

private:
    UPROPERTY(Transient, DuplicateTransient, NonTransactional) TArray<TObjectPtr<UDreamInstanceComponent>> DrawComponents;
    FDreamPipelineGPU GPU;
    UPROPERTY(Transient, DuplicateTransient) TObjectPtr<UInputComponent> ActionInput;
    TWeakObjectPtr<APlayerController> ActionPlayer;
    TMap<FName, uint32> PendingButtonEvents;
    void RefreshActionPlayer();
    void DetachActionPlayer();
    void CountButtonEvent(FName Action);
    FString LastSource;
    TMap<FName, double> PreviousParameters;
    TArray<FVector4f> Samples, Tangents, EndpointSides;
    struct FSegmentSignature
    {
        FVector Points[4];
        FVector Directions[2];
        bool Matches(const FSegmentSignature& Other) const;
    };
    TArray<FSegmentSignature> SegmentsLastSeen;
    int32 LastVersion = INDEX_NONE;
    int32 LastSlots = 0;
    int32 LastOccupiedEnd = 0;
    double NextReloadTime = 0;
    bool bForceOutputRefresh = true;
    bool bFullUpdate = true;
    uint64 OutputGeneration = 0;
    TSet<FName> RequestedEvents;
    bool Load(bool bReset);
    void BindOutputs();
    void PublishOutputs(const FDreamPipelineInvocation& I);
    bool ExecuteWithEvents(FDreamPipelineInvocation& I, FString& Error);
    bool Fail(const FString& Text);
    FDreamPipelineInvocation MakeInvocation(FName Trigger) const;
};
