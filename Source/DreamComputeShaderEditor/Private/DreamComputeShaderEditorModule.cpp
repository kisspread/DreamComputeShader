#include "DreamGroundBakeLibrary.h"
#include "DreamGroundEdMode.h"
#include "Inspector/DreamComputeInspector.h"
#include "MCP/DreamComputeMCPService.h"
#include "MCP/DreamComputeLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

#include "AssetToolsModule.h"
#include "ContentBrowserModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "DreamGround.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "EditorModeRegistry.h"
#include "Engine/StaticMesh.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IContentBrowserSingleton.h"
#include "IDetailCustomization.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"
#if WITH_DREAM_WORKSHOP
#include "DreamWorkshopLegacyAdapter.h"
#include "Widgets/Layout/SScrollBox.h"
#endif

DEFINE_LOG_CATEGORY(LogDreamComputeMCP);

#define LOCTEXT_NAMESPACE "DreamComputeShaderEditor"

namespace
{
    void Notify(const FText& Message)
    {
        FNotificationInfo Info(Message);
        Info.ExpireDuration = 4.0f;
        FSlateNotificationManager::Get().AddNotification(Info);
    }

    void SelectBakeDestination(TWeakObjectPtr<ADreamGround> Ground)
    {
        if (!Ground.IsValid() || Ground->IsBusy()) return;
        IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
        FString SuggestedPackage, SuggestedName;
        Tools.CreateUniqueAssetName(TEXT("/Game/Dream/Bakes/SM_DreamGround"), TEXT(""), SuggestedPackage, SuggestedName);
        FSaveAssetDialogConfig Dialog;
        Dialog.DialogTitleOverride = LOCTEXT("BakeDialog", "Bake Dream Ground as Static Mesh");
        Dialog.DefaultPath = FPackageName::GetLongPackagePath(SuggestedPackage);
        Dialog.DefaultAssetName = SuggestedName;
        Dialog.AssetClassNames.Add(UStaticMesh::StaticClass()->GetClassPathName());
        IContentBrowserSingleton& Browser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
        const FString ChosenPath = Browser.CreateModalSaveAssetDialog(Dialog);
        if (ChosenPath.IsEmpty() || !Ground.IsValid()) return;
        const FString PackageName = FPackageName::ObjectPathToPackageName(ChosenPath);
        if (UStaticMesh* Mesh = UDreamGroundBakeLibrary::BakeGround(Ground.Get(), PackageName))
        {
            Browser.SyncBrowserToAssets(TArray<UObject*>{ Mesh });
            Notify(FText::Format(LOCTEXT("Baked", "Saved {0}"), FText::FromString(PackageName)));
        }
        else
        {
            Notify(LOCTEXT("BakeFailed", "Bake failed. Check the Output Log for the asset path or ground state."));
        }
    }

    class FDreamGroundDetails final : public IDetailCustomization
    {
    public:
        virtual void CustomizeDetails(IDetailLayoutBuilder& Layout) override
        {
            TArray<TWeakObjectPtr<UObject>> Objects;
            Layout.GetObjectsBeingCustomized(Objects);
            if (Objects.Num() != 1) return;
            TWeakObjectPtr<ADreamGround> Ground(Cast<ADreamGround>(Objects[0].Get()));
            if (!Ground.IsValid()) return;
            auto& Actions = Layout.EditCategory("Dream Ground Tools", LOCTEXT("Tools", "Dream Ground Tools"), ECategoryPriority::Important);
            Actions.AddCustomRow(LOCTEXT("BrushSearch", "Dream Ground Brush Bake Reload HLSL"))
            .WholeRowContent()
            [
                SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4, 3))
                + SWrapBox::Slot()
                [
                    SNew(SButton)
                    .Text_Lambda([] {
                        return GLevelEditorModeTools().IsModeActive(FDreamGroundEdMode::ModeId)
                            ? LOCTEXT("StopBrush", "Stop brush") : LOCTEXT("StartBrush", "Start brush");
                    })
                    .ToolTipText(LOCTEXT("BrushTip", "Drag with the left mouse button on the ground. Press Escape to return to selection."))
                    .OnClicked_Lambda([] {
                        auto& Modes = GLevelEditorModeTools();
                        if (Modes.IsModeActive(FDreamGroundEdMode::ModeId)) Modes.ActivateDefaultMode();
                        else Modes.ActivateMode(FDreamGroundEdMode::ModeId);
                        return FReply::Handled();
                    })
                ]
                + SWrapBox::Slot()
                [
                    SNew(SButton)
                    .Text(LOCTEXT("Reload", "Reload HLSL"))
                    .OnClicked_Lambda([Ground] {
                        if (Ground.IsValid())
                        {
                            if (Ground->ReloadBrush()) Notify(LOCTEXT("Loaded", "Brush HLSL compiled."));
                            else Notify(FText::FromString(Ground->LastBrushError));
                        }
                        return FReply::Handled();
                    })
                ]
                + SWrapBox::Slot()
                [
                    SNew(SButton)
                    .Text(LOCTEXT("Bake", "Bake Static Mesh…"))
                    .IsEnabled_Lambda([Ground] { return Ground.IsValid() && !Ground->IsBusy(); })
                    .ToolTipText(LOCTEXT("BakeTip", "Save the committed heights and road vertex colors to a new mesh asset."))
                    .OnClicked_Lambda([Ground] {
                        SelectBakeDestination(Ground);
                        return FReply::Handled();
                    })
                ]
            ];
        }
    };
}

#if WITH_DREAM_WORKSHOP
namespace DreamGroundWorkshop
{
const FName Id(TEXT("DCS.Ground"));

class FSession final : public DreamWorkshop::TActorSession<FDreamGroundEdMode, ADreamGround>
{
    float OriginalRadius = 0.f;
    float NewRadius = 0.f;
public:
    bool BeginTransform(FKey Operation) override
    {
        const ADreamGround* Ground = GetTarget();
        if (!Ground || Operation != EKeys::S || HasDraft() || Ground->IsBusy()) return false;
        OriginalRadius = NewRadius = Ground->BrushRadius;
        return true;
    }
    bool UpdateTransform(FKey Axis, double Value) override
    {
        const double Radius = OriginalRadius * Value;
        if (Axis.IsValid() || !GetTarget() || !FMath::IsFinite(Radius) || Radius < 1. || Radius > 1.e7) return false;
        NewRadius = static_cast<float>(Radius);
        Brush.SetPreviewRadius(NewRadius);
        return true;
    }
    void EndTransform(bool bCommit) override
    {
        Brush.SetPreviewRadius(0.f);
        if (bCommit && !FMath::IsNearlyEqual(NewRadius, OriginalRadius))
            CommitProperty(GET_MEMBER_NAME_CHECKED(ADreamGround, BrushRadius), LOCTEXT("GroundRadius", "调整地形笔刷半径"),
                           [this](ADreamGround& Ground) { Ground.BrushRadius = NewRadius; });
        OriginalRadius = NewRadius = 0.f;
    }
    TSharedPtr<SWidget> MakeParameters() override
    {
        return SNew(SScrollBox) + SScrollBox::Slot()[SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [
                MakeScalarPanel({
                    {GET_MEMBER_NAME_CHECKED(ADreamGround, BrushMode), LOCTEXT("Mode", "笔刷操作")},
                    {GET_MEMBER_NAME_CHECKED(ADreamGround, BrushRadius), LOCTEXT("Radius", "笔刷半径")},
                    {GET_MEMBER_NAME_CHECKED(ADreamGround, BrushStrength), LOCTEXT("Strength", "绘制强度")},
                    {GET_MEMBER_NAME_CHECKED(ADreamGround, BrushFile), LOCTEXT("BrushSource", "笔刷文件")}},
                    LOCTEXT("NewGround", "新建高度场"),
                    LOCTEXT("GroundHelp", "地形笔刷作用于 Dream Ground。选择已有地面，或在视图焦点新建一块 64 × 64 米的高度场。"))
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 8)
            [
                SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(5, 4))
                + SWrapBox::Slot()[TargetAction(LOCTEXT("WorkshopReload", "重载笔刷"), [](ADreamGround& Ground) {
                    if (Ground.ReloadBrush()) Notify(LOCTEXT("WorkshopReloaded", "已加载笔刷。"));
                    else Notify(FText::FromString(Ground.LastBrushError));
                })]
                + SWrapBox::Slot()[TargetAction(LOCTEXT("WorkshopBake", "烘焙静态网格…"),
                    [](ADreamGround& Ground) { SelectBakeDestination(&Ground); },
                    [](const ADreamGround& Ground) { return !Ground.IsBusy(); })]
            ]];
    }
    FText Hint() const override
    {
        return LOCTEXT("WorkshopGroundHint", "左键拖动绘制 · 松开提交 · Esc 取消当前笔画");
    }
    FText Status() const override
    {
        const ADreamGround* Ground = GetTarget();
        if (!Ground) return LOCTEXT("WorkshopGroundMissing", "请选择或新建 Dream Ground 高度场。");
        if (!Ground->LastBrushError.IsEmpty()) return FText::FromString(Ground->LastBrushError);
        if (Ground->IsBusy() && !HasDraft()) return LOCTEXT("WorkshopGroundPending", "正在同步地形…");
        return FText::GetEmpty();
    }
};

class FProvider final : public IDreamWorkshopProvider
{
public:
    void GetTools(TArray<FDreamWorkshopTool>& Out) const override
    {
        auto& Tool = Out.AddDefaulted_GetRef();
        Tool.Id = Tool.Family = Id;
        Tool.Category = TEXT("Terrain");
        Tool.Label = LOCTEXT("WorkshopGround", "地形笔刷");
        Tool.Description = LOCTEXT("WorkshopGroundTip", "在 GPU 高度场上抬高、降低、抹平地面或刷出道路。");
        Tool.Keywords = TEXT("地表 地形雕刻 高度场 平整 画路 Dream Ground DCS GPU brush flatten lower raise");
    }
    TSharedPtr<IDreamWorkshopSession> CreateSession(FName Family) override
    {
        if (Family == Id) return MakeShared<FSession>();
        return nullptr;
    }
};
}
#endif

class FDreamComputeShaderEditorModule final : public IModuleInterface
{
#if WITH_DREAM_WORKSHOP
    DreamGroundWorkshop::FProvider Workshop;
#endif
public:
    virtual void StartupModule() override
    {
        const bool bInteractive = GIsEditor && !IsRunningGame() &&
            !FParse::Param(FCommandLine::Get(), TEXT("unattended")) &&
            !FString(FCommandLine::Get()).Contains(TEXT("Automation RunTests"));
        UE::DreamCompute::Editor::MCP::StartupDreamComputeMCP(bInteractive);
        if (GIsEditor && !IsRunningCommandlet() && !IsRunningGame()) UE::DreamCompute::Editor::Inspector::Register();
        FEditorModeRegistry::Get().RegisterMode<FDreamGroundEdMode>(FDreamGroundEdMode::ModeId,
            LOCTEXT("GroundMode", "Dream Ground Brush"),
            FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.LandscapeMode"), true);
        auto& Properties = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
        Properties.RegisterCustomClassLayout(ADreamGround::StaticClass()->GetFName(),
            FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FDreamGroundDetails>(); }));
#if WITH_DREAM_WORKSHOP
        if (GIsEditor && !IsRunningGame() && !IsRunningCommandlet()) Workshop.Register();
#endif
    }

    virtual void ShutdownModule() override
    {
#if WITH_DREAM_WORKSHOP
        if (GIsEditor && !IsRunningGame() && !IsRunningCommandlet()) Workshop.Unregister();
#endif
        if (GIsEditor && !IsRunningCommandlet() && !IsRunningGame()) UE::DreamCompute::Editor::Inspector::Unregister();
        UE::DreamCompute::Editor::MCP::ShutdownDreamComputeMCP();
        if (auto* Properties = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
        {
            Properties->UnregisterCustomClassLayout(ADreamGround::StaticClass()->GetFName());
        }
        FEditorModeRegistry::Get().UnregisterMode(FDreamGroundEdMode::ModeId);
    }
};

IMPLEMENT_MODULE(FDreamComputeShaderEditorModule, DreamComputeShaderEditor)

#undef LOCTEXT_NAMESPACE
