// SPDX-License-Identifier: MIT
#include "DreamComputeInspector.h"

#include "DreamComputeSources.h"
#include "DreamComputeDiagnostics.h"
#include "Misc/App.h"
#include "Misc/Parse.h"
#include "Misc/CommandLine.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/SOverlay.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "ImageUtils.h"
#include "MCP/DreamComputeMCPActions.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "ToolMenus.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

#define LOCTEXT_NAMESPACE "DreamComputeInspector"

namespace UE::DreamCompute::Editor::Inspector
{
namespace
{
using FSource = TSharedPtr<FString>;
const FName TabName(TEXT("DreamComputeShader.Inspector"));
FDelegateHandle StartupHandle;

class SComputeInspector : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SComputeInspector) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&)
    {
        Brush.DrawAs = ESlateBrushDrawType::Image;
        FText Title = LOCTEXT("Title","Compute pipeline");
        ChildSlot
        [
            SNew(SBorder).Padding(14)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,12,0)
                    [ SNew(STextBlock).Text(Title).Font(FAppStyle::GetFontStyle("BoldFont")) ]
                    + SHorizontalBox::Slot().FillWidth(1)
                    [
                        SAssignNew(Selector,SComboBox<FSource>)
                        .OptionsSource(&Options)
                        .OnGenerateWidget_Lambda([](FSource Path)
                        { return SNew(STextBlock).Text(FText::FromString(Path.IsValid() ? *Path : FString())); })
                        .OnSelectionChanged_Lambda([this](FSource Path, ESelectInfo::Type)
                        {
                            if (Path && Active!=*Path)
                            {
                                Active=*Path;
                                Resource.Reset();
                                Execute(TEXT("dump"));
                            }
                        })
                        [ SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(Active); }) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
                    [ SNew(SButton).Text(LOCTEXT("Refresh","Refresh")).OnClicked_Lambda([this]()
                        { Refresh(Active); return FReply::Handled(); }) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
                    [ SNew(SButton).Text(LOCTEXT("Open","Open source")).OnClicked_Lambda([this]()
                        {
                            FString Path,Root;
                            if (::DreamCompute::Sources::ResolveRequest(Active, Path, Root) && FPaths::FileExists(Path))
                                ::DreamCompute::Sources::OpenExternalEditor(Path);
                            return FReply::Handled();
                        }) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
                    [ SNew(SButton).Text(LOCTEXT("New","New example"))
                        .ToolTipText(LOCTEXT("SaveTip","Create a new project source from the selected self-contained example. Existing files are preserved."))
                        .OnClicked_Lambda([this](){ NewSource(); return FReply::Handled(); }) ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)
                [
                    SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(5,5))
                    + SWrapBox::Slot()[Action(TEXT("check"),LOCTEXT("Check","Check"))]
                    + SWrapBox::Slot()[Action(TEXT("dump"),LOCTEXT("Plan","Plan"))]
                    + SWrapBox::Slot()[Action(TEXT("compile"),LOCTEXT("Compile","Compile HLSL"),true)]
                    + SWrapBox::Slot()[Action(TEXT("preview"),LOCTEXT("Preview","Preview"),true)]
                    + SWrapBox::Slot()[Action(TEXT("inspect"),LOCTEXT("Inspect","Inspect"),true)]
                    + SWrapBox::Slot()[Action(TEXT("profile"),LOCTEXT("Profile","Time ticks"),true)]
                    + SWrapBox::Slot()[Action(TEXT("compare"),LOCTEXT("Compare","Compare runs"),true)]
                    + SWrapBox::Slot()[SNew(SButton).Text(LOCTEXT("Json","Copy JSON"))
                        .ToolTipText(LOCTEXT("JsonTip","Copy the complete structured response to the clipboard."))
                        .OnClicked_Lambda([this](){FPlatformApplicationMisc::ClipboardCopy(*LastJson);return FReply::Handled();})]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [ SNew(STextBlock).Text(LOCTEXT("Resource","State")) ]
                    + SHorizontalBox::Slot().FillWidth(1).Padding(8,0,14,0)
                    [
                        SAssignNew(ResourceInput,SComboBox<FSource>).OptionsSource(&States)
                        .OnGenerateWidget_Lambda([this](FSource Item)
                        { return SNew(STextBlock).Text(FText::FromString(StateLabels.FindRef(*Item))); })
                        .OnSelectionChanged_Lambda([this](FSource Item, ESelectInfo::Type)
                        { Resource = Item ? *Item : FString(); })
                        [ SNew(STextBlock).Text_Lambda([this]()
                            { return Resource.IsEmpty() ? LOCTEXT("EmptyState","No persistent storage") : FText::FromString(StateLabels.FindRef(Resource)); }) ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [ SNew(STextBlock).Text(LOCTEXT("Steps","Steps at 60 Hz")) ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)
                    [ SNew(SSpinBox<int32>).MinValue(0).MaxValue(256).Value(30)
                        .OnValueChanged_Lambda([this](int32 N){ Steps=N; }) ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)
                [ SAssignNew(Message,STextBlock).AutoWrapText(true) ]
                + SVerticalBox::Slot().FillHeight(1)
                [
                    SNew(SSplitter)
                    + SSplitter::Slot().Value(.57f)
                    [
                        SAssignNew(Report,SMultiLineEditableTextBox)
                        .IsReadOnly(true).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Mono"),10))
                    ]
                    + SSplitter::Slot().Value(.43f)
                    [
                        SNew(SBorder).Padding(10)
                        [
                            SNew(SOverlay)
                            + SOverlay::Slot()
                            [ SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                                [ SNew(SImage).Image(&Brush).Visibility_Lambda([this]()
                                    {return Image.IsValid() ? EVisibility::Visible : EVisibility::Collapsed;}) ] ]
                            + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                            [ SNew(STextBlock).Text(LOCTEXT("Try","Preview Ripple to see a live GPU snapshot.\nProbes run on fresh state and leave levels unchanged."))
                                .Justification(ETextJustify::Center)
                                .Visibility_Lambda([this](){return Image.IsValid() ? EVisibility::Collapsed : EVisibility::Visible;}) ]
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0,9,0,0)
                [
                    SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("Limit",
                        "Run only trusted sources. Probes use the GPU and can stall while reading back a snapshot. For host-bound inputs, use the owning level."))
                ]
            ]
        ];
        Refresh(TEXT("Plugin.DreamComputeShader:Basics/Ripple.dcomp"));
    }

    void Refresh(FString Preferred)
    {
        Options.Reset();
        for (const auto& Root : ::DreamCompute::Sources::Roots())
        {
            auto& Files=IFileManager::Get();
            TArray<FString> Stack;
            Stack.Add(Root.Directory);
            while (!Stack.IsEmpty())
            {
                const FString Dir=Stack.Pop(EAllowShrinking::No);
                if (Files.IsSymlink(*Dir) || !Files.DirectoryExists(*Dir)) continue;
                Files.IterateDirectory(*Dir,[&](const TCHAR* Path, bool bDir)
                {
                    if (Files.IsSymlink(Path)) return true;
                    if (bDir) Stack.Add(Path);
                    else if (FPaths::GetExtension(Path).Equals(::DreamCompute::Sources::PipelineExtension, ESearchCase::IgnoreCase))
                    {
                        FString Alias=FPaths::ConvertRelativePathToFull(Path);
                        if (Root.Prefix.IsEmpty()) Alias.RemoveFromStart(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
                        else { Alias.RemoveFromStart(Root.Directory+TEXT("/")); Alias=Root.Prefix+Alias; }
                        Options.Add(MakeShared<FString>(Alias));
                    }
                    return true;
                });
            }
        }
        Options.Sort([](const FSource& A,const FSource& B) { return *A<*B; });
        Selector->RefreshOptions();
        const FSource* Found = Options.FindByPredicate([&](const FSource& Item){return *Item==Preferred;});
        if (Found)
        {
            const bool bSame = Active==Preferred;
            Selector->SetSelectedItem(*Found);
            if (bSame) Execute(TEXT("dump"));
        }
        else if (Options.Num()) Selector->SetSelectedItem(Options[0]);
        else { Active.Reset();Message->SetText(LOCTEXT("Empty","No .dcomp sources in enabled roots.")); }
    }

    bool Execute(const FString& Verb)
    {
        MCP::FActionCall Call;
        Call.Action=Verb;
        Call.bCanRender=FApp::CanEverRender() && !GUsingNullRHI;
        Call.Args->SetStringField(TEXT("file"),Active);
        Call.Args->SetNumberField(TEXT("steps"),Steps);
        if (!Resource.IsEmpty()) Call.Args->SetStringField(TEXT("resource"),Resource);
        const MCP::FResult R=MCP::RunAction(Call);
        LastJson=MCP::SerializeJson(R.ToJson());
        if (Verb==TEXT("dump"))
        {
            States.Reset();
            StateLabels.Reset();
            if (R.IsOk() && R.Data)
            {
                for (const auto& Row : R.Data->GetArrayField(TEXT("resources")))
                {
                    auto Entry = Row->AsObject();
                    if (Entry->GetStringField(TEXT("life")) != TEXT("state")) continue;
                    const FString Name=Entry->GetStringField(TEXT("name"));
                    const int32 Width=int32(Entry->GetNumberField(TEXT("width")));
                    const int32 Height=int32(Entry->GetNumberField(TEXT("height")));
                    const int32 Layers=int32(Entry->GetNumberField(TEXT("layers")));
                    const FString Kind=Entry->GetStringField(TEXT("kind"));
                    FString Shape=Width>0 ? FString::Printf(TEXT("%d x %d"),Width,Height) :
                        Kind.StartsWith(TEXT("texture")) ? TEXT("external") :
                        FString::Printf(TEXT("%d records"), int32(Entry->GetNumberField(TEXT("capacity"))));
                    if (Layers>1) Shape+=FString::Printf(TEXT(" x %d"),Layers);
                    StateLabels.Add(Name,FString::Printf(TEXT("%s    /    %s<%s>    /    %s"),
                        *Name,*Kind,*Entry->GetStringField(TEXT("element")),*Shape));
                    States.Add(MakeShared<FString>(Name));
                }
            }
            const FSource* Keep = States.FindByPredicate([this](const FSource& Key){return *Key==Resource;});
            ResourceInput->RefreshOptions();
            if (Keep) ResourceInput->SetSelectedItem(*Keep);
            else if (States.Num()) ResourceInput->SetSelectedItem(States[0]);
            else {Resource.Reset();ResourceInput->ClearSelection();}
        }
        Message->SetText(FText::FromString(R.Summary));
        Message->SetColorAndOpacity(R.IsOk() ? FLinearColor(.33f,.87f,.75f) : FLinearColor(1.f,.52f,.28f));
        FString Detail=R.Text;
        if (R.IsOk() && R.Data && R.Data->HasField(TEXT("resource")))
        {
            const auto& D = *R.Data;
            Detail=FString::Printf(TEXT("GPU STATE            %s\n\n")
                TEXT("Ticks                %d\n")
                TEXT("Passes in program    %d\n")
                TEXT("Records              %d\n")
                TEXT("Stride               %d B\n")
                TEXT("Declared storage     %.2f KiB\n"),
                *D.GetStringField(TEXT("resource")), int32(D.GetNumberField(TEXT("ticks"))),
                int32(D.GetNumberField(TEXT("passCount"))), int32(D.GetNumberField(TEXT("capacity"))),
                int32(D.GetNumberField(TEXT("stride"))), D.GetNumberField(TEXT("resourceBytes"))/1024.);
            if (Verb==TEXT("preview"))
            {
                Detail+=FString::Printf(TEXT("\nPREVIEW\n\nOutput               %d x %d\nView                 %s\n"),
                    int32(D.GetNumberField(TEXT("width"))),int32(D.GetNumberField(TEXT("height"))),
                    *D.GetStringField(TEXT("projection")));
            }
            else if (Verb==TEXT("profile"))
            {
                Detail+=FString::Printf(TEXT("\nTICK BATCH\n\nCPU submit           %.4f ms\nElapsed              %.4f ms\n"),
                    D.GetNumberField(TEXT("cpuSubmitMs")),D.GetNumberField(TEXT("elapsedMs")));
                if (D.GetBoolField(TEXT("gpuTimestampAvailable")))
                    Detail+=FString::Printf(TEXT("GPU total            %.4f ms\nGPU per tick         %.4f ms\n"),
                        D.GetNumberField(TEXT("gpuMs")),D.GetNumberField(TEXT("gpuMsPerTick")));
                Detail+=TEXT("\n")+D.GetStringField(TEXT("scope"));
            }
            else if (Verb==TEXT("inspect"))
            {
                Detail+=TEXT("\nFIRST RECORDS\n\n");
                int32 I=0;
                for (const auto& Row : D.GetArrayField(TEXT("values")))
                {
                    TArray<FString> Columns;
                    for (const auto& Value : Row->AsArray())
                        Columns.Add(Value->IsNull() ? TEXT("non-finite") : FString::Printf(TEXT("%.7g"),Value->AsNumber()));
                    Detail+=FString::Printf(TEXT("[%3d]  %s\n"), I++, *FString::Join(Columns,TEXT("   ")));
                }
            }
            if (D.HasField(TEXT("digest")))
                Detail+=TEXT("\nSNAPSHOT\n\n")+D.GetStringField(TEXT("digest"));
            if (D.HasField(TEXT("otherDigest")))
                Detail+=TEXT("\n")+D.GetStringField(TEXT("otherDigest"));
        }
        for (const auto& D:R.Diagnostics)
            Detail+=FString::Printf(TEXT("%s(%d,%d) %s\n%s\n%s\n"),*D.File,D.Line,D.Column,*D.Code,*D.Message,*D.Hint);
        if (Detail.IsEmpty() && R.Data.IsValid())
        {
            auto Writer=TJsonWriterFactory<>::Create(&Detail);
            FJsonSerializer::Serialize(R.Data.ToSharedRef(),Writer);
        }
        Report->SetText(FText::FromString(Detail));
        Brush.SetResourceObject(nullptr);
        Image.Reset();
        if (R.Artifacts.Num() && R.Artifacts[0].Kind==TEXT("image"))
        {
            const FString Path=FPaths::ProjectDir()/R.Artifacts[0].Path;
            Image.Reset(FImageUtils::ImportFileAsTexture2D(Path));
            if (Image.IsValid())
            {
                Brush.SetResourceObject(Image.Get());
                Brush.SetImageSize(FVector2D(Image->GetSizeX(),Image->GetSizeY()));
                // This private action passes no artifact to another client.
                IFileManager::Get().Delete(*Path);
            }
        }
        Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
        return R.IsOk() && (Verb!=TEXT("preview") || Image.IsValid());
    }

private:
    TArray<FSource> Options, States;
    TMap<FString,FString> StateLabels;
    FString LastJson;
    FString Active,Resource;
    int32 Steps=30;
    TSharedPtr<SComboBox<FSource>> Selector;
    TSharedPtr<SComboBox<FSource>> ResourceInput;
    TSharedPtr<STextBlock> Message;
    TSharedPtr<SMultiLineEditableTextBox> Report;
    FSlateBrush Brush;
    TStrongObjectPtr<UTexture2D> Image;

    TSharedRef<SWidget> Action(FString Verb, const FText& Label, bool bRender=false)
    {
        return SNew(SButton).Text(Label)
            .IsEnabled_Lambda([this,bRender](){return !Active.IsEmpty() && (!bRender || !GUsingNullRHI);})
            .OnClicked_Lambda([this,Verb](){ Execute(Verb);return FReply::Handled(); });
    }

    void NewSource()
    {
        FString File, Root, Source;
        if (!::DreamCompute::Sources::ResolveRequest(Active, File, Root) ||
            !FFileHelper::LoadFileToString(Source,*File))
        {
            Message->SetText(LOCTEXT("Missing","Choose an existing example."));
            return;
        }
        FDreamPipelinePlan Plan;
        ::DreamCompute::FCompileOptions OptionsForFile;
        ::DreamCompute::FDiagnostic Diagnostic;
        OptionsForFile.RestrictedRoot=Root;
        if (!::DreamCompute::CheckFile(File,Plan,Diagnostic,OptionsForFile) ||
            Plan.Kernels.ContainsByPredicate([](const FDreamKernelDecl& K){return K.bExternal;}))
        {
            Message->SetText(LOCTEXT("External","Choose a valid inline program such as Basics/Ripple. Keep imported HLSL beside the source when moving larger examples."));
            return;
        }
        const FString ProjectRoot=::DreamCompute::Sources::ProjectRoot();
        IFileManager::Get().MakeDirectory(*ProjectRoot,true);
        const FString Name=FPaths::GetBaseFilename(File);
        for (int32 Index=1;Index<=1000;++Index)
        {
            const FString Target=ProjectRoot/FString::Printf(TEXT("%s_%02d.%s"),*Name,Index,::DreamCompute::Sources::PipelineExtension);
            if (FPaths::FileExists(Target)) continue;
            if (::DreamCompute::Sources::IsAllowedFile(Target,ProjectRoot,::DreamCompute::Sources::PipelineExtension) &&
                FFileHelper::SaveStringToFile(Source,*Target,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM,
                    &IFileManager::Get(),FILEWRITE_NoReplaceExisting))
            {
                Refresh(::DreamCompute::Sources::DisplayName(Target));
                return;
            }
            break;
        }
        Message->SetText(LOCTEXT("FailedWrite","Could not create a new project source. Check the project source root and write permissions."));
    }
};

TSharedRef<SDockTab> Spawn(const FSpawnTabArgs&)
{
    return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SComputeInspector)];
}
}

void Register()
{
    FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName,FOnSpawnTab::CreateStatic(&Spawn))
        .SetDisplayName(LOCTEXT("MenuTitle","Dream Compute"))
        .SetTooltipText(LOCTEXT("MenuTooltip","Inspect .dcomp plans and GPU results"))
        .SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
        .SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(),"ClassIcon.TextureRenderTarget2D"));
    StartupHandle=UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]()
    {
        FToolMenuOwnerScoped Owner(TabName);
        auto& Section=UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"))->FindOrAddSection(TEXT("DreamCompute"));
        Section.AddMenuEntry(TabName,LOCTEXT("MenuTitle","Dream Compute"),LOCTEXT("MenuTooltip","Inspect .dcomp plans and GPU results"),
            FSlateIcon(FAppStyle::GetAppStyleSetName(),"ClassIcon.TextureRenderTarget2D"),
            FUIAction(FExecuteAction::CreateLambda([](){FGlobalTabmanager::Get()->TryInvokeTab(TabName);})));
    }));
}

void Unregister()
{
    if (StartupHandle.IsValid())
    {
        UToolMenus::UnRegisterStartupCallback(StartupHandle);
        StartupHandle.Reset();
    }
    if (UObjectInitialized()) UToolMenus::UnregisterOwner(TabName);
    if (FSlateApplication::IsInitialized())
    {
        if (auto Tab=FGlobalTabmanager::Get()->FindExistingLiveTab(TabName)) Tab->RequestCloseTab();
        FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
    }
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamComputeInspectorTest,"DreamComputeShader.Editor.ComputeInspector",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FDreamComputeInspectorTest::RunTest(const FString&)
{
    const auto Tab=FGlobalTabmanager::Get()->TryInvokeTab(TabName);
    if (!Tab.IsValid()) { AddError(TEXT("Dream Compute tab did not open"));return false; }
    const auto Inspector=StaticCastSharedRef<SComputeInspector>(Tab->GetContent());
    Inspector->Refresh(TEXT("Plugin.DreamComputeShader:Basics/Ripple.dcomp"));
    for (const auto* Verb:{TEXT("check"),TEXT("dump"),TEXT("compile"),TEXT("preview"),TEXT("inspect"),TEXT("profile"),TEXT("compare")})
        TestTrue(Verb,Inspector->Execute(Verb));
    if (FParse::Param(FCommandLine::Get(), TEXT("DcsCaptureInspector")))
    {
        Inspector->Execute(TEXT("preview"));
        ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Tab, Inspector, Start=FPlatformTime::Seconds()]()
        {
            if (FPlatformTime::Seconds()-Start < 1.) return false;
            TArray<FColor> Colors;
            FIntVector Size;
            const FString Folder = FPaths::ProjectSavedDir() / TEXT("DreamCompute/Reports");
            IFileManager::Get().MakeDirectory(*Folder,true);
            if (!FSlateApplication::Get().TakeScreenshot(Inspector, Colors, Size) || Size.X<100 || Size.Y<100)
                AddError(TEXT("Inspector capture failed."));
            else
            {
                for (FColor& Color : Colors) Color.A=255;
                TestTrue(TEXT("Save inspector image"), FImageUtils::SaveImageByExtension(*(Folder/TEXT("Inspector.png")),
                    FImageView(Colors.GetData(),Size.X,Size.Y)));
            }
            Tab->RequestCloseTab();
            return true;
        }));
    }
    else Tab->RequestCloseTab();
    return !HasAnyErrors();
}
#endif
}
#undef LOCTEXT_NAMESPACE
