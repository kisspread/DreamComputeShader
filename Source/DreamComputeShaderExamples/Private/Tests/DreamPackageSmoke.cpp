// SPDX-License-Identifier: MIT
// Development-only acceptance path. Invoked only with -DcsPackageSmoke on L_Crowd.
#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING
#include "Containers/Ticker.h"
#include "DreamComputeSources.h"
#include "DreamPipelineActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace DreamComputePackage
{
static FTSTicker::FDelegateHandle Handle;
static bool ValidateWorld(UWorld& World, FString& Error)
{
    ADreamPipelineActor* Host = nullptr;
    for (TActorIterator<ADreamPipelineActor> It(&World); It; ++It)
        if (It->PipelineFile.EndsWith(TEXT("Crowd.dcomp"))) { Host=*It; break; }
    if (!Host) { Error = TEXT("Expected L_Crowd with its pipeline actor."); return false; }
    const FString Source = DreamCompute::Sources::Resolve(Host->PipelineFile);
    if (!FPaths::FileExists(Source) || !FPaths::FileExists(FPaths::GetPath(Source)/TEXT("SeedCrowd.hlsl")))
    { Error = TEXT("Missing staged pipeline or external kernel."); return false; }
    if (!Host->ResetPipeline() || !Host->StepSimulation(1.f/60.f))
    { Error = Host->LastError; return false; }
    const auto Count = Host->InspectIntegers(TEXT("Live"));
    const auto A = Host->InspectFloats(TEXT("Agents"));
    if (Count.Num()!=1 || Count[0]!=416 || A.IsEmpty()) { Error = TEXT("Unexpected Crowd state."); return false; }
    if (!Host->StepSimulation(.125f)) { Error = Host->LastError; return false; }
    const auto B = Host->InspectFloats(TEXT("Agents"));
    if (B.Num()!=A.Num() || !FMath::IsNearlyEqual(B[0]-A[0],.060f,.0001f))
    { Error = TEXT("The expected GPU integration step did not reach the persistent buffer."); return false; }
    // The authored map sets 416 / 0.48. Verify both this override and the 256 / 0.6 source defaults.
    Host->Parameters.Reset();
    if (!Host->ResetPipeline() || !Host->StepSimulation(.125f))
    { Error = Host->LastError; return false; }
    const auto Defaults = Host->InspectIntegers(TEXT("Live"));
    const auto C = Host->InspectFloats(TEXT("Agents"));
    if (Defaults.Num()!=1 || Defaults[0]!=256 || C.IsEmpty() || !FMath::IsNearlyEqual(C[0],.075f,.0001f))
    { Error = FString::Printf(TEXT("Default state mismatch: %d instances, angle %.6f"),
        Defaults.IsEmpty() ? -1 : Defaults[0], C.IsEmpty() ? -1.f : C[0]); return false; }
    UE_LOG(LogTemp, Display, TEXT("DCS_PACKAGE_PASS world=%s count=%d delta=%.6f defaults=%d,%.6f source=%s"),
        *World.GetName(), Count[0], B[0]-A[0], Defaults[0], C[0], *Source);
    return true;
}

void Register()
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("DcsPackageSmoke")) || IsRunningCommandlet()) return;
    Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [Deadline=FPlatformTime::Seconds()+120.](float)
    {
        UWorld* Game = nullptr;
        if (GEngine)
            for (const auto& Context : GEngine->GetWorldContexts())
                if (Context.WorldType==EWorldType::Game && Context.World() && Context.World()->HasBegunPlay())
                    Game = Context.World();
        if (!Game && FPlatformTime::Seconds()<Deadline) return true;
        FString Error = TEXT("No game world started.");
        const bool bOk = Game && ValidateWorld(*Game, Error);
        if (!bOk) UE_LOG(LogTemp, Error, TEXT("DCS_PACKAGE_FAILED %s"),*Error);
        FPlatformMisc::RequestExitWithStatus(false, bOk ? 0 : 1);
        return false;
    }), .5f);
}

void Unregister()
{
    if (Handle.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Handle);
    Handle.Reset();
}
}
#endif
