// SPDX-License-Identifier: MIT
#include "DreamComputeDiagnostics.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DreamComputeSources.h"
#include "DreamComputeSourceSettings.h"
#include "Runtime/DreamComputeCache.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamComputeCorpus, "DreamComputeShader.Language.Corpus",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamComputeCorpus::RunTest(const FString&)
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (!Plugin) return false;
    const FString Root = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir()/TEXT("Tests"));
    if (!FPaths::DirectoryExists(Root / TEXT("Corpus")))
    {
        // A release archive excludes developer-only fixtures.
        if (Plugin->GetDescriptor().bInstalled) return true;
        AddError(TEXT("Missing Tests/Corpus"));
        return false;
    }
    struct FCase { const TCHAR* File; const TCHAR* Code; int32 Line; };
    const FCase Cases[] = {
        {TEXT("Parse.bad.dcs"), TEXT("DCS1002"), 3},
        {TEXT("Binding.bad.dcs"), TEXT("DCS3004"), 8},
        {TEXT("Import.bad.dcs"), TEXT("DCS9001"), 5},
        {TEXT("Access.bad.dcs"), TEXT("DCS3005"), 8},
        {TEXT("Counter.ok.dcs"), TEXT(""), 0}
    };
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(Root / TEXT("Corpus/*.dcs")), true, false);
    TestEqual(TEXT("Every fixture has an expectation"), Files.Num(), int32(UE_ARRAY_COUNT(Cases)));
    FDreamPipelinePlan Plan;
    DreamCompute::FDiagnostic Diagnostic;
    for (const FCase& Item : Cases)
    {
        const bool Ok = DreamCompute::CheckFile(Root / TEXT("Corpus") / Item.File, Plan, Diagnostic);
        TestEqual(Item.File, Ok, Item.Line == 0);
        if (!Ok)
        {
            TestEqual(Item.File, Diagnostic.Id(), FString(Item.Code));
            TestEqual(Item.File, Diagnostic.Span.Line, Item.Line);
            TestTrue(Item.File, Diagnostic.Span.Column > 0);
        }
    }
    if (!DreamCompute::CheckFile(TEXT("plugin:Basics/Hello.dcs"), Plan, Diagnostic)) return false;
    TArray<FString> Lines;
    Plan.Dump().ParseIntoArrayLines(Lines);
    Lines.RemoveAll([](const FString& S) { return S.StartsWith(TEXT("program ")) || S.StartsWith(TEXT("layout ")); });
    FString Expected;
    if (!FFileHelper::LoadFileToString(Expected, *(Root / TEXT("Expected/Hello.plan.txt")))) return false;
    Expected.ReplaceInline(TEXT("\r"), TEXT(""));
    TestEqual(TEXT("Stable plan format"), FString::Join(Lines, TEXT("\n")), Expected.TrimEnd());
    return !HasAnyErrors();
}

#if WITH_EDITOR
namespace DreamComputeCacheTests
{
struct FWatch : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    FString Dir, Unit, Kernel;
    TSharedPtr<DreamCompute::FSourceProgram> Source;
    uint64 Revision = 0;
    double Started = 0;
    bool bEdited = false;
    FString Before;

    explicit FWatch(FAutomationTestBase* Owner) : Test(Owner)
    {
        Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() /
            (TEXT("DcsWatch-") + FGuid::NewGuid().ToString()));
        Unit = Dir / TEXT("Watch.dcs");
        Kernel = Dir / TEXT("Fill.hlsl");
    }
    ~FWatch()
    {
        Source.Reset();
        IFileManager::Get().Delete(*Kernel);
        IFileManager::Get().Delete(*Unit);
        IFileManager::Get().DeleteDirectory(*Dir, false, false);
    }
    bool Update() override
    {
        const double Now = FPlatformTime::Seconds();
        const FString Body = TEXT("RWStructuredBuffer<uint> Result;\n[numthreads(1,1,1)] void Main(){Result[0]=7;}");
        FString Error;
        if (!Source)
        {
            IFileManager::Get().MakeDirectory(*Dir,true);
            const FString Program = TEXT(R"DCS(pipeline Watch {
                state Total:buffer<uint>(capacity=1);
                hlslfun F {write Result:buffer<uint>; source=file("Fill.hlsl"); entry=Main;}
                on init { pass Apply {run=F; over=one; Result=Total;} }
            })DCS");
            if (!FFileHelper::SaveStringToFile(Program,*Unit) || !FFileHelper::SaveStringToFile(Body,*Kernel))
            { Test->AddError(TEXT("Could not prepare watch fixture")); return true; }
            Source = DreamCompute::FSourceProgram::Acquire(Unit);
            const auto* Initial = Source->Refresh(Revision,Error);
            if (!Initial) { Test->AddError(Error); return true; }
            Before = Initial->GetPlan()->ProgramHash;
            Started = Now;
            return false;
        }
        if (Now-Started>8.0) { Test->AddError(TEXT("The external edit never reached the shared program")); return true; }
        if (Now-Started<0.35) return false;
        if (!bEdited)
        {
            if (Source->NeedsRefresh(Revision)) { Test->AddError(TEXT("Idle program was invalidated")); return true; }
            if (!FFileHelper::SaveStringToFile(Body.Replace(TEXT("=7;"),TEXT("=9;")),*Kernel))
            { Test->AddError(TEXT("Could not edit HLSL")); return true; }
            bEdited = true;
            return false;
        }
        if (!Source->NeedsRefresh(Revision)) return false;
        const auto* Program = Source->Refresh(Revision,Error);
        if (!Program) { Test->AddError(Error); return true; }
        Test->TestNotEqual(TEXT("External change updated the program"), Program->GetPlan()->ProgramHash, Before);
        Test->TestEqual(TEXT("One reparse"), Source->GetParseCount(), 2u);
        auto GPU = Program->CreateInstance();
        FDreamPipelineInvocation Init;
        Init.Trigger = TEXT("init");
        TArray<uint8> Read;
        if (!GPU.Execute(Init,Error) || !GPU.SnapshotSync(TEXT("Total"),Read,Error) || Read.Num()!=4)
        { Test->AddError(Error); return true; }
        uint32 N = 0;
        FMemory::Memcpy(&N,Read.GetData(),4);
        Test->TestEqual(TEXT("Edited shader output"), N, 9u);
        return true;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamComputeWatch, "DreamComputeShader.DCS.GPU.ExternalFileWatch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamComputeWatch::RunTest(const FString&)
{
    if (!GetDefault<UDreamComputeSourceSettings>()->bAutoReload)
    {
        AddError(TEXT("The watcher test requires Dream Source > Compute > Auto Reload."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(DreamComputeCacheTests::FWatch(this));
    return true;
}
#endif
#endif
