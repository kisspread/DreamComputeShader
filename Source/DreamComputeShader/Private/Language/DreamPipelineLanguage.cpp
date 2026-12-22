#include "DreamPipelineLanguage.h"
#include "DreamComputeParser.h"

namespace DreamCompute
{
static bool CheckText(const FString& Filename, const FString& Source, FDreamPipelinePlan& OutPlan,
                      FDiagnostic& Error, const FCompileOptions& Options)
{
    Error = {};
    DreamDCS::FParser Parser(Filename, Source, Error, Options);
    if (!Parser.Parse())
        return false;
    FString Contents = Source;
    if (Parser.bUsesBatch)
        Contents += FString::Printf(TEXT("\nbatch=%d"), Options.BatchSize);
    for (const auto &K : Parser.Plan.Kernels)
        if (K.bExternal)
            Contents += TEXT("\n") + K.SourceFile + TEXT("|") + DreamDCS::HashString(K.Source);
    Parser.Plan.ProgramHash = DreamDCS::HashString(Contents);
    OutPlan = MoveTemp(Parser.Plan);
    return true;
}

bool CheckFile(const FString& Filename, FDreamPipelinePlan& OutPlan, FDiagnostic& Error, const FCompileOptions& Options)
{
    const FString File = Options.RestrictedRoot.IsEmpty() ? Sources::Resolve(Filename) : Filename;
    if (!FPaths::GetExtension(Filename).Equals(Sources::PipelineExtension, ESearchCase::IgnoreCase))
    {
        Error = {ECode::Path, {Filename}, TEXT("Expected a .dcomp pipeline file")};
        return false;
    }
    if (!Options.RestrictedRoot.IsEmpty() && !Sources::IsAllowedFile(File, Options.RestrictedRoot, Sources::PipelineExtension))
    {
        Error = {ECode::Path, {Filename}, TEXT("Invalid pipeline source path")};
        return false;
    }
    if (Options.Dependencies) Options.Dependencies->AddUnique(File);
    FString Source;
    if (File.IsEmpty() || !FFileHelper::LoadFileToString(Source, *File))
    {
        Error = {ECode::File, {File.IsEmpty() ? Filename : File}, TEXT("Could not open pipeline file")};
        return false;
    }
    return CheckText(File, Source, OutPlan, Error, Options);
}
}

bool DreamPipelineLanguage::CompileText(const FString &Filename, const FString &Source, FDreamPipelinePlan &OutPlan,
                                        FString &Error)
{
    return CompileText(Filename, Source, OutPlan, Error, 1);
}

bool DreamPipelineLanguage::CompileText(const FString &Filename, const FString &Source, FDreamPipelinePlan &OutPlan,
                                        FString &Error, int32 BatchSize)
{
    DreamCompute::FDiagnostic D;
    DreamCompute::FCompileOptions Options;
    Options.BatchSize = BatchSize;
    const bool bOK = DreamCompute::CheckText(Filename, Source, OutPlan, D, Options);
    Error = D.Format();
    return bOK;
}

bool DreamPipelineLanguage::CompileFile(const FString &Filename, FDreamPipelinePlan &OutPlan, FString &Error)
{
    return CompileFile(Filename, OutPlan, Error, 1);
}
bool DreamPipelineLanguage::CompileFile(const FString &Filename, FDreamPipelinePlan &OutPlan, FString &Error, int32 BatchSize)
{
    DreamCompute::FDiagnostic D;
    DreamCompute::FCompileOptions Options;
    Options.BatchSize = BatchSize;
    const bool bOK = DreamCompute::CheckFile(Filename, OutPlan, D, Options);
    Error = D.Format();
    return bOK;
}
