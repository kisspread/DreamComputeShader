// SPDX-License-Identifier: MIT
#include "DreamPipelineCommandlet.h"

#include "MCP/DreamComputeMCPActions.h"
#include "DreamComputeSources.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "RHI.h"

UDreamPipelineCommandlet::UDreamPipelineCommandlet()
{
    IsClient = false;
    IsServer = false;
    IsEditor = true;
    LogToConsole = true;
}

int32 UDreamPipelineCommandlet::Main(const FString& Params)
{
    using namespace UE::DreamCompute::Editor::MCP;
    FActionCall Call;
    FString Filename, DumpPath, RequestPath, ReportPath;
    FParse::Value(*Params, TEXT("Dump="), DumpPath);
    FParse::Value(*Params, TEXT("Report="), ReportPath);
    Call.bCanRender = FApp::CanEverRender() && GDynamicRHI && !GUsingNullRHI;
    if (FParse::Value(*Params, TEXT("Request="), RequestPath))
    {
        FString Request;
        if (!FFileHelper::LoadFileToString(Request, *RequestPath)) return 2;
        auto Json = ParseJsonObject(Request);
        const TSharedPtr<FJsonObject>* Args = nullptr;
        if (!Json || !Json->TryGetStringField(TEXT("action"), Call.Action) ||
            !Json->TryGetObjectField(TEXT("args"), Args) || !Args || !Args->IsValid()) return 2;
        Call.Args = Args->ToSharedRef();
    }
    else
    {
        if (!FParse::Value(*Params, TEXT("Source="), Filename) || Filename.IsEmpty())
        {
            UE_LOG(LogTemp, Error, TEXT("Usage: -run=DreamPipeline -Source=<file.dcomp> [-Dump=<output.txt>]"));
            return 2;
        }
        Call.Action = TEXT("dump");
        Call.Args->SetStringField(TEXT("file"), Filename);
    }

    FResult Result;
    if (Call.Action == TEXT("check-all"))
    {
        Result = FResult::MakeOk(TEXT("No sources."));
        TArray<FString> Files;
        for (const auto& Root : ::DreamCompute::Sources::Roots())
            IFileManager::Get().FindFilesRecursive(Files, *Root.Directory, TEXT("*.dcomp"), true, false, false);
        Files.Sort();
        int32 Failed = 0;
        Call.Action = TEXT("check");
        for (const FString& File : Files)
        {
            Call.Args->SetStringField(TEXT("file"), File);
            FResult Item = RunAction(Call, true);
            if (!Item.IsOk()) ++Failed;
            Result.Diagnostics.Append(Item.Diagnostics);
        }
        Result.Outcome = Files.IsEmpty() ? EOutcome::Refused : Failed ? EOutcome::SourceError : EOutcome::Ok;
        Result.Summary = FString::Printf(TEXT("Checked %d pipelines, %d failed."), Files.Num(), Failed);
        Result.Data = MakeShared<FJsonObject>();
        Result.Data->SetNumberField(TEXT("checked"), Files.Num());
        Result.Data->SetNumberField(TEXT("failed"), Failed);
    }
    else Result = RunAction(Call, true);

    if (!ReportPath.IsEmpty() && !FFileHelper::SaveStringToFile(SerializeJson(Result.ToJson()), *ReportPath,
        FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return 2;
    if (!Result.IsOk())
    {
        for (const auto& D : Result.Diagnostics)
            UE_LOG(LogTemp, Error, TEXT("%s(%d,%d): error %s: %s"), *D.File, D.Line, D.Column, *D.Code, *D.Message);
        UE_LOG(LogTemp, Error, TEXT("%s"), *Result.Summary);
        return Result.Outcome == EOutcome::SourceError ? 1 : 2;
    }
    if (!DumpPath.IsEmpty())
    {
        if (FPaths::IsRelative(DumpPath)) DumpPath = FPaths::ProjectDir() / DumpPath;
        if (!FFileHelper::SaveStringToFile(Result.Text, *DumpPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            UE_LOG(LogTemp, Error, TEXT("Could not write execution plan to %s"), *DumpPath);
            return 2;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("%s"), *Result.Summary);
    if (ReportPath.IsEmpty()) UE_LOG(LogTemp, Display, TEXT("%s"), *Result.Text);
    return 0;
}
