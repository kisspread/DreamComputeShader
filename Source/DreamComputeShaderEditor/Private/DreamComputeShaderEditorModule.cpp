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

class FDreamComputeShaderEditorModule final : public IModuleInterface
{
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
    }

    virtual void ShutdownModule() override
    {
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
