#include "DreamPipelineCommandlet.h"
#include "DreamPipelineLanguage.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

UDreamPipelineCommandlet::UDreamPipelineCommandlet()
{
    IsClient = false;
    IsServer = false;
    IsEditor = true;
    LogToConsole = true;
}

int32 UDreamPipelineCommandlet::Main(const FString &Params)
{
    FString Filename;
    if (!FParse::Value(*Params, TEXT("Source="), Filename) || Filename.IsEmpty())
    {
        UE_LOG(LogTemp, Error, TEXT("Usage: -run=DreamPipeline -Source=<file.dcs> [-Dump=<output.txt>]"));
        return 2;
    }
    if (FPaths::IsRelative(Filename))
        Filename = FPaths::Combine(FPaths::ProjectDir(), Filename);
    Filename = FPaths::ConvertRelativePathToFull(Filename);
    FDreamPipelinePlan Plan;
    FString Diagnostics;
    if (!DreamPipelineLanguage::CompileFile(Filename, Plan, Diagnostics))
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Diagnostics);
        return 1;
    }
    const FString Text = Plan.Dump();
    FString DumpPath;
    if (FParse::Value(*Params, TEXT("Dump="), DumpPath))
    {
        if (FPaths::IsRelative(DumpPath))
            DumpPath = FPaths::Combine(FPaths::ProjectDir(), DumpPath);
        if (!FFileHelper::SaveStringToFile(Text, *DumpPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
        {
            UE_LOG(LogTemp, Error, TEXT("Could not write execution plan to %s"), *DumpPath);
            return 2;
        }
    }
    UE_LOG(LogTemp, Display, TEXT("%s"), *Text);
    return 0;
}
