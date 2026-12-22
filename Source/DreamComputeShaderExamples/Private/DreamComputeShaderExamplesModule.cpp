#include "Modules/ModuleManager.h"
#include "Features/IModularFeatures.h"
#include "Cistern/DreamCisternComponent.h"
#include "DreamWatershed.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
#include "DreamMedievalTown.h"
#include "EdMode.h"
#include "EditorModeManager.h"
#include "EditorModeRegistry.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "UnrealClient.h"

class FTownBrushMode final : public FEdMode
{
    TWeakObjectPtr<ADreamMedievalTown> Target;
    FViewport* StrokeViewport = nullptr;
    TOptional<FVector2D> Hover;
    void Pick(FEditorViewportClient* C,FViewport* V)
    {
        Hover.Reset();
        if (!C || !V || !C->IsLevelEditorClient() || V->KeyState(EKeys::LeftAlt) || V->KeyState(EKeys::RightAlt)
            || V->KeyState(EKeys::RightMouseButton) || V->KeyState(EKeys::MiddleMouseButton)) return;
        const auto Ray=C->GetCursorWorldLocationFromMousePos();
        if (!StrokeViewport) Target.Reset();
        double Best=TNumericLimits<double>::Max();
        for (TActorIterator<ADreamMedievalTown> It(C->GetWorld()); It; ++It)
        {
            FVector2D P;
            if ((StrokeViewport && Target.Get()!=*It) || It->IsHiddenEd() || !It->RayToTerrain(Ray.GetOrigin(),Ray.GetDirection(),P)) continue;
            const double Dist=FVector::DistSquared(It->GroundWorld(P),Ray.GetOrigin());
            if (Dist<Best) { Hover=P; Target=*It; Best=Dist; }
        }
    }
    void Release()
    {
        if (StrokeViewport && StrokeViewport->HasMouseCapture()) StrokeViewport->CaptureMouse(false);
        StrokeViewport=nullptr;
    }
public:
    virtual bool UsesTransformWidget() const override { return false; }
    virtual bool InputKey(FEditorViewportClient* C,FViewport* V,FKey K,EInputEvent E) override
    {
        if (K==EKeys::Escape && E==IE_Pressed)
        {
            if (Target.IsValid()) Target->CancelTownStroke();
            Release(); GetModeManager()->ActivateDefaultMode(); return true;
        }
        if (StrokeViewport==V && K==EKeys::LeftMouseButton && E==IE_Released)
        {
            Pick(C,V);
            if (Target.IsValid())
            {
                if (Hover.IsSet()) { Target->ExtendTownStroke(*Hover); Target->FinishTownStroke(); }
                else Target->CancelTownStroke();
            }
            Release(); V->Invalidate(); return true;
        }
        if (E==IE_Pressed)
        {
            Pick(C,V);
            if (Target.IsValid() && Hover.IsSet())
            {
                if (K==EKeys::LeftMouseButton)
                {
                    if (Target->bSelectionTool) Target->SelectTownStroke(*Hover);
                    else if (Target->BeginTownStroke(Target->Brush,*Hover)) { StrokeViewport=V; V->CaptureMouse(true); }
                    return true;
                }
                if (Target->BrushShortcut(K)) { V->Invalidate(); return true; }
            }
        }
        return FEdMode::InputKey(C,V,K,E);
    }
    virtual bool MouseMove(FEditorViewportClient* C,FViewport* V,int32 X,int32 Y) override
    {
        Pick(C,V);
        if (Target.IsValid() && Hover.IsSet() && StrokeViewport==V) Target->ExtendTownStroke(*Hover);
        V->Invalidate(); return StrokeViewport==V;
    }
    virtual bool CapturedMouseMove(FEditorViewportClient* C,FViewport* V,int32 X,int32 Y) override { return MouseMove(C,V,X,Y); }
    virtual bool LostFocus(FEditorViewportClient* C,FViewport* V) override
    {
        if (StrokeViewport==V && Target.IsValid()) Target->CancelTownStroke();
        Release(); Hover.Reset(); return FEdMode::LostFocus(C,V);
    }
    virtual void Tick(FEditorViewportClient* C,float D) override
    {
        FEdMode::Tick(C,D);
        if (Target.IsValid() && C->GetWorld()==Target->GetWorld()) Target->DrawBrush(Hover);
    }
    virtual void Exit() override
    {
        if (Target.IsValid()) Target->CancelTownStroke();
        Release(); Target.Reset(); Hover.Reset(); FEdMode::Exit();
    }
};
#endif

#if !UE_BUILD_SHIPPING
namespace DreamComputePackage { void Register(); void Unregister(); }
#endif

class FDreamComputeShaderExamplesModule : public IModuleInterface, public IDreamWaterProvider
{
    virtual UClass* ReservoirClass() const override { return UDreamCisternComponent::StaticClass(); }
    virtual UClass* FlowClass() const override { return ADreamWatershed::StaticClass(); }

    virtual bool InitializeBed(ADreamGridSurface& Surface, UMaterialInterface* Terrain, FString& Error) const override
    {
        auto& Reach = *CastChecked<ADreamWatershed>(&Surface);
        Reach.TerrainMaterial = Terrain;
        Reach.bUseBakedInitial = false;
        if (Reach.ResetPipeline() && Reach.RecaptureTerrain() && Reach.RestartReach(true)) return true;
        Error = Reach.RiverMessage + TEXT(" ") + Reach.LastError;
        return false;
    }

    virtual float SampleBed(const ADreamGridSurface& Surface, FVector2D Point) const override
    {
        return CastChecked<ADreamWatershed>(&Surface)->SampleBedLocal(Point);
    }

    void StartupModule() override
    {
        IModularFeatures::Get().RegisterModularFeature(Feature(), this);
#if !UE_BUILD_SHIPPING
        DreamComputePackage::Register();
#endif
#if WITH_EDITOR
        if (GIsEditor) FEditorModeRegistry::Get().RegisterMode<FTownBrushMode>(TEXT("EM_DreamTown"),
            NSLOCTEXT("DreamTown","BrushMode","Town Brush"),FSlateIcon(),false);
#endif
    }
    void ShutdownModule() override
    {
#if !UE_BUILD_SHIPPING
        DreamComputePackage::Unregister();
#endif
        IModularFeatures::Get().UnregisterModularFeature(Feature(), this);
#if WITH_EDITOR
        if (GIsEditor) FEditorModeRegistry::Get().UnregisterMode(TEXT("EM_DreamTown"));
#endif
    }
};
IMPLEMENT_MODULE(FDreamComputeShaderExamplesModule, DreamComputeShaderExamples)
