#include "DreamPipelineLanguage.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace DreamDCSTests
{
static const TCHAR *Source = TEXT(R"DCS(pipeline Example {
    record Particle { float4 Position; uint Tag; }
    input Samples : buffer<float4>(capacity=73);
    temp Work : buffer<float4>(capacity=73);
    state Items : buffer<DreamInstance>(capacity=73);
    state Count : counter(of=Items);
    state Agents : buffer<Particle>(capacity=73);
    param Scale : float = 2;
    hlslfun Copy {
        threads=(64,1,1);
        read Src : buffer<float4>;
        write Dst : buffer<float4>;
        param Factor : float;
        hlsl="""
            Dst[Index] = Src[Index] * Factor;
        """;
    }
    hlslfun Place {
        threads=(32,1,1);
        read Src : buffer<float4>;
        write Dst : buffer<DreamInstance>;
        hlsl=""" DreamInstance value = (DreamInstance)0; value.Position = Src[Index]; Dst[Index]=value; """;
    }
    on changed(path,spacing) {
        pass Filter { run=Copy; over=range(DirtySamples,1); Src=Samples; Dst=Work; Factor=Scale; }
        pass Layout { run=Place; over=range(DirtySamples); Src=Work; Dst=Items; }
    }
    output Stones=instances(StepMesh,Items,Count);
})DCS");

static bool Compile(const FString &SourceText, FDreamPipelinePlan &Out, FString &Error)
{
    return DreamPipelineLanguage::CompileText(TEXT("test.dcs"), SourceText, Out, Error);
}
} // namespace DreamDCSTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPipelineFrontEndTest, "DreamComputeShader.Language.CompileAndDump",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamPipelineFrontEndTest::RunTest(const FString &)
{
    FDreamPipelinePlan Plan;
    FString Error;
    const FString Text = DreamDCSTests::Source;
    if (!TestTrue(TEXT("Compile typed pipeline"), DreamDCSTests::Compile(Text, Plan, Error)))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Struct stride"), Plan.Records[0].Stride, 20);
    TestEqual(TEXT("Native output stride"), Plan.FindResource(TEXT("Items"))->Stride, 48);
    TestEqual(TEXT("Original HLSL source line"), Plan.Kernels[0].SourceLine, 14);
    TestEqual(TEXT("Kernel group size"), Plan.Kernels[0].Threads, FIntVector(64, 1, 1));
    TestEqual(TEXT("Phase count"), Plan.Passes.Num(), 2);
    TestTrue(TEXT("Dump describes domain and port binding"),
             Plan.Dump().Contains(TEXT("over=range(DirtySamples,1)")) && Plan.Dump().Contains(TEXT("write Dst = Items")));
    const FString OriginalHash = Plan.ProgramHash;
    const FString OriginalLayout = Plan.LayoutHash;
    TestTrue(TEXT("Kernel edit"),
             DreamDCSTests::Compile(Text.Replace(TEXT("Src[Index] * Factor"), TEXT("Src[Index] + Factor")), Plan, Error));
    TestNotEqual(TEXT("Kernel edit changes program"), Plan.ProgramHash, OriginalHash);
    TestEqual(TEXT("Kernel edit preserves state"), Plan.LayoutHash, OriginalLayout);
    const FString Rebound = Text.Replace(TEXT("instances(StepMesh,Items,Count);"),
                                         TEXT("instances(NewMesh,Items,Count); output CopyOfStones=instances(Decor,Items,Count);"));
    TestTrue(TEXT("Bind two outputs to an existing persistent buffer"), DreamDCSTests::Compile(Rebound, Plan, Error));
    TestEqual(TEXT("Rebinding or adding presentation outputs preserves state"), Plan.LayoutHash, OriginalLayout);
    TestNotEqual(TEXT("New presentation bindings change the execution plan"), Plan.ProgramHash, OriginalHash);
    TestEqual(TEXT("Both output bindings survive the edit"), Plan.Outputs.Num(), 2);
    const FString Expanded = Text.Replace(TEXT("instances(StepMesh,Items,Count)"), TEXT("instances(StepMesh,Items,Count,per_site=8)"));
    if (TestTrue(TEXT("Expand changed site ranges while retaining an optional counter"), DreamDCSTests::Compile(Expanded, Plan, Error)))
    {
        TestEqual(TEXT("Eight rows per site"), Plan.Outputs[0].RowsPerSite, 8);
        TestEqual(TEXT("Fan-out preserves counter binding"), Plan.Outputs[0].Count, FName(TEXT("Count")));
        TestEqual(TEXT("Publication stride preserves the stored instance format"), Plan.LayoutHash, OriginalLayout);
    }
    const FString WithEvents = Text.Replace(TEXT("output Stones="), TEXT("output Hits=events(Items,Count,limit=4); output Stones="));
    TestTrue(TEXT("Expose bounded readback alongside a renderer"), DreamDCSTests::Compile(WithEvents, Plan, Error));
    TestEqual(TEXT("Optional event readback retains persistent layouts"), Plan.LayoutHash, OriginalLayout);
    TestNotEqual(TEXT("Adding a host event export changes program identity"), Plan.ProgramHash, OriginalHash);
    if (TestEqual(TEXT("One bounded event output"), Plan.EventOutputs.Num(), 1))
    {
        TestEqual(TEXT("Limit is in records"), Plan.EventOutputs[0].Limit, 4);
        TestEqual(TEXT("Original rendering outputs preserved"), Plan.Outputs.Num(), 1);
        TestTrue(TEXT("Dump includes event data, counter and limit"), Plan.Dump().Contains(TEXT("events(Items, Count, limit=4)")));
    }
    TestTrue(TEXT("Same-stride record edit"),
             DreamDCSTests::Compile(Text.Replace(TEXT("uint Tag;"), TEXT("float Age;")), Plan, Error));
    TestNotEqual(TEXT("Different record semantics invalidate layout"), Plan.LayoutHash, OriginalLayout);
    const FString Texture = TEXT(R"DCS(pipeline Field {
        state Grid:texture2d<int>(size=external);
        hlslfun Fill { threads=(8,8,1); write Out:texture2d<int>;
        hlsl=""" /* GroupMemoryBarrierWithGroupSync(); */ Out[Cell]=1; """; }
        on tick { pass FillField {run=Fill; over=elements(Grid); Out=Grid;} }
    })DCS");
    TestTrue(TEXT("Full extent of imported int texture; barrier in comment ignored"),
             DreamDCSTests::Compile(Texture, Plan, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPipelineVolumeInputTest, "DreamComputeShader.Language.VolumeInput",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamPipelineVolumeInputTest::RunTest(const FString &)
{
    const FString Source = TEXT(R"DCS(pipeline Density {
        input Volume : texture3d<float4>(size=external);
        state Result : buffer<float4>(capacity=1);
        hlslfun ReadVolume {
            threads=(1,1,1);
            read Noise : texture3d<float4>;
            write Out : buffer<float4>;
            hlsl=""" Out[0] = Noise.Load(int4(0,0,0,1)); """;
        }
        on tick { pass Sample { run=ReadVolume; over=one; Noise=Volume; Out=Result; } }
    })DCS");
    FDreamPipelinePlan Plan;
    FString Error;
    if (!DreamDCSTests::Compile(Source, Plan, Error))
    {
        AddError(Error);
        return false;
    }
    TestTrue(TEXT("Plan reports the imported volume"), Plan.Dump().Contains(TEXT("input Volume texture3d<float4>")));
    TestFalse(TEXT("Volume state is rejected"), DreamDCSTests::Compile(
        Source.Replace(TEXT("input Volume"), TEXT("state Volume")), Plan, Error));
    TestFalse(TEXT("Volume inputs require an external size"), DreamDCSTests::Compile(
        Source.Replace(TEXT("size=external"), TEXT("size=(4,4)")), Plan, Error));
    TestFalse(TEXT("Volume writes are rejected"), DreamDCSTests::Compile(
        Source.Replace(TEXT("read Noise"), TEXT("write Noise")), Plan, Error));
    TestFalse(TEXT("Volume ports require a 3D binding"), DreamDCSTests::Compile(
        Source.Replace(TEXT("Volume : texture3d"), TEXT("Volume : texture2d")), Plan, Error));
    TestFalse(TEXT("A volume input cannot define the dispatch extent"), DreamDCSTests::Compile(
        Source.Replace(TEXT("over=one"), TEXT("over=elements(Volume)")), Plan, Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPipelineBadProgramTest, "DreamComputeShader.Language.Diagnostics",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamPipelineBadProgramTest::RunTest(const FString &)
{
    const FString Text = DreamDCSTests::Source;
    struct FCase
    {
        const TCHAR *From;
        const TCHAR *To;
        const TCHAR *ErrorFragment;
    };
    const FCase Cases[] = {
        {TEXT("instances(StepMesh,Items,Count)"), TEXT("instances(StepMesh,Items,per_site=100000)"), TEXT("per_site exceeds")},
        {TEXT("instances(StepMesh,Items,Count)"), TEXT("instances(StepMesh,Items,per_site=0)"), TEXT("Integer out of range")},
        {TEXT("threads=(64,1,1)"), TEXT("threads=(64,64,1)"), TEXT("D3D12")},
        {TEXT("Dst=Work; Factor=Scale;"), TEXT("Dst=Samples; Factor=Scale;"), TEXT("read-only")},
        {TEXT("Src=Work; Dst=Items;"), TEXT("Src=Count; Dst=Items;"), TEXT("storage and element type")},
        {TEXT("Src=Samples; Dst=Work; Factor=Scale;"), TEXT("Src=Samples; Dst=Work;"), TEXT("Missing binding")},
        {TEXT("Src=Samples; Dst=Work; Factor=Scale;"), TEXT("Src=Work; Dst=Work; Factor=Scale;"), TEXT("Aliased writes")},
        {TEXT("temp Work"), TEXT("temp Samples"), TEXT("Duplicate name")},
        {TEXT("counter(of=Items)"), TEXT("counter(of=Count)"), TEXT("existing buffer")},
        {TEXT("run=Place"), TEXT("run=Unknown"), TEXT("Unknown hlslfun")},
        {TEXT("Dst[Index] = Src[Index] * Factor;"), TEXT("GroupMemoryBarrierWithGroupSync();"), TEXT("synchronization barrier")},
        {TEXT("float4 Position; uint Tag;"), TEXT("float4 Position; uint Position;"), TEXT("Duplicate name")},
        {TEXT("pass Layout"), TEXT("} on changed(someOtherKey) { pass Layout"), TEXT("before it is produced")},
        {TEXT("capacity=73"), TEXT("capacity=0"), TEXT("Integer out of range")},
        {TEXT("param Scale : float = 2"), TEXT("param Scale : float = 2e+"), TEXT("Exponent requires")},
        {TEXT("param Scale : float = 2"), TEXT("param Scale : uint = -1"), TEXT("fit uint")},
        {TEXT("Dst=Items;"), TEXT("Dst=Items; typo=Scale;"), TEXT("Unknown port")},
        {TEXT("instances(StepMesh,Items,Count)"), TEXT("events(Work,Count,limit=2)"), TEXT("persistent event buffer")},
        {TEXT("instances(StepMesh,Items,Count)"), TEXT("events(Agents,Count,limit=2)"), TEXT("attached to the event buffer")},
        {TEXT("instances(StepMesh,Items,Count)"), TEXT("events(Items,Count,limit=74)"), TEXT("exceeds the event buffer capacity")},
        {TEXT("instances(StepMesh,Items,Count)"), TEXT("events(Items,Count,limit=0)"), TEXT("Integer out of range")},
        {TEXT("instances(StepMesh,Items,Count);"),
         TEXT("instances(StepMesh,Items,Count); output Stones=events(Items,Count,limit=1);"), TEXT("Duplicate name")}};
    FDreamPipelinePlan Plan;
    FString Error;
    TestTrue(TEXT("Set initial valid plan"), DreamDCSTests::Compile(Text, Plan, Error));
    const FString GoodHash = Plan.ProgramHash;
    for (const FCase &C : Cases)
    {
        const FString Bad = Text.Replace(C.From, C.To, ESearchCase::CaseSensitive);
        TestFalse(C.ErrorFragment, DreamDCSTests::Compile(Bad, Plan, Error));
        TestTrue(TEXT("Error explains problem and names source location"),
                 Error.StartsWith(TEXT("test.dcs:")) && Error.Contains(C.ErrorFragment));
        TestEqual(TEXT("Failure is atomic"), Plan.ProgramHash, GoodHash);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamTriangleMeshLanguageTest, "DreamComputeShader.Language.TriangleMesh",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamTriangleMeshLanguageTest::RunTest(const FString&)
{
    const FString Resources = TEXT(R"DCS(pipeline Geometry {
        state P:buffer<float4>(capacity=4);
        state N:buffer<float4>(capacity=4);
        state Faces:buffer<uint>(capacity=6);
        state Valid:counter(of=Faces);
        hlslfun Mark {threads=(1,1,1); write Out:buffer<float4>; hlsl="""Out[Index]=0;""";}
        on tick {pass Update {run=Mark; over=one; Out=P;}}
    )DCS");
    const FString Output = TEXT("output Wall=triangle_mesh(Stone,P,N,Faces,Valid);");
    FDreamPipelinePlan Plan;
    FString Error;
    if (!TestTrue(TEXT("Compile persistent geometry resources"), DreamDCSTests::Compile(Resources + TEXT("}"), Plan, Error))) return false;
    const FString Layout = Plan.LayoutHash;
    const FString Text = Resources + Output + TEXT("}");
    if (!TestTrue(TEXT("Bind GPU indexed triangles to a material"), DreamDCSTests::Compile(Text, Plan, Error))) return false;
    if (!TestEqual(TEXT("One triangle mesh output"), Plan.TriangleMeshOutputs.Num(), 1)) return false;
    TestEqual(TEXT("Adding a mesh output preserves resident storage"), Plan.LayoutHash, Layout);
    TestEqual(TEXT("Material slot binding"), Plan.TriangleMeshOutputs[0].Material, FName(TEXT("Stone")));
    TestTrue(TEXT("Execution plan includes all geometry bindings"),
        Plan.Dump().Contains(TEXT("output Wall = triangle_mesh(Stone, P, N, Faces, Valid)")));
    const FString GoodProgram = Plan.ProgramHash;
    struct FInvalid { const TCHAR* From; const TCHAR* To; const TCHAR* Expected; };
    const FInvalid Invalid[] = {
        {TEXT("state P:"), TEXT("temp P:"), TEXT("persistent buffer<float4>")},
        {TEXT("N:buffer<float4>(capacity=4)"), TEXT("N:buffer<float4>(capacity=3)"), TEXT("equal-capacity")},
        {TEXT("N:buffer<float4>"), TEXT("N:buffer<float3>"), TEXT("buffer<float4>")},
        {TEXT("N,Faces,Valid"), TEXT("N,P,Valid"), TEXT("buffer<uint>")},
        {TEXT("state Faces:"), TEXT("input Faces:"), TEXT("persistent buffer<uint>")},
        {TEXT("counter(of=Faces)"), TEXT("counter(of=P)"), TEXT("attached to the index buffer")},
        {TEXT("state Valid:"), TEXT("temp Valid:"), TEXT("persistent counter")},
        {TEXT("Faces,Valid);"), TEXT("Faces,Missing);"), TEXT("persistent counter")},
    };
    for (const auto& Bad : Invalid)
    {
        TestFalse(Bad.Expected, DreamDCSTests::Compile(Text.Replace(Bad.From, Bad.To), Plan, Error));
        TestTrue(TEXT("Source-located triangle output diagnostic"),
            Error.StartsWith(TEXT("test.dcs:")) && Error.Contains(Bad.Expected));
        TestEqual(TEXT("An invalid edit retains the last valid plan"), Plan.ProgramHash, GoodProgram);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPipelineExternalTest, "DreamComputeShader.Language.ExternalSource",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamPipelineExternalTest::RunTest(const FString &)
{
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), FGuid::NewGuid().ToString());
    IFileManager::Get().MakeDirectory(*Dir, true);
    const FString Hlsl = FPaths::Combine(Dir, TEXT("bounds.hlsl"));
    const FString File = FPaths::Combine(Dir, TEXT("bounds.dcs"));
    const FString Unit =
        TEXT("pipeline B { state B : buffer<uint>(capacity=65); hlslfun Reduce { readwrite Values : buffer<uint>; "
             "source=file(\"bounds.hlsl\"); entry=Compute; } on tick { pass A { run=Reduce; over=elements(B); Values=B; } } }");
    const FString Source = TEXT("RWStructuredBuffer<uint> Values; [numthreads(32,1,1)] void Compute(uint3 "
                                "Id:SV_DispatchThreadID){if(Id.x<65)Values[Id.x]=9;}");
    FString Error;
    FDreamPipelinePlan Out;
    TestTrue(TEXT("Write external source"), FFileHelper::SaveStringToFile(Source, *Hlsl));
    TestTrue(TEXT("Write DSL"), FFileHelper::SaveStringToFile(Unit, *File));
    if (TestTrue(TEXT("Resolve external path"), DreamPipelineLanguage::CompileFile(File, Out, Error)))
    {
        TestEqual(TEXT("Loaded original text"), Out.Kernels[0].Source, Source);
        TestFalse(TEXT("Group size can come from reflection"), Out.Kernels[0].bThreadsSpecified);
        const FString Old = Out.ProgramHash;
        FFileHelper::SaveStringToFile(Source.Replace(TEXT("=9"), TEXT("=7")), *Hlsl);
        TestTrue(TEXT("External edit"), DreamPipelineLanguage::CompileFile(File, Out, Error));
        TestNotEqual(TEXT("External content participates in program hash"), Out.ProgramHash, Old);
    }
    else
        AddError(Error);
    IFileManager::Get().Delete(*Hlsl);
    TestFalse(TEXT("Missing external file"), DreamPipelineLanguage::CompileFile(File, Out, Error));
    TestTrue(TEXT("Missing unit points to importing source"),
             Error.Contains(TEXT("bounds.dcs:1:")) && Error.Contains(TEXT("bounds.hlsl")));
    IFileManager::Get().Delete(*File);
    IFileManager::Get().DeleteDirectory(*Dir);
    return true;
}
#endif
