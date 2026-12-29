#include "Modules/ModuleManager.h"
#include "Features/IModularFeatures.h"
#include "Cistern/DreamCisternComponent.h"
#include "DreamWatershed.h"
#include "Materials/MaterialInterface.h"

#if WITH_DREAM_MAP_RIVERS
namespace DreamGuidedReach { void Register(); void Unregister(); }
namespace DreamRiverBanks { void Register(); void Unregister(); }
#endif
#if WITH_DREAM_MAP_ROADS
namespace DreamRoadMesh { void Register(); void Unregister(); }
#endif
#if WITH_DREAM_LAND_COVER
namespace DreamMeadow { void Register(); void Unregister(); }
#endif

#if WITH_EDITOR
#include "DreamMedievalTown.h"
#include "EdMode.h"
#include "EditorModeManager.h"
#include "EditorModeRegistry.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "LevelUtils.h"
#include "UnrealClient.h"
#if WITH_DREAM_WORKSHOP
#include "DreamWorkshopLegacyAdapter.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#endif

class FTownBrushMode final : public FEdMode
{
    TWeakObjectPtr<ADreamMedievalTown> Target;
    TWeakObjectPtr<ADreamMedievalTown> WorkshopTarget;
    bool bWorkshop = false;
    FViewport* StrokeViewport = nullptr;
    TOptional<FVector2D> Hover;
    void Pick(FEditorViewportClient* C,FViewport* V)
    {
        Hover.Reset();
        if (!C || !V || !C->IsLevelEditorClient() || V->KeyState(EKeys::LeftAlt) || V->KeyState(EKeys::RightAlt)
            || V->KeyState(EKeys::RightMouseButton) || V->KeyState(EKeys::MiddleMouseButton)) return;
        const auto Ray=C->GetCursorWorldLocationFromMousePos();
        if (bWorkshop)
        {
            Target = WorkshopTarget;
            FVector2D Point;
            if (Target.IsValid() && Target->GetWorld() == C->GetWorld() && !Target->IsHiddenEd() &&
                !FLevelUtils::IsLevelLocked(Target->GetLevel()) &&
                Target->RayToTerrain(Ray.GetOrigin(), Ray.GetDirection(), Point))
                Hover = Point;
            return;
        }
        if (!StrokeViewport) Target.Reset();
        double Best=TNumericLimits<double>::Max();
        for (TActorIterator<ADreamMedievalTown> It(C->GetWorld()); It; ++It)
        {
            FVector2D P;
            if ((StrokeViewport && Target.Get()!=*It) || It->IsHiddenEd() || FLevelUtils::IsLevelLocked(It->GetLevel()) ||
                !It->RayToTerrain(Ray.GetOrigin(),Ray.GetDirection(),P)) continue;
            const double Dist=FVector::DistSquared(It->GroundWorld(P),Ray.GetOrigin());
            if (Dist<Best) { Hover=P; Target=*It; Best=Dist; }
        }
    }
    void Release()
    {
        FViewport* Released = StrokeViewport;
        StrokeViewport=nullptr;
        if (Released && Released->HasMouseCapture()) Released->CaptureMouse(false);
    }
public:
    void SetWorkshopTarget(ADreamMedievalTown* Actor)
    {
        bWorkshop = true;
        WorkshopTarget = Actor;
    }
    bool HasDraft() const { return StrokeViewport != nullptr; }
    void CancelDraft()
    {
        if (Target.IsValid() && StrokeViewport) Target->CancelTownStroke();
        Release();
        Hover.Reset();
        Target.Reset();
    }
    virtual bool UsesTransformWidget() const override { return false; }
    virtual bool InputKey(FEditorViewportClient* C,FViewport* V,FKey K,EInputEvent E) override
    {
        if (K==EKeys::Escape && E==IE_Pressed)
        {
            const bool bWasDrawing = HasDraft();
            CancelDraft();
            if (!bWasDrawing && !bWorkshop) GetModeManager()->ActivateDefaultMode();
            return true;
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
                // Workshop owns slot keys 1–8. Brush types are independent, visible panel actions.
                if ((!bWorkshop || K==EKeys::LeftBracket || K==EKeys::RightBracket || K==EKeys::Hyphen || K==EKeys::Equals) &&
                    Target->BrushShortcut(K)) { V->Invalidate(); return true; }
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
        if (!StrokeViewport || StrokeViewport==V) CancelDraft();
        return FEdMode::LostFocus(C,V);
    }
    virtual void Tick(FEditorViewportClient* C,float D) override
    {
        FEdMode::Tick(C,D);
        if (Target.IsValid() && C->GetWorld()==Target->GetWorld()) Target->DrawBrush(Hover);
    }
    virtual void Exit() override
    {
        CancelDraft();
        FEdMode::Exit();
    }
};
#if WITH_DREAM_WORKSHOP
namespace DreamTownWorkshop
{
#define LOCTEXT_NAMESPACE "DreamTownWorkshop"
const FName Id(TEXT("DCS.Town"));

class FSession final : public DreamWorkshop::TActorSession<FTownBrushMode, ADreamMedievalTown>
{
public:
    TSharedPtr<SWidget> MakeParameters() override
    {
        return SNew(SScrollBox) + SScrollBox::Slot()[SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                MakeScalarPanel({
                    {GET_MEMBER_NAME_CHECKED(ADreamMedievalTown, NewWindows), LOCTEXT("Windows", "每栋窗数")},
                    {GET_MEMBER_NAME_CHECKED(ADreamMedievalTown, NewFoundationHeight), LOCTEXT("Foundation", "地基高度 (cm)")}},
                    LOCTEXT("NewTown", "新建城镇"),
                    LOCTEXT("TownHelp", "在 Dream Medieval Town 上绘制街道与房排。新建时会在视图焦点生成一块 84 × 84 米的示例城镇。"))
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 6)
            [
                SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4, 4))
                + SWrapBox::Slot()[TargetAction(LOCTEXT("Road", "道路"), [](ADreamMedievalTown& Town) { Town.ChooseBrush(ETownBrush::Road); })]
                + SWrapBox::Slot()[TargetAction(LOCTEXT("Wall", "围墙"), [](ADreamMedievalTown& Town) { Town.ChooseBrush(ETownBrush::Wall); })]
                + SWrapBox::Slot()[TargetAction(LOCTEXT("Houses", "沿线建房"), [](ADreamMedievalTown& Town) { Town.ChooseBrush(ETownBrush::Houses); })]
                + SWrapBox::Slot()[TargetAction(LOCTEXT("Select", "选择笔画"), [](ADreamMedievalTown& Town) { Town.bSelectionTool = true; })]
                + SWrapBox::Slot()[TargetAction(LOCTEXT("Remove", "删除笔画"),
                    [](ADreamMedievalTown& Town) { Town.DeleteSelectedStroke(); },
                    [](const ADreamMedievalTown& Town) { return Town.bSelectionTool && Town.Selected(); })]
            ]];
    }
    bool CanDelete() const override
    {
        const auto* Town = GetTarget();
        return Town && !HasDraft() && Town->bSelectionTool && Town->Selected();
    }
    bool Delete() override { return CanDelete() && GetTarget()->DeleteSelectedStroke(); }
    FText Hint() const override
    {
        if (const auto* Town = GetTarget(); Town && Town->bSelectionTool)
            return LOCTEXT("SelectHint", "单击选择笔画 · [ ] 调窗数 · − / + 调地基 · Delete 删除");
        return LOCTEXT("Hint", "左键拖动绘制 · 松开提交 · Esc 取消");
    }
    FText Status() const override
    {
        const auto* Town = GetTarget();
        if (!Town) return LOCTEXT("NoTown", "请选择或新建 Dream Medieval Town 城镇。");
        if (!Town->BrushMessage.IsEmpty()) return FText::FromString(Town->BrushMessage);
        if (Town->bSelectionTool) return LOCTEXT("Selecting", "选择笔画");
        if (Town->Brush == ETownBrush::Road) return LOCTEXT("Road", "道路");
        return Town->Brush == ETownBrush::Wall ? LOCTEXT("Wall", "围墙") : LOCTEXT("Houses", "沿线建房");
    }
};

class FProvider final : public IDreamWorkshopProvider
{
public:
    void GetTools(TArray<FDreamWorkshopTool>& Out) const override
    {
        auto& Tool = Out.AddDefaulted_GetRef();
        Tool.Id = Tool.Family = Id;
        Tool.Category = TEXT("Roads");
        Tool.Label = LOCTEXT("Name", "城镇笔刷");
        Tool.Description = LOCTEXT("Description", "在城镇地块上绘制街道、围墙与成排房屋，回选笔画调整细节。");
        Tool.Keywords = TEXT("路网 道路 城镇 街区 街道 地基 城墙 房屋 Dream Medieval Town DCS");
    }
    TSharedPtr<IDreamWorkshopSession> CreateSession(FName Family) override
    {
        if (Family == Id) return MakeShared<FSession>();
        return nullptr;
    }
};
#undef LOCTEXT_NAMESPACE
}
#endif
#endif

#if !UE_BUILD_SHIPPING
namespace DreamComputePackage { void Register(); void Unregister(); }
#endif

class FDreamComputeShaderExamplesModule : public IModuleInterface, public IDreamWaterProvider
{
#if WITH_EDITOR && WITH_DREAM_WORKSHOP
    DreamTownWorkshop::FProvider Workshop;
#endif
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
#if WITH_DREAM_MAP_RIVERS
        DreamGuidedReach::Register();
        DreamRiverBanks::Register();
#endif
#if WITH_DREAM_MAP_ROADS
        DreamRoadMesh::Register();
#endif
#if WITH_DREAM_LAND_COVER
        DreamMeadow::Register();
#endif
        IModularFeatures::Get().RegisterModularFeature(Feature(), this);
#if !UE_BUILD_SHIPPING
        DreamComputePackage::Register();
#endif
#if WITH_EDITOR
        if (GIsEditor) FEditorModeRegistry::Get().RegisterMode<FTownBrushMode>(TEXT("EM_DreamTown"),
            NSLOCTEXT("DreamTown","BrushMode","Town Brush"),FSlateIcon(),false);
#if WITH_DREAM_WORKSHOP
        if (GIsEditor && !IsRunningGame() && !IsRunningCommandlet()) Workshop.Register();
#endif
#endif
    }
    void ShutdownModule() override
    {
#if WITH_DREAM_LAND_COVER
        DreamMeadow::Unregister();
#endif
#if WITH_DREAM_MAP_ROADS
        DreamRoadMesh::Unregister();
#endif
#if WITH_DREAM_MAP_RIVERS
        DreamRiverBanks::Unregister();
        DreamGuidedReach::Unregister();
#endif
#if !UE_BUILD_SHIPPING
        DreamComputePackage::Unregister();
#endif
        IModularFeatures::Get().UnregisterModularFeature(Feature(), this);
#if WITH_EDITOR
#if WITH_DREAM_WORKSHOP
        if (GIsEditor && !IsRunningGame() && !IsRunningCommandlet()) Workshop.Unregister();
#endif
        if (GIsEditor) FEditorModeRegistry::Get().UnregisterMode(TEXT("EM_DreamTown"));
#endif
    }
};
IMPLEMENT_MODULE(FDreamComputeShaderExamplesModule, DreamComputeShaderExamples)
