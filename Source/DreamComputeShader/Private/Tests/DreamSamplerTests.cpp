#include "DreamPipelineGPU.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamClampAndWrap, "DreamComputeShader.DCS.GPU.ClampAndWrap",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamClampAndWrap::RunTest(const FString&)
{
    const FString Source = TEXT(R"DCS(pipeline Samplers {
        temp Ramp : texture2d<float>(size=(2,1));
        state Result : buffer<float4>(capacity=1);
        hlslfun Fill {
            threads=(2,1,1);
            write Dest : texture2d<float>;
            hlsl=""" Dest[Cell] = float(Cell.x); """;
        }
        hlslfun Probe {
            threads=(1,1,1);
            read Image : texture2d<float>;
            write Out : buffer<float4>;
            hlsl="""
                Out[0] = float4(Image.SampleLevel(DcsLinearClamp, float2(-0.25,0.5), 0),
                                Image.SampleLevel(DcsLinearClamp, float2(1.25,0.5), 0),
                                Image.SampleLevel(DcsLinearClamp, float2(0.5,0.5), 0),
                                Image.SampleLevel(DcsLinearWrap, float2(1.25,0.5), 0));
            """;
        }
        on tick {
            pass Seed { run=Fill; over=elements(Ramp); Dest=Ramp; }
            pass Inspect { run=Probe; over=one; Image=Ramp; Out=Result; }
        }
    })DCS");
    FString Error;
    FDreamPipelinePlan Plan;
    if (!DreamPipelineLanguage::CompileText(TEXT("Samplers.dcomp"), Source, Plan, Error))
    {
        AddError(Error);
        return false;
    }
    FDreamPipelineGPU GPU;
    FDreamPipelineInvocation Tick;
    Tick.Trigger = TEXT("tick");
    auto& Probe = Plan.Kernels[1];
    const FString Both = Probe.Source;
    const FString ClampOnly = Both.Replace(TEXT("DcsLinearWrap"), TEXT("DcsLinearClamp"));
    const auto Check = [&](const TCHAR* Label, bool bBoth)
    {
        Plan.ProgramHash += Label;
        TArray<uint8> Bytes;
        if (!GPU.LoadPlan(Plan, Error) || !GPU.Execute(Tick, Error) || !GPU.SnapshotSync(TEXT("Result"), Bytes, Error))
        {
            AddError(FString(Label) + TEXT(": ") + Error);
            return false;
        }
        FVector4f Sample;
        if (!TestEqual(TEXT("Read exactly one result"), Bytes.Num(), int32(sizeof(Sample))))
            return false;
        FMemory::Memcpy(&Sample, Bytes.GetData(), sizeof(Sample));
        return TestTrue(Label, Sample.Equals(FVector4f(0, 1, 0.5f, bBoth ? 0.f : 1.f), 0.001f));
    };
    if (!Check(TEXT("Inline clamp and wrap"), true)) return false;
    Probe.Source = ClampOnly;
    if (!Check(TEXT("Inline clamp alone"), false)) return false;

    Probe.bExternal = true;
    Probe.Entry = TEXT("Main");
    Probe.SourceFile = TEXT("Samplers.hlsl");
    const FString Prefix = TEXT("Texture2D<float> Image; RWStructuredBuffer<float4> Out; [numthreads(1,1,1)] void Main() {");
    Probe.Source = TEXT("SamplerState DcsLinearWrap : register(s0); SamplerState DcsLinearClamp : register(s1);\n")
        + Prefix + Both + TEXT("}");
    if (!Check(TEXT("External clamp and wrap"), true)) return false;
    const FString External = TEXT("SamplerState DcsLinearClamp : register(s0);\n") + Prefix + ClampOnly + TEXT("}");
    Probe.Source = External;
    if (!Check(TEXT("External clamp alone"), false)) return false;

    Plan.ProgramHash += TEXT("/unknown");
    Probe.Source = External.Replace(TEXT("DcsLinearClamp"), TEXT("UnknownSampler"));
    TestFalse(TEXT("Unexpected sampler name"), GPU.LoadPlan(Plan, Error));
    TestTrue(TEXT("Diagnostic gives a supported sampler name"), Error.Contains(TEXT("DcsLinearClamp")));
    Plan.ProgramHash += TEXT("/sparse");
    Probe.Source = External.Replace(TEXT("register(s0)"), TEXT("register(s1)"));
    TestFalse(TEXT("Reject an unbound slot before a lone sampler"), GPU.LoadPlan(Plan, Error));
    TestTrue(TEXT("Diagnostic gives the single sampler slot"), Error.Contains(TEXT("register(s0)")));
    Plan.ProgramHash += TEXT("/comparison");
    Probe.Source = External.Replace(TEXT("SamplerState"), TEXT("SamplerComparisonState"))
        .Replace(TEXT("SampleLevel"), TEXT("SampleCmpLevelZero"));
    TestFalse(TEXT("Reject comparison sampling"), GPU.LoadPlan(Plan, Error));
    TestTrue(TEXT("Diagnostic identifies wrong HLSL type"), Error.Contains(TEXT("SamplerComparisonState")));
    return true;
}
#endif
