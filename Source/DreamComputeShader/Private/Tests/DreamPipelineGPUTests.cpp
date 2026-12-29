#include "DreamPipelineGPU.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/VolumeTexture.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "RenderingThread.h"
#include "TextureResource.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamProgramInstances,"DreamComputeShader.DCS.GPU.ProgramInstances",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamProgramInstances::RunTest(const FString&)
{
    const FString Source=TEXT(R"DCS(pipeline Parts {
        param Value:uint=0;
        state Result:buffer<uint>(capacity=1);
        hlslfun Emit {threads=(1,1,1); param V:uint; write Out:buffer<uint>; hlsl="""Out[0]=V;""";}
        on build {pass Apply {run=Emit;over=one;V=Value;Out=Result;}}
    })DCS");
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU Template;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("Parts.dcomp"),Source,Plan,Error) || !Template.LoadPlan(Plan,Error))
    {
        AddError(Error);
        return false;
    }
    FDreamPipelineGPU First=Template.CreateInstance(),Second=Template.CreateInstance();
    TestTrue(TEXT("Both reference the same compiled plan"),First.GetPlan()==Second.GetPlan());
    TestTrue(TEXT("Persistent storage is independent"),First.GetRenderState()!=Second.GetRenderState());
    FDreamPipelineInvocation Work;
    Work.Trigger=TEXT("build");
    Work.Scalars.Add(TEXT("Value"),37);
    if (!First.Execute(Work,Error)) {AddError(Error);return false;}
    Work.Scalars[TEXT("Value")]=69;
    if (!Second.Execute(Work,Error)) {AddError(Error);return false;}
    for (const auto* Instance : {&First,&Second})
    {
        TArray<uint8> Bytes;
        if (!Instance->SnapshotSync(TEXT("Result"),Bytes,Error) || Bytes.Num()!=sizeof(uint32)) {AddError(Error);return false;}
        uint32 Value;
        FMemory::Memcpy(&Value,Bytes.GetData(),sizeof(Value));
        TestEqual(TEXT("Sibling dispatch preserves this instance's value"),Value,Instance==&First ? 37u : 69u);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamTogetherTest, "DreamComputeShader.DCS.GPU.ExecuteTogether",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamTogetherTest::RunTest(const FString&)
{
    const FString Source=TEXT(R"DCS(pipeline Joined {
        state Rows:buffer<uint>(capacity=9);
        state Live:counter(of=Rows);
        param Requested:uint=0;
        hlslfun SetCount {threads=(1,1,1); param K:uint; write N:counter; hlsl="""N[0]=K;""";}
        hlslfun Produce {threads=(4,1,1); write D:buffer<uint>; hlsl="""D[Index]=Index+1;""";}
        on tick {pass Size {run=SetCount; over=one; K=Requested; N=Live;}}
        on init {
            pass Resize {run=SetCount; over=one; K=Requested; N=Live;}
            pass Fill {run=Produce; over=elements(Live); D=Rows;}
        }
    })DCS");
    FDreamPipelineGPU A,B;
    FString Error;
    auto Load=[&](FDreamPipelineGPU& Owner,const FString& Text)
    {
        FDreamPipelinePlan Plan;
        return DreamPipelineLanguage::CompileText(TEXT("Joined.dcomp"),Text,Plan,Error) && Owner.LoadPlan(Plan,Error);
    };
    if (!Load(A,Source) || !Load(B,Source.Replace(TEXT("capacity=9"),TEXT("capacity=5"))))
    { AddError(Error);return false; }
    auto Call=[](int32 Size,FName Trigger=TEXT("tick"))
    {
        FDreamPipelineInvocation Work;
        Work.Trigger=Trigger;
        Work.Scalars.Add(TEXT("Requested"),Size);
        return Work;
    };
    auto Check=[&](FDreamPipelineGPU& Owner,uint32 Expected)
    {
        TArray<uint8> Bytes;
        if (!Owner.SnapshotSync(TEXT("Live"),Bytes,Error) || Bytes.Num()!=4) {AddError(Error);return false;}
        uint32 Value;
        FMemory::Memcpy(&Value,Bytes.GetData(),4);
        return TestEqual(TEXT("Isolated and clamped counter"),Value,Expected);
    };
    auto Submit=[&](TArray<FDreamPipelineCall> Jobs)
    {
        if (FDreamPipelineGPU::ExecuteTogether(MoveTemp(Jobs),Error)) return true;
        AddError(Error);return false;
    };
    if (!Submit({}) || !Submit({{A,Call(99)},{B,Call(99)}}) || !Check(A,9) || !Check(B,5)) return false;
    const FString Before=A.DumpLastSubmission();
    TestFalse(TEXT("Invalid tail rejected"),FDreamPipelineGPU::ExecuteTogether(
        {{A,Call(2,TEXT("init"))},{B,Call(-1)}},Error));
    TestTrue(TEXT("Failure identifies participant"),Error.Contains(TEXT("[1]")));
    TestEqual(TEXT("Submission history retained"),A.DumpLastSubmission(),Before);
    auto Alias=A;
    TestFalse(TEXT("Duplicate state rejected"),FDreamPipelineGPU::ExecuteTogether({{A,Call(1)},{Alias,Call(2)}},Error));
    if (!Check(A,9) || !Check(B,5)) return false;

    if (!Submit({{B,Call(0)},{A,Call(3,TEXT("init"))}}) || !Check(A,3) || !Check(B,0)) return false;
    TArray<uint8> Bytes;
    if (!A.SnapshotSync(TEXT("Rows"),Bytes,Error) || Bytes.Num()!=36) {AddError(Error);return false;}
    const uint32 Rows[]={1,2,3,0,0,0,0,0,0};
    TestTrue(TEXT("An indirect consumer sees its own intermediate count"),FMemory::Memcmp(Bytes.GetData(),Rows,sizeof(Rows))==0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamBufferDimensions, "DreamComputeShader.DCS.GPU.LogicalDimensions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamBufferDimensions::RunTest(const FString&)
{
    const FString Source=TEXT(R"DCS(pipeline Bounds {
        input In : buffer<uint4>(capacity=73);
        state Data : buffer<float4>(capacity=10000);
        temp Work : buffer<float>(capacity=17);
        state Count : counter(of=Data);
        state Observed : buffer<uint4>(capacity=1);
        hlslfun Init {threads=(1,1,1); write W:buffer<float>; hlsl="""W[0]=0;""";}
        hlslfun Probe {
            threads=(1,1,1); read A:buffer<uint4>; readwrite B:buffer<float4>; read W:buffer<float>;
            readwrite N:counter; write Out:buffer<uint4>;
            hlsl="""uint4 sizes; uint stride;
                A.GetDimensions(sizes.x,stride); B.GetDimensions(sizes.y,stride);
                W.GetDimensions(sizes.z,stride); N.GetDimensions(sizes.w,stride);
                Out[0]=sizes;""";
        }
        on tick {
            pass Seed {run=Init; over=one; W=Work;}
            pass ReadBounds {run=Probe; over=one; A=In; B=Data; W=Work; N=Count; Out=Observed;}
        }
    })DCS");
    FString Error;
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU GPU;
    FDreamPipelineInvocation Call;
    Call.Trigger=TEXT("tick");
    TArray<uint8> Data;
    if (!DreamPipelineLanguage::CompileText(TEXT("Bounds.dcomp"),Source,Plan,Error) ||
        !GPU.LoadPlan(Plan,Error) || !GPU.Execute(Call,Error) || !GPU.SnapshotSync(TEXT("Observed"),Data,Error))
    { AddError(Error); return false; }
    uint32 Sizes[4];
    if (!TestEqual(TEXT("One result row"),Data.Num(),int32(sizeof(Sizes)))) return false;
    FMemory::Memcpy(Sizes,Data.GetData(),sizeof(Sizes));
    TestEqual(TEXT("Input SRV capacity"),Sizes[0],73u);
    TestEqual(TEXT("Persistent structured UAV capacity"),Sizes[1],10000u);
    TestEqual(TEXT("Transient SRV capacity"),Sizes[2],17u);
    TestEqual(TEXT("A counter has one addressable element"),Sizes[3],1u);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamExternalAssetTextures, "DreamComputeShader.DCS.GPU.ExternalAssetTextures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamExternalAssetTextures::RunTest(const FString&)
{
    const FString Source = TEXT(R"DCS(pipeline Assets {
        input Density : texture3d<float4>(size=external);
        input Weather : texture2d<float4>(size=external);
        state Result : buffer<float4>(capacity=4);
        hlslfun ReadAssets {
            threads=(1,1,1);
            read Volume : texture3d<float4>;
            read Map : texture2d<float4>;
            write Out : buffer<float4>;
            hlsl="""
                Out[0] = Volume.Load(int4(0,0,0,1));
                Out[1] = Volume.SampleLevel(DcsLinearWrap, float3(0.25,0.25,0.25), 0.5);
                Out[2] = Map.SampleLevel(DcsLinearWrap, float2(1.25,0.5), 0);
                uint Width, Height, Depth, Mips;
                Volume.GetDimensions(0, Width, Height, Depth, Mips);
                Out[3] = float4(Width, Height, Depth, Mips);
            """;
        }
        on tick { pass Observe { run=ReadAssets; over=one; Volume=Density; Map=Weather; Out=Result; } }
    })DCS");

    UVolumeTexture* Volume = UVolumeTexture::CreateTransient(4, 4, 4, PF_R8G8B8A8);
    UTexture2D* Weather = UTexture2D::CreateTransient(2, 1, PF_R8G8B8A8);
    if (!TestNotNull(TEXT("Transient volume texture"), Volume) || !TestNotNull(TEXT("Transient 2D texture"), Weather))
        return false;
    Volume->NeverStream = Weather->NeverStream = true;
    Volume->SRGB = Weather->SRGB = false;
    auto& Mips = Volume->GetPlatformData()->Mips;
    Mips.Add(new FTexture2DMipMap(2, 2, 2));
    const uint8 Colors[2][4] = {{0, 0, 0, 255}, {255, 128, 64, 255}};
    for (int32 MipIndex = 0; MipIndex < Mips.Num(); ++MipIndex)
    {
        auto& Mip = Mips[MipIndex];
        const int32 VoxelCount = Mip.SizeX * Mip.SizeY * Mip.SizeZ;
        Mip.BulkData.Lock(LOCK_READ_WRITE);
        uint8* Data = static_cast<uint8*>(Mip.BulkData.Realloc(VoxelCount * sizeof(Colors[0])));
        for (int32 Voxel = 0; Voxel < VoxelCount; ++Voxel)
            FMemory::Memcpy(Data + Voxel * sizeof(Colors[0]), Colors[MipIndex], sizeof(Colors[0]));
        Mip.BulkData.Unlock();
    }
    {
        const uint8 Texels[] = {51, 102, 153, 255, 255, 0, 0, 255};
        auto& BulkData = Weather->GetPlatformData()->Mips[0].BulkData;
        void* Data = BulkData.Lock(LOCK_READ_WRITE);
        FMemory::Memcpy(Data, Texels, sizeof(Texels));
        BulkData.Unlock();
    }
    Volume->UpdateResource();
    Weather->UpdateResource();

    FString Error;
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU GPU;
    if (!DreamPipelineLanguage::CompileText(TEXT("Assets.dcomp"), Source, Plan, Error) || !GPU.LoadPlan(Plan, Error))
    {
        AddError(Error);
        return false;
    }
    FDreamPipelineInvocation Invocation;
    Invocation.Trigger = TEXT("tick");
    Invocation.ExternalInputTextures.Add(TEXT("Weather"), Weather);
    TestFalse(TEXT("Volume input must be bound"), GPU.Execute(Invocation, Error));
    TestTrue(TEXT("Missing binding names the volume"), Error.Contains(TEXT("Density")));
    Invocation.ExternalVolumeTextures.Add(TEXT("Density"), Volume);
    TArray<uint8> Bytes;
    if (!GPU.Execute(Invocation, Error) || !GPU.SnapshotSync(TEXT("Result"), Bytes, Error))
    {
        AddError(Error);
        return false;
    }
    FVector4f Rows[4];
    if (!TestEqual(TEXT("All sampled values are available"), Bytes.Num(), int32(sizeof(Rows))))
        return false;
    FMemory::Memcpy(Rows, Bytes.GetData(), sizeof(Rows));
    TestTrue(TEXT("Volume SRV exposes mip one"), Rows[0].Equals(FVector4f(1, 128.0f / 255, 64.0f / 255, 1), 0.001f));
    TestTrue(TEXT("Trilinear sampler blends adjacent volume mips"), Rows[1].Equals(FVector4f(0.5f, 64.0f / 255, 32.0f / 255, 1), 0.001f));
    TestTrue(TEXT("2D asset SRV uses linear data and wraps"), Rows[2].Equals(FVector4f(0.2f, 0.4f, 0.6f, 1), 0.001f));
    TestTrue(TEXT("Volume dimensions and mip count come from its SRV"), Rows[3] == FVector4f(4, 4, 4, 2));

    Plan.ProgramHash += TEXT("/mismatch");
    auto& Kernel = Plan.Kernels[0];
    Kernel.bExternal = true;
    Kernel.Entry = TEXT("Main");
    Kernel.SourceFile = TEXT("Assets.hlsl");
    Kernel.Source = TEXT(R"HLSL(
        Texture2D<float4> Volume;
        RWStructuredBuffer<float4> Out;
        [numthreads(1,1,1)] void Main() { Out[0] = Volume.Load(int3(0,0,0)); }
    )HLSL");
    TestFalse(TEXT("An external shader must use the declared volume dimension"), GPU.LoadPlan(Plan, Error));
    TestTrue(TEXT("The diagnostic names the expected 3D type"), Error.Contains(TEXT("Texture3D<float4>")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamTextureDispatchExtent, "DreamComputeShader.DCS.GPU.TextureDispatchExtent",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamTextureDispatchExtent::RunTest(const FString&)
{
    const FString Source = TEXT(R"DCS(pipeline TextureExtent {
        input Texture : texture2d<float4>(size=external);
        state Whole : buffer<uint4>(capacity=16);
        state Patch : buffer<uint4>(capacity=16);
        hlslfun ReadExtent {
            threads=(2,2,1);
            read Image : texture2d<float4>;
            write Out : buffer<uint4>;
            hlsl="""
                uint Width, Height;
                Image.GetDimensions(Width, Height);
                Out[Index] = uint4(Width, Height, ActiveCount, Cell.x + Cell.y * Width + 1);
            """;
        }
        on tick {
            pass Full { run=ReadExtent; over=elements(Texture); Image=Texture; Out=Whole; }
            pass Dirty { run=ReadExtent; over=rect(Edit,1); Image=Texture; Out=Patch; }
        }
    })DCS");
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU Template;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("TextureExtent.dcomp"), Source, Plan, Error) || !Template.LoadPlan(Plan, Error))
    {
        AddError(Error);
        return false;
    }

    const auto Check = [&](const FDreamPipelineGPU& GPU, FName Buffer, int32 Last, FUintVector4 Expected, bool bClipped)
    {
        TArray<uint8> Bytes;
        if (!GPU.SnapshotSync(Buffer, Bytes, Error))
        {
            AddError(Error);
            return false;
        }
        FUintVector4 Rows[16];
        if (!TestEqual(TEXT("Read back the dispatch results"), Bytes.Num(), int32(sizeof(Rows))))
            return false;
        FMemory::Memcpy(Rows, Bytes.GetData(), sizeof(Rows));
        TestTrue(TEXT("The last texel matches the SRV extent, work count and row pitch"), Rows[Last] == Expected);
        if (bClipped)
            TestTrue(TEXT("The dirty rectangle leaves the first texel untouched"), Rows[0] == FUintVector4(0,0,0,0));
        return true;
    };

    uint8 SmallPixels[2 * 4] = {};
    uint8 LargePixels[5 * 3 * 4] = {};
    UTexture2D* Small = UTexture2D::CreateTransient(2, 1, PF_R8G8B8A8, NAME_None, SmallPixels);
    UTexture2D* Large = UTexture2D::CreateTransient(5, 3, PF_R8G8B8A8, NAME_None, LargePixels);
    if (!TestNotNull(TEXT("Small asset"), Small) || !TestNotNull(TEXT("Large asset"), Large))
        return false;
    FTextureResource* Bound = Small->GetResource();
    FTextureResource* Replacement = Large->GetResource();
    if (!TestNotNull(TEXT("Bound texture resource"), Bound) || !TestNotNull(TEXT("Replacement texture resource"), Replacement))
        return false;
    FDreamPipelineGPU AssetGPU = Template.CreateInstance();
    FDreamPipelineInvocation Work;
    Work.Trigger = TEXT("tick");
    Work.Rects.Add(TEXT("Edit"), FIntRect(2, 1, 5, 3));
    Work.ExternalInputTextures.Add(TEXT("Texture"), Small);
    // Model a streaming replacement arriving on the render thread before the submission runs.
    ENQUEUE_RENDER_COMMAND(DcsTestReplaceTexture)([Bound, Replacement](FRHICommandListImmediate&)
    {
        Swap(Bound->TextureRHI, Replacement->TextureRHI);
    });
    const bool bAssetSubmitted = AssetGPU.Execute(Work, Error);
    ENQUEUE_RENDER_COMMAND(DcsTestRestoreTexture)([Bound, Replacement](FRHICommandListImmediate&)
    {
        Swap(Bound->TextureRHI, Replacement->TextureRHI);
    });
    if (!bAssetSubmitted)
    {
        AddError(Error);
        return false;
    }
    if (!Check(AssetGPU, TEXT("Whole"), 14, FUintVector4(5,3,15,15), false) ||
        !Check(AssetGPU, TEXT("Patch"), 14, FUintVector4(5,3,12,15), true))
        return false;

    UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
    Target->bCanCreateUAV = false;
    Target->InitCustomFormat(3, 2, PF_A32B32G32R32F, true);
    FDreamPipelineGPU RenderTargetGPU = Template.CreateInstance();
    Work.ExternalInputTextures.Reset();
    Work.ExternalTextures.Add(TEXT("Texture"), Target);
    if (!RenderTargetGPU.Execute(Work, Error))
    {
        AddError(Error);
        return false;
    }
    return Check(RenderTargetGPU, TEXT("Whole"), 5, FUintVector4(3,2,6,6), false) &&
        Check(RenderTargetGPU, TEXT("Patch"), 5, FUintVector4(3,2,4,6), true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamSamplerBinding, "DreamComputeShader.DCS.GPU.SamplerBinding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamSamplerBinding::RunTest(const FString&)
{
    const FString Source = TEXT(R"DCS(pipeline SamplerSlot {
        input Texture : texture2d<float4>(size=external);
        state Result : buffer<float4>(capacity=1);
        hlslfun ReadImage {
            threads=(1,1,1);
            read Image : texture2d<float4>;
            write Out : buffer<float4>;
            hlsl=""" Out[0] = Image.SampleLevel(DcsLinearWrap, float2(0,0), 0); """;
        }
        on tick { pass Sample { run=ReadImage; over=one; Image=Texture; Out=Result; } }
    })DCS");
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU GPU;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("SamplerSlot.dcomp"), Source, Plan, Error))
    {
        AddError(Error);
        return false;
    }
    auto& Kernel = Plan.Kernels[0];
    Kernel.bExternal = true;
    Kernel.Entry = TEXT("Main");
    Kernel.SourceFile = TEXT("SamplerSlot.hlsl");
    const FString External = TEXT(R"HLSL(
        SamplerState DcsLinearWrap : register(s0);
        Texture2D<float4> Image;
        RWStructuredBuffer<float4> Out;
        [numthreads(1,1,1)] void Main() { Out[0] = Image.SampleLevel(DcsLinearWrap, float2(0,0), 0); }
    )HLSL");
    Kernel.Source = External;
    if (!GPU.LoadPlan(Plan, Error))
    {
        AddError(Error);
        return false;
    }
    Plan.ProgramHash += TEXT("/wrong-slot");
    Kernel.Source = External.Replace(TEXT("register(s0)"), TEXT("register(s3)"));
    TestFalse(TEXT("A nonzero sampler slot is rejected"), GPU.LoadPlan(Plan, Error));
    TestTrue(TEXT("Wrong-slot diagnostic identifies s0"), Error.Contains(TEXT("register(s0)")));
    Plan.ProgramHash += TEXT("/comparison");
    Kernel.Source = External.Replace(TEXT("SamplerState"), TEXT("SamplerComparisonState"))
        .Replace(TEXT("SampleLevel"), TEXT("SampleCmpLevelZero"));
    TestFalse(TEXT("A comparison sampler cannot stand in for the regular sampler"), GPU.LoadPlan(Plan, Error));
    TestTrue(TEXT("Wrong-type diagnostic identifies the comparison sampler"), Error.Contains(TEXT("SamplerComparisonState")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamGroupCountDispatch, "DreamComputeShader.DCS.GPU.GroupCount",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FDreamGroupCountDispatch::RunTest(const FString&)
{
    const FString Text=TEXT(R"DCS(pipeline Tiles {
        state Keys:buffer<uint>(capacity=5); state N:counter(of=Keys);
        state Lanes:buffer<uint>(capacity=160); param Wanted:uint=1;
        hlslfun Set {threads=(1,1,1); param V:uint; write Count:counter; hlsl="""Count[0]=V;""";}
        hlslfun Visit {threads=(8,4,1); readwrite Out:buffer<uint>;
            hlsl="""Out[Index]+=1u+GroupId.x*100u+GroupThreadId.y*8u+GroupThreadId.x+GroupLane;""";}
        hlslfun Empty {threads=(1,1,1); write Count:counter; hlsl="""Count[0]=0;""";}
        on tick {
            pass Size {run=Set; over=one; V=Wanted; Count=N;}
            pass First {run=Visit; over=groups(N); Out=Lanes;}
            pass Second {run=Visit; over=groups(N); Out=Lanes;}
            pass EmptyList {run=Empty; over=one; Count=N;}
            pass Gone {run=Visit; over=groups(N); Out=Lanes;}
        }
    })DCS");
    FString Error; FDreamPipelinePlan Plan;
    TestFalse(TEXT("groups() rejects a plain data buffer"),DreamPipelineLanguage::CompileText(TEXT("Tiles.dcomp"),
        Text.Replace(TEXT("groups(N)"),TEXT("groups(Keys)")),Plan,Error));
    if (!TestTrue(TEXT("Compile whole group domains"),DreamPipelineLanguage::CompileText(TEXT("Tiles.dcomp"),Text,Plan,Error))) return false;
    FDreamPipelineGPU GPU;
    if (!GPU.LoadPlan(Plan,Error)) {AddError(Error); return false;}
    TArray<uint32> Expected;Expected.SetNumZeroed(160);
    for (int Wanted : {0,2,99})
    {
        FDreamPipelineInvocation I;I.Trigger=TEXT("tick");I.Scalars.Add(TEXT("Wanted"),Wanted);
        TArray<uint8> Bytes;
        if (!GPU.Execute(I,Error) || !GPU.SnapshotSync(TEXT("Lanes"),Bytes,Error)) {AddError(Error);return false;}
        for (int G=0;G<FMath::Min(Wanted,5);++G) for (int L=0;L<32;++L) Expected[G*32+L]+=2*(1+100*G+2*L);
        if (!TestTrue(TEXT("Each active tile runs every lane twice; zero after counter overwrite runs none"),
            Bytes.Num()==640 && FMemory::Memcmp(Bytes.GetData(),Expected.GetData(),640)==0)) return false;
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamGPUCountDispatch, "DreamComputeShader.DCS.GPU.CountAndState",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter |
                                     EAutomationTestFlags::NonNullRHI)

bool FDreamGPUCountDispatch::RunTest(const FString&)
{
    const FString Text = TEXT(R"DCS(pipeline CountTest {
        record Value { uint X; float Factor; }
        state Values : buffer<Value>(capacity=73);
        state N : counter(of=Values);
        param Limit : uint = 0;
        hlslfun Count {
            threads=(1,1,1); write Number:counter; param Requested:uint;
            hlsl=""" Number[0] = Requested; """;
        }
        hlslfun Increment {
            threads=(64,1,1); readwrite Rows:buffer<Value>;
            hlsl=""" Value v=Rows[Index]; v.X+=1; v.Factor=float(Index); Rows[Index]=v; """;
        }
        on tick {
            pass SetCount {run=Count;over=one;Number=N;Requested=Limit;}
            pass Advance {run=Increment;over=elements(N);Rows=Values;}
        }
    })DCS");
    FString Error;
    FDreamPipelinePlan Plan;
    if (!DreamPipelineLanguage::CompileText(TEXT("CountTest.dcomp"), Text, Plan, Error))
    {
        AddError(Error);
        return false;
    }
    FDreamPipelineGPU GPU;
    if (!GPU.LoadPlan(Plan, Error))
    {
        AddError(Error);
        return false;
    }
    TArray<uint32> Expected;
    Expected.SetNumZeroed(73);
    const int32 Counts[] = {0, 1, 63, 64, 65, 100};
    for (int32 Count : Counts)
    {
        FDreamPipelineInvocation Call;
        Call.Trigger = TEXT("tick");
        Call.Scalars.Add(TEXT("Limit"), Count);
        if (!GPU.Execute(Call, Error))
        {
            AddError(Error);
            return false;
        }
        TArray<uint8> Bytes, CountBytes;
        if (!GPU.SnapshotSync(TEXT("Values"), Bytes, Error) || !GPU.SnapshotSync(TEXT("N"), CountBytes, Error))
        {
            AddError(Error);
            return false;
        }
        if (!TestEqual(TEXT("Structured stride 8"), Bytes.Num(), 73 * 8) ||
            !TestEqual(TEXT("One counter"), CountBytes.Num(), 4))
            return false;
        uint32 ActualCount;
        FMemory::Memcpy(&ActualCount, CountBytes.GetData(), 4);
        const uint32 Clamped = FMath::Min(Count, 73);
        if (!TestEqual(TEXT("GPU count clamped"), ActualCount, Clamped))
            return false;
        for (int32 I = 0; I < 73; ++I)
        {
            if (uint32(I) < Clamped)
                ++Expected[I];
            uint32 Visits;
            float Tag;
            FMemory::Memcpy(&Visits, Bytes.GetData() + I * 8, 4);
            FMemory::Memcpy(&Tag, Bytes.GetData() + I * 8 + 4, 4);
            if (Visits != Expected[I] || Tag != (Visits ? float(I) : 0.f))
            {
                AddError(FString::Printf(TEXT("Count=%d row=%d actual=(%u,%g) expected visits=%u"), Count, I, Visits, Tag,
                                         Expected[I]));
                return false;
            }
        }
    }
    // Recompile group layout against previously populated persistent state.
    FDreamPipelinePlan Retuned;
    if (!DreamPipelineLanguage::CompileText(TEXT("CountTest.dcomp"), Text.Replace(TEXT("(64,1,1)"), TEXT("(32,1,1)")), Retuned,
                                            Error) ||
        !GPU.LoadPlan(Retuned, Error))
    {
        AddError(Error);
        return false;
    }
    FDreamPipelineInvocation Call;
    Call.Trigger = TEXT("tick");
    Call.Scalars.Add(TEXT("Limit"), 1);
    if (!GPU.Execute(Call, Error))
    {
        AddError(Error);
        return false;
    }
    TArray<uint8> Bytes;
    if (!GPU.SnapshotSync(TEXT("Values"), Bytes, Error))
    {
        AddError(Error);
        return false;
    }
    uint32 Visits;
    FMemory::Memcpy(&Visits, Bytes.GetData(), 4);
    TestEqual(TEXT("32-thread variant retains state"), Visits, Expected[0] + 1);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamGPURawEntry, "DreamComputeShader.DCS.GPU.RawAndRollback",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter |
                                     EAutomationTestFlags::NonNullRHI)

bool FDreamGPURawEntry::RunTest(const FString&)
{
    const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), FGuid::NewGuid().ToString());
    const FString External = FPaths::Combine(Dir, TEXT("Reduce.hlsl"));
    IFileManager::Get().MakeDirectory(*Dir, true);
    ON_SCOPE_EXIT
    {
        IFileManager::Get().Delete(*External);
        IFileManager::Get().DeleteDirectory(*Dir);
    };
    const FString Hlsl = TEXT(R"DCS(
cbuffer DreamGlobals { uint4 Origin; uint4 Extent; }
RWStructuredBuffer<uint> Sums;
groupshared uint Valid[64];
[numthreads(64,1,1)]
void Reduce(uint3 id : SV_DispatchThreadID, uint3 g : SV_GroupID, uint lane : SV_GroupIndex)
{
    Valid[lane] = id.x < Extent.x ? 1 : 0;
    GroupMemoryBarrierWithGroupSync();
    if (lane == 0)
    {
        uint sum=0;
        for (uint i=0;i<64;i++) sum+=Valid[i];
        Sums[g.x]+=sum;
    }
})DCS");
    if (!TestTrue(TEXT("Write external shader"), FFileHelper::SaveStringToFile(Hlsl, *External)))
        return false;
    const FString Dcs = TEXT(R"DCS(pipeline RawCount {
        state Results : buffer<uint>(capacity=2);
        hlslfun Reduce {readwrite Sums:buffer<uint>; source=file("Reduce.hlsl"); entry=Reduce;}
        on tick {pass A {run=Reduce; over=fixed(65,1,1); Sums=Results;}}
    })DCS");
    FString Error;
    FDreamPipelineGPU GPU;
    const FString Path = FPaths::Combine(Dir, TEXT("RawCount.dcomp"));
    auto Load = [&](const FString& Text, bool Reset = false)
    {
        FDreamPipelinePlan Plan;
        return DreamPipelineLanguage::CompileText(Path, Text, Plan, Error) && GPU.LoadPlan(Plan, Error, Reset);
    };
    if (!Load(Dcs))
    {
        AddError(Error);
        return false;
    }
    FDreamPipelineInvocation Tick;
    Tick.Trigger = TEXT("tick");
    if (!GPU.ExecuteBatch({Tick, Tick}, Error))
    {
        AddError(Error);
        return false;
    }
    auto CheckValues = [&](uint32 A, uint32 B)
    {
        TArray<uint8> Raw;
        if (!GPU.SnapshotSync(TEXT("Results"), Raw, Error) || Raw.Num() < 8)
        {
            AddError(Error);
            return false;
        }
        uint32 Result[2];
        FMemory::Memcpy(&Result, Raw.GetData(), 8);
        return TestEqual(TEXT("First all-lanes reduction"), Result[0], A) &&
               TestEqual(TEXT("Partial tail reduction"), Result[1], B);
    };
    if (!CheckValues(128, 2))
        return false;
    if (!TestFalse(TEXT("Mismatched compiled raw threads reject replacement"),
                   Load(Dcs.Replace(TEXT("readwrite Sums"), TEXT("threads=(8,1,1); readwrite Sums")))))
        return false;
    if (!GPU.Execute(Tick, Error) || !CheckValues(192, 3))
        return false;
    FString Bigger = Dcs.Replace(TEXT("capacity=2"), TEXT("capacity=3"));
    if (!TestFalse(TEXT("Explicit reset required for incompatible persistent state"), Load(Bigger)))
        return false;
    if (!Load(Bigger, true) || !GPU.Execute(Tick, Error))
    {
        AddError(Error);
        return false;
    }
    return CheckValues(64, 1);
}
namespace DreamEventQA
{
struct FReceived
{
    double Deadline = FPlatformTime::Seconds() + 10.0;
    TArray<FDreamPipelineEvents> Packets;
};
using FRun = TSharedPtr<FReceived>;
} // namespace DreamEventQA
DEFINE_LATENT_AUTOMATION_COMMAND_TWO_PARAMETER(FDreamWaitForEvents, FAutomationTestBase*, Test, DreamEventQA::FRun, Run);
bool FDreamWaitForEvents::Update()
{
    if (Run->Packets.Num() < 3 && FPlatformTime::Seconds() < Run->Deadline)
        return false;
    if (!Test->TestEqual(TEXT("Ordered callbacks after graph owner goes out of scope"), Run->Packets.Num(), 3))
        return true;
    const int32 ExpectedCount[] = {0, 2, 3};
    const uint32 Available[] = {0, 2, 8};
    const uint32 Tags[] = {10, 20, 130};
    for (int32 I = 0; I < 3; ++I)
    {
        const auto& E = Run->Packets[I];
        Test->TestTrue(TEXT("Output identity and completion"), E.Name == TEXT("Hits") && E.Error.IsEmpty());
        Test->TestEqual(TEXT("Clamped available rows"), E.AvailableCount, Available[I]);
        Test->TestEqual(TEXT("Exact compacted count"), E.Count, ExpectedCount[I]);
        Test->TestEqual(TEXT("Record has two uint fields"), E.Stride, 8);
        if (!Test->TestEqual(TEXT("Bounded bytes delivered to CPU"), E.Bytes.Num(), ExpectedCount[I] * 8))
            continue;
        for (int32 K = 0; K < E.Count; ++K)
        {
            uint32 Data[2];
            FMemory::Memcpy(Data, E.Bytes.GetData() + K * 8, sizeof(Data));
            Test->TestEqual(TEXT("Snapshot from its own invocation"), Data[0], Tags[I] + K);
            Test->TestEqual(TEXT("Second field"), Data[1], uint32(K * 4));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamGPUEventSnapshot, "DreamComputeShader.DCS.GPU.AsyncEvents",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter |
                                     EAutomationTestFlags::NonNullRHI)

bool FDreamGPUEventSnapshot::RunTest(const FString&)
{
    FString Source = TEXT(R"DCS(pipeline EventQA {
        state Data : buffer<uint2>(capacity=8);
        state OtherData : buffer<uint>(capacity=2);
        state OtherCount : counter(of=OtherData);
        state N : counter(of=Data);
        param Requested:uint=0; param Tag:uint=0;
        hlslfun Size {threads=(1,1,1); param C:uint; write Num:counter; hlsl="""Num[0]=C;""";}
        hlslfun Publish {threads=(4,1,1); param T:uint; write Dst:buffer<uint2>; hlsl="""Dst[Index]=uint2(T+Index,Index*4);""";}
        on tick {
            pass SetN {run=Size; over=one; C=Requested; Num=N;}
            pass Fill {run=Publish; over=elements(N); T=Tag; Dst=Data;}
        }
        output Hits = events(Data,N,limit=3);
    })DCS");
    FDreamPipelineGPU GPU;
    FString Error;
    auto Load = [&](const FString& Text)
    {
        FDreamPipelinePlan Plan;
        return DreamPipelineLanguage::CompileText(TEXT("Events.dcomp"), Text, Plan, Error) && GPU.LoadPlan(Plan, Error);
    };
    if (!Load(Source))
    {
        AddError(Error);
        return false;
    }
    auto Run = MakeShared<DreamEventQA::FReceived>();
    auto Invoke = [&](int32 Count, int32 Tag)
    {
        FDreamPipelineInvocation I;
        I.Trigger = TEXT("tick");
        I.Scalars.Add(TEXT("Requested"), Count);
        I.Scalars.Add(TEXT("Tag"), Tag);
        I.Events.Add(TEXT("Hits"),
                     [Run](FDreamPipelineEvents&& Events)
                     {
                         check(IsInGameThread());
                         Run->Packets.Add(MoveTemp(Events));
                     });
        return I;
    };
    if (!GPU.ExecuteBatch({Invoke(0, 10), Invoke(2, 20)}, Error))
    {
        AddError(Error);
        return false;
    }
    // Keep the old program alive on another instance. Both owners go away
    // before delivery, and each event stream must still preserve its ordering.
    auto Peer = GPU.CreateInstance();
    const auto Original = Run;
    auto Last = Invoke(70,30);
    Run = MakeShared<DreamEventQA::FReceived>();
    if (!Peer.ExecuteBatch({Invoke(0,10), Invoke(2,20)}, Error) ||
        !Load(Source.Replace(TEXT("T+Index"), TEXT("100+T+Index"))) ||
        !FDreamPipelineGPU::ExecuteTogether({{GPU, MoveTemp(Last)}, {Peer, Invoke(70,130)}}, Error))
    {
        AddError(Error);
        return false;
    }
    TestEqual(TEXT("Returning from dispatch leaves callbacks pending"), Original->Packets.Num()+Run->Packets.Num(), 0);
    ADD_LATENT_AUTOMATION_COMMAND(FDreamWaitForEvents(this, Original));
    ADD_LATENT_AUTOMATION_COMMAND(FDreamWaitForEvents(this, Run));
    return true;
}
#endif
