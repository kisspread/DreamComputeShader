#include "DreamPipelineGPU.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamBundledPipelines, "DreamComputeShader.DCS.GPU.BundledPipelines",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamBundledPipelines::RunTest(const FString&)
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (!TestTrue(TEXT("DCS plugin available"), Plugin.IsValid())) return false;
    const FString Root = Plugin->GetBaseDir() / TEXT("DreamSource/Compute");
    // Limit the check to shipped presets. Local drafts under DreamSource/Compute are not test inputs.
    const TCHAR* Presets[] = {
        TEXT("ArchWorkshop"), TEXT("Crowd"), TEXT("FishSchool"), TEXT("Ground"), TEXT("GuidedReach"),
        TEXT("Meadow"), TEXT("MedievalTown"), TEXT("PlanterWorks"), TEXT("RiverBanks"), TEXT("RoadMesh"), TEXT("ShallowBasin"), TEXT("SplineStairs"),
        TEXT("Villagers"), TEXT("Watershed"), TEXT("WindCloth"), TEXT("CloudSurfing/CloudSurfing"),
        TEXT("TorchFlow/TorchFlow"), TEXT("FireRing/FireRing"), TEXT("Cistern/Cistern"),
        TEXT("Logistics/Logistics"), TEXT("Tide/Tide"), TEXT("Reclaim/Impact"), TEXT("Basics/Hello"), TEXT("Basics/Ripple"), TEXT("Basics/Mark")
    };
    for (const TCHAR* Preset : Presets)
    {
        FDreamPipelineGPU Pipeline;
        FString Error;
        if (!Pipeline.LoadFile(Root / (FString(Preset) + TEXT(".dcomp")), Error))
        {
            AddError(FString(Preset) + TEXT(" - ") + Error);
            continue;
        }
        AddInfo(FString::Printf(TEXT("Loaded %s, %d stages"), Preset, Pipeline.GetPlan()->Passes.Num()));
    }
    return !HasAnyErrors();
}
#endif
