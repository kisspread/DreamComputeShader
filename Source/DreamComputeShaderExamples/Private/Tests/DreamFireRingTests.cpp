#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "DreamPipelineGPU.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamFireRingSliceTest, "DreamComputeShader.FireRing.MovingTorusSlice",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamFireRingSliceTest::RunTest(const FString&)
{
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (!TestTrue(TEXT("DreamComputeShader plugin available"), Plugin.IsValid())) return false;

    // Dispatch the shipped kernel. The second pass reads four actual RGBA16F texels
    // into a small persistent buffer so the test never needs a full texture readback.
    const FString Filename = Plugin->GetBaseDir() / TEXT("DreamSource/Compute/FireRing/SliceProbe.dcomp");
    const FString Source = TEXT(R"DCS(pipeline RingProbe {
        input Pose:buffer<float4>(capacity=4);
        state Cut:texture2d<half4>(size=(352,416));
        state Samples:buffer<float4>(capacity=4);
        hlslfun CutRing {
            read Controls:buffer<float4>; write Surface:texture2d<half4>;
            source=file("FireRing.hlsl"); entry=SliceCS;
        }
        hlslfun Inspect {
            threads=(1,1,1);
            read Wall:texture2d<half4>; write Out:buffer<float4>;
            hlsl="""
                Out[0] = Wall.Load(int3(176,110,0));
                Out[1] = Wall.Load(int3(121,110,0));
                Out[2] = Wall.Load(int3(230,110,0));
                Out[3] = Wall.Load(int3(176,164,0));
            """;
        }
        on tick {
            pass RingSlice {run=CutRing; over=elements(Cut); Controls=Pose; Surface=Cut;}
            pass ReadSlice {run=Inspect; over=one; Wall=Cut; Out=Samples;}
        }
    })DCS");

    FString Error;
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU Solver;
    if (!DreamPipelineLanguage::CompileText(Filename, Source, Plan, Error) || !Solver.LoadPlan(Plan, Error))
    {
        AddError(Error);
        return false;
    }

    FVector4f Samples[4];
    const auto Probe = [&](const FVector4f& Center, const FVector4f& Axis)
    {
        const FVector4f Pose[] = {Center, Axis, FVector4f(10,-4,3,0), FVector4f(0,0,0.5f,1.f/60.f)};
        FDreamPipelineInvocation Work;
        Work.Trigger = TEXT("tick");
        auto& Upload = Work.Uploads.AddDefaulted_GetRef();
        Upload.Name = TEXT("Pose");
        Upload.Bytes.Append(reinterpret_cast<const uint8*>(Pose), sizeof(Pose));
        TArray<uint8> Bytes;
        if (!Solver.Execute(Work, Error) || !Solver.SnapshotSync(TEXT("Samples"), Bytes, Error))
        {
            AddError(Error);
            return false;
        }
        if (!TestEqual(TEXT("Four float4 texels"), Bytes.Num(), int32(sizeof(Samples)))) return false;
        FMemory::Memcpy(Samples, Bytes.GetData(), sizeof(Samples));
        return true;
    };

    // At 0.5 cm per cell, the probes relative to (0,42,0) are (.25,.25),
    // (-27.25,.25), (27.25,.25), and (.25,27.25). Both wall probes are
    // sqrt(.25^2 + .25^2) from the 27 cm centerline of the 7.5 cm tube.
    const FVector4f Center(0,42,0,1);
    const FVector4f Up(0,1,0,0);
    const float WallDistance = FMath::Sqrt(0.125f) - 7.5f;
    if (!Probe(Center, Up)) return false;
    TestTrue(TEXT("The ring leaves the center open"), Samples[0].X > 19.f);
    TestEqual(TEXT("Left wall SDF in cm"), Samples[1].X, WallDistance, 0.01f);
    TestEqual(TEXT("Right wall SDF in cm"), Samples[2].X, WallDistance, 0.01f);
    TestTrue(TEXT("Clear above the cross-section"), Samples[3].X > 0.f);
    // In-plane velocity is translation plus omega cross displacement.
    TestEqual(TEXT("Moving wall follows translation and angular offset"), Samples[2].Y, 9.875f, 0.02f);
    TestEqual(TEXT("Left wall moves downward"), Samples[1].Z, -17.625f, 0.02f);
    TestEqual(TEXT("Right wall moves upward"), Samples[2].Z, 9.625f, 0.02f);

    if (!Probe(Center, FVector4f(1,0,0,0))) return false;
    TestTrue(TEXT("Rotating the axis clears both old walls"), Samples[1].X > 0.f && Samples[2].X > 0.f);
    TestEqual(TEXT("Rotated tube crosses the upper probe"), Samples[3].X, WallDistance, 0.01f);

    if (!Probe(FVector4f(0,42,27,1), Up)) return false;
    TestTrue(TEXT("An offset along the sheet normal closes the center"), Samples[0].X < -7.f);
    if (!Probe(FVector4f(0,42,48,1), Up)) return false;
    for (const auto& Sample : Samples)
        TestTrue(TEXT("Entire ring outside the sheet"), Sample.X > 0.f);

    if (!Probe(FVector4f(0,42,0,0), Up)) return false;
    for (const auto& Sample : Samples)
        TestTrue(TEXT("Disabled ring leaves no residual footprint"), Sample.X > 100.f);
    return true;
}

#endif
