#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "DreamFireRing.generated.h"

class UProceduralMeshComponent;
class UTextureRenderTarget2D;
class UMaterialInstanceDynamic;
class UPointLightComponent;
class FDreamPipelineGPU;

// The barrel mouth is the origin. RingOffset and RingAngles describe a rigid
// torus in actor space. The simulation sees its true cross-section in the card.
UCLASS(Blueprintable)
class DREAMCOMPUTESHADEREXAMPLES_API ADreamFireRing : public AActor
{
    GENERATED_BODY()
public:
    ADreamFireRing();
    virtual void Tick(float DeltaSeconds) override;
    virtual bool ShouldTickIfViewportsOnly() const override { return bPreviewInEditor; }
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring")
    FVector RingOffset = FVector(0,21,35);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring")
    FRotator RingAngles = FRotator(13,0,-19);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring")
    bool bObstacle = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring")
    bool bInspect = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring")
    bool bFaceCamera = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring")
    bool bPreviewInEditor = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fire Ring", meta=(ClampMin="-240",ClampMax="240"))
    float Wind = 0;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fire Ring")
    FString LastPipelineError;
    UFUNCTION(BlueprintCallable, CallInEditor, Category="Fire Ring")
    void ReloadPipeline();

    float SheetYaw = 0;
private:
    void Initialize();
    void Simulate(float Delta, const FQuat& SheetRotation);
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UProceduralMeshComponent> Ring;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UProceduralMeshComponent> Card;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UProceduralMeshComponent> SectionOverlay;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UPointLightComponent> Light;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UMaterialInstanceDynamic> Display;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> Gas;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> Cut;
    TSharedPtr<FDreamPipelineGPU> Pipeline;
    FVector LastCenter = FVector::ZeroVector;
    FQuat LastRotation = FQuat::Identity;
    double Clock = 0;
    double Accumulator = 0;
    bool bLogged = false;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamFireRingViewer : public APawn
{
    GENERATED_BODY()
public:
    ADreamFireRingViewer();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
private:
    void Animate(float Time);
    void Input(APlayerController& PC, float Delta);
    void MoveView();
    void Reset();
    UPROPERTY() TObjectPtr<ADreamFireRing> Lab;
    FVector2D PreviousMouse = FVector2D::ZeroVector;
    bool bHadMouse = false;
    bool bAuto = false;
    bool bCheck = false;
    bool bFilm = false;
    bool bNoObstacle = false;
    float Yaw = 0;
    float Elevation = 13;
    float Distance = 470;
    float DemoTime = 0;
    int32 Frame = -90;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamFireRingGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ADreamFireRingGameMode();
};
