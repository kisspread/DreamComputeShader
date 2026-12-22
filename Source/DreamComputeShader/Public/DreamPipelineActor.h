#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DreamPipelineGPU.h"
#include "DreamPipelineActor.generated.h"

namespace DreamCompute { class FSourceProgram; }
class USplineComponent;
class UInputComponent;
class APlayerController;
class UStaticMesh;
class UMaterialInterface;
class UDreamInstanceComponent;
class UDreamTriangleMeshComponent;

USTRUCT(BlueprintType)
struct FDreamSceneEventPacket
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Dream Pipeline|Events") FName Channel;
    UPROPERTY(BlueprintReadOnly, Category="Dream Pipeline|Events") int32 Count = 0;
    UPROPERTY(BlueprintReadOnly, Category="Dream Pipeline|Events") int64 AvailableCount = 0;
    UPROPERTY(BlueprintReadOnly, Category="Dream Pipeline|Events") int32 Stride = 0;
    UPROPERTY(BlueprintReadOnly, Category="Dream Pipeline|Events") FString Error;
    UPROPERTY(BlueprintReadOnly, Category="Dream Pipeline|Events") TArray<uint8> Bytes;
};
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FDreamSceneEventReceived, const FDreamSceneEventPacket&, Packet);

/** A host for a .dcomp instance. The program owns the algorithm and named scene outputs. */
UCLASS()
class DREAMCOMPUTESHADER_API ADreamPipelineActor : public AActor
{
    GENERATED_BODY()
public:
    ADreamPipelineActor();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Pipeline")
    TObjectPtr<USplineComponent> Path;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Pipeline")
    FString PipelineFile = TEXT("plugin:SplineStairs.dcomp");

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

    /** Zero forwards frame delta. A positive rate accumulates elapsed time into fixed solver steps. */
    UPROPERTY(EditAnywhere, Category="Pipeline|Clock", meta=(ClampMin="0", ClampMax="480"))
    int32 FixedStepHz = 0;
    UPROPERTY(EditAnywhere, Category="Pipeline|Clock", meta=(ClampMin="1", ClampMax="32"))
    int32 MaxCatchUpSteps = 8;
    UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Clock")
    double DroppedSimulationSeconds = 0;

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
    UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Reload .dcomp and keep state")) void ApplyPipelineChanges() { ReloadPipeline(); }
    UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Reset GPU state and rebuild")) void ReinitializePipeline() { ResetPipeline(); }
    UFUNCTION(BlueprintCallable, Category="Pipeline") bool UpdateInputs(bool bFull = false);
    UFUNCTION(BlueprintCallable, Category="Pipeline") bool StepSimulation(float DeltaSeconds);
    UFUNCTION(BlueprintCallable, Category="Pipeline") bool AdvanceSimulation(float ElapsedSeconds);
    UFUNCTION(BlueprintCallable, Category="Pipeline") bool RunCustomEvent(FName Trigger);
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
    void InvalidateSceneInputs() { bFullUpdate = true; }
    /** Populate project-defined named uploads and dirty spans before a changed graph executes. */
    virtual bool GatherSceneInputs(const FDreamPipelinePlan&, FDreamPipelineInvocation&, bool bFull, FString& Error) { return true; }
    /** Bind host-owned resources before init, tick and changed work, including fixed-step batches. */
    virtual bool BindSimulationResources(const FDreamPipelinePlan&, FDreamPipelineInvocation&, FString& Error) { return true; }

private:
    UPROPERTY(Transient, DuplicateTransient, NonTransactional) TArray<TObjectPtr<UDreamInstanceComponent>> DrawComponents;
    UPROPERTY(Transient, DuplicateTransient, NonTransactional) TArray<TObjectPtr<UDreamTriangleMeshComponent>> TriangleMeshComponents;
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
    TSharedPtr<DreamCompute::FSourceProgram> SourceProgram;
    FString RequestedSource;
    uint64 SourceRevision = 0;
    bool bForceOutputRefresh = true;
    bool bFullUpdate = true;
    bool bNeedsInitialization = true;
    uint64 OutputGeneration = 0;
    TSet<FName> RequestedEvents;
    double StepRemainder = 0;
    FDreamPipelineInvocation MakeTickInvocation(float DeltaSeconds);
    bool Load(bool bReset, bool bForce = false);
    void BindOutputs();
    void PublishOutputs(const FDreamPipelineInvocation& I);
    bool ExecuteWithEvents(FDreamPipelineInvocation& I, FString& Error);
    bool Fail(const FString& Text);
    FDreamPipelineInvocation MakeInvocation(FName Trigger) const;
};
