#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Pawn.h"
#include "DreamCisternLab.generated.h"

class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTextureRenderTarget2D;
struct FCisternRuntime;

UCLASS(Blueprintable)
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternLab : public AActor
{
    GENERATED_BODY()
public:
    ADreamCisternLab();
    virtual void Tick(float Delta) override;
    virtual bool ShouldTickIfViewportsOnly() const override {return true;}
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics",meta=(ClampMin="0",ClampMax="1"))
    float Valve=0;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics")
    bool bSupply=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics")
    bool bDrain=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics")
    bool bPaused=false;
    UPROPERTY(EditAnywhere,BlueprintReadWrite,Category="Hydraulics")
    bool bBypass=false;
    UPROPERTY(EditAnywhere,BlueprintReadOnly,Category="Hydraulics",meta=(ClampMin="1",ClampMax="20"))
    int32 TankCount=1;
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Hydraulics") FString PipelineError;
    UFUNCTION(BlueprintCallable,CallInEditor,Category="Hydraulics") void ResetWater();
    UFUNCTION(BlueprintCallable,CallInEditor,Category="Hydraulics") void ReloadWater();
    UFUNCTION(BlueprintPure,Category="Hydraulics") double StoredLiters() const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") double FloorLiters() const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") double ContainerLiters(int32 Index) const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") double BalanceErrorLiters() const;
    UFUNCTION(BlueprintPure,Category="Hydraulics") FVector ContainerLocation(int32 Index) const;
    TSharedPtr<FCisternRuntime> Runtime;
protected:
    // Optional fixed-step controller supplied by a host game. The original demo
    // still owns its clock and inputs when the hook returns false.
    virtual bool DriveCircuit(double Delta) { return false; }
private:
    friend struct FCisternDock;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> DetailAtlas;
    void Setup();
    void Present(double Dt);
    void UpdateFloor(double Dt,bool bReset);
    UPROPERTY(Transient,DuplicateTransient) TArray<TObjectPtr<UProceduralMeshComponent>> Parts;
    UPROPERTY(Transient,DuplicateTransient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Liquids;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> HeightMap;
    UPROPERTY(Transient,DuplicateTransient) TObjectPtr<UTextureRenderTarget2D> NormalMap;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternViewer : public APawn
{
    GENERATED_BODY()
public:
    ADreamCisternViewer();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    UPROPERTY() TObjectPtr<ADreamCisternLab> Lab;
    bool bShowPanel=true;
private:
    void Animate(float Time);
    void HandleInput(APlayerController& PC,float Delta);
    void View();
    FVector Focus=FVector(-32,0,75);
    float Yaw=-116,Pitch=26,Distance=848,Elapsed=0;
    FVector2D Mouse0=FVector2D::ZeroVector;
    bool bHadMouse=false,bDemo=false,bCheck=false,bFilm=false;
    int32 Frame=-70;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternHUD : public AHUD
{
    GENERATED_BODY()
    virtual void DrawHUD() override;
};

UCLASS()
class DREAMCOMPUTESHADEREXAMPLES_API ADreamCisternGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ADreamCisternGameMode();
};
