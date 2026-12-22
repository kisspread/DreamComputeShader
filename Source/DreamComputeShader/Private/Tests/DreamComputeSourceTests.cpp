// SPDX-License-Identifier: MIT
#include "DreamComputeSources.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "DreamComputeDiagnostics.h"
#include "Runtime/DreamComputeCache.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSourcePathsTest, "DreamComputeShader.Language.SourceRoots",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamSourcePathsTest::RunTest(const FString&)
{
    using namespace DreamCompute;
    const FString Short = TEXT("plugin:Basics/Hello.dcomp");
    const FString Qualified = TEXT("Plugin.DreamComputeShader:Basics/Hello.dcomp");
    const FString Unit = Sources::Resolve(Short);
    TestTrue(TEXT("File exists"), FPaths::FileExists(Unit));
    TestEqual(TEXT("Qualified path"), Sources::Resolve(Qualified), Unit);
    TestEqual(TEXT("Display path"), Sources::DisplayName(Unit), Qualified);
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    TestEqual(TEXT("Previous absolute paths"), Sources::Resolve(FPaths::ConvertRelativePathToFull(
        Plugin->GetBaseDir() / TEXT("Pipelines/Crowd.dcomp"))), Sources::Resolve(TEXT("plugin:Crowd.dcomp")));
    FString File, Root;
    TestTrue(TEXT("A qualified MCP path"), Sources::ResolveRequest(Qualified, File, Root));
    TestEqual(TEXT("Same path as actor"), File, Unit);
    for (const auto& Path : {Unit, FString(TEXT("plugin:../Secret.dcomp")), FString(TEXT("Config/Secret.dcomp")),
             FString(TEXT("plugin:Basics/Hello.hlsl")), FString(TEXT("plugin:Basics/Hello.dcomp:alt.dcomp"))})
        TestFalse(TEXT("Refuse access outside registered pipeline paths"), Sources::ResolveRequest(Path, File, Root));

    TSet<int32> Seen;
    for (const auto& D : Catalog())
    {
        TestFalse(TEXT("Diagnostic numbers are unique"), Seen.Contains(int32(D.Code)));
        Seen.Add(int32(D.Code));
        TestTrue(TEXT("Every code has a fix"), FCString::Strlen(D.Fix) > 0);
    }
    FDreamPipelinePlan Plan;
    FDiagnostic D;
    if (!CheckFile(Short, Plan, D)) { AddError(D.Format()); return false; }
    const FString Hash = Plan.ProgramHash;
    TestFalse(TEXT("Only pipeline units can be compiled as files"), CheckFile(TEXT("plugin:SeedCrowd.hlsl"), Plan, D));
    TestEqual(TEXT("Wrong file type rejected before parsing"), D.Id(), FString(TEXT("DCS9002")));
    TestEqual(TEXT("An invalid extension preserves the current plan"), Plan.ProgramHash, Hash);
    FCompileOptions Options;
    Options.RestrictedRoot = FPaths::ProjectSavedDir();
    TestFalse(TEXT("Root restriction"), CheckFile(Unit, Plan, D, Options));
    TestEqual(TEXT("DCS9002"), D.Id(), FString(TEXT("DCS9002")));
    TestEqual(TEXT("Preserve plan on failure"), Plan.ProgramHash, Hash);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamComputeProgramCacheTest, "DreamComputeShader.DCS.GPU.SharedSource",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamComputeProgramCacheTest::RunTest(const FString&)
{
    using namespace DreamCompute;
    const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() /
        (TEXT("DcsSource-") + FGuid::NewGuid().ToString() + TEXT(".dcomp")));
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Filename); };
    FString Source;
    if (!FFileHelper::LoadFileToString(Source, *Sources::Resolve(TEXT("plugin:Basics/Hello.dcomp"))) ||
        !FFileHelper::SaveStringToFile(Source, *Filename)) return false;
    const auto Program = FSourceProgram::Acquire(Filename);
    TArray<FDreamPipelineGPU> Instances;
    uint64 Revision = 0;
    FString Error;
    for (int32 Index = 0; Index < 100; ++Index)
    {
        auto Same = FSourceProgram::Acquire(Filename);
        const auto* Compiled = Same->Refresh(Revision, Error);
        if (!Compiled) { AddError(Error); return false; }
        Instances.Add(Compiled->CreateInstance());
    }
    TestTrue(TEXT("Independent state"), Instances[0].GetRenderState() != Instances.Last().GetRenderState());
    TestTrue(TEXT("Same immutable program"), Instances[0].GetPlan() == Instances.Last().GetPlan());
    for (int32 Frame = 0; Frame < 120; ++Frame)
        for (int32 Index = 0; Index < Instances.Num(); ++Index)
            if (Program->NeedsRefresh(Revision)) { AddError(TEXT("Spurious invalidation")); return false; }
    TestEqual(TEXT("100 instances, one initial parse"), Program->GetParseCount(), 1u);
    TestEqual(TEXT("Only one program build"), Program->GetBuildCount(), 1u);
    TestTrue(TEXT("Batch variant cache keys"), FSourceProgram::Acquire(Filename, 3) != Program);
    FDreamPipelineGPU HostA, HostB;
    TestTrue(TEXT("Public shared API"), HostA.LoadSharedFile(Filename,Error));
    TestTrue(TEXT("Second public API load"), HostB.LoadSharedFile(Filename,Error));
    TestTrue(TEXT("Native hosts share compiled code"), HostA.GetPlan()==HostB.GetPlan() && HostA.GetPlan()==Instances[0].GetPlan());
    TestTrue(TEXT("Native hosts have separate storage"), HostA.GetRenderState()!=HostB.GetRenderState());
    TestFalse(TEXT("Reject invalid batch"), HostB.LoadSharedFile(Filename,Error,0));
    const FString Hash = Instances[0].GetPlan()->ProgramHash;
    if (!FFileHelper::SaveStringToFile(TEXT("pipeline Missing {"), *Filename)) return false;
    Program->Invalidate();
    TestNull(TEXT("Bad edit"), Program->Refresh(Revision, Error));
    TestTrue(TEXT("Structured error code"), Error.Contains(TEXT("DCS1002")));
    TestNull(TEXT("The failed result is cached"), Program->Refresh(Revision, Error));
    TestEqual(TEXT("Do not parse an unchanged error twice"), Program->GetParseCount(), 2u);
    TestEqual(TEXT("Last good program"), Instances[0].GetPlan()->ProgramHash, Hash);
    if (!FFileHelper::SaveStringToFile(Source.Replace(TEXT("= 2;"), TEXT("= 3;")), *Filename)) return false;
    const auto* Updated = Program->Refresh(Revision, Error, true);
    if (!Updated) { AddError(Error); return false; }
    const auto State = Instances[0].GetRenderState();
    TestTrue(TEXT("Compatible edit"), Instances[0].AdoptProgram(*Updated, Error));
    TestTrue(TEXT("Storage retained"), Instances[0].GetRenderState() == State);
    TestNotEqual(TEXT("Program changed"), Instances[0].GetPlan()->ProgramHash, Hash);
    TestEqual(TEXT("Sibling can wait to adopt"), Instances.Last().GetPlan()->ProgramHash, Hash);
    if (!FFileHelper::SaveStringToFile(Source.Replace(TEXT("capacity=65"), TEXT("capacity=67")), *Filename)) return false;
    const auto* Resized = Program->Refresh(Revision, Error, true);
    if (!Resized) { AddError(Error); return false; }
    TestFalse(TEXT("Incompatible edit requires reset"), Instances[0].AdoptProgram(*Resized, Error));
    TestTrue(TEXT("Layout diagnostic"), Error.Contains(TEXT("DCS6001")));
    TestTrue(TEXT("Rejected layout did not destroy storage"), Instances[0].GetRenderState() == State);
    return !HasAnyErrors();
}
// Measures discovery and cache costs only. No solver, render draws or snapshot fences in the timed loop.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamComputeSourceScaling, "DreamComputeShader.DCS.GPU.SourceScaling",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamComputeSourceScaling::RunTest(const FString&)
{
    using namespace DreamCompute;
    const FString File = Sources::Resolve(TEXT("plugin:Crowd.dcomp"));
    const auto Source = FSourceProgram::Acquire(File);
    FString Error;
    uint64 Revision = 0;
    const auto* Template = Source->Refresh(Revision, Error);
    if (!Template) { AddError(Error); return false; }
    const uint32 WarmParses = Source->GetParseCount();
    const uint32 WarmBuilds = Source->GetBuildCount();
    for (const int32 Count : {1, 10, 100, 1000})
    {
        TArray<FDreamPipelineGPU> Instances;
        TArray<uint64> Revisions;
        Instances.Reserve(Count);
        Revisions.Init(Revision,Count);
        const double Begin = FPlatformTime::Seconds();
        for (int32 I=0; I<Count; ++I)
        {
            if (!Instances.AddDefaulted_GetRef().LoadSharedFile(File, Error))
            { AddError(Error); return false; }
        }
        const double Loaded = FPlatformTime::Seconds();
        int32 Misses = 0;
        constexpr int32 Frames = 600;
        for (int32 Frame=0; Frame<Frames; ++Frame)
            for (uint64 Last : Revisions) Misses += Source->NeedsRefresh(Last) ? 1 : 0;
        const double Checked = FPlatformTime::Seconds();
        TestEqual(TEXT("No invalidation without edits"), Misses, 0);
        TestEqual(TEXT("No warm parse"), Source->GetParseCount(), WarmParses);
        TestEqual(TEXT("No warm program build"), Source->GetBuildCount(), WarmBuilds);
        TestTrue(TEXT("All instances bind the same immutable plan"), !Instances.ContainsByPredicate(
            [Template](const auto& I){return I.GetPlan() != Template->GetPlan();}));
        // Replay the previous actor hot-path operation once per instance.
        const double ReparseStart = FPlatformTime::Seconds();
        int32 Compiled = 0;
        for (int32 I=0; I<Count; ++I)
        {
            FDreamPipelinePlan P;
            if (DreamPipelineLanguage::CompileFile(File,P,Error) && P.ProgramHash == Template->GetPlan()->ProgramHash) ++Compiled;
        }
        const double ReparseEnd = FPlatformTime::Seconds();
        TestEqual(TEXT("Comparison path produced the same plan"), Compiled, Count);
        AddInfo(FString::Printf(TEXT("DCS_SCALE instances=%d warmBindMs=%.6f idleCheckUsPerFrame=%.6f reparseSweepMs=%.6f warmParses=0 warmBuilds=0"),
            Count,(Loaded-Begin)*1000.,(Checked-Loaded)*1000000./Frames,(ReparseEnd-ReparseStart)*1000.));
    }
    return !HasAnyErrors();
}
#endif
