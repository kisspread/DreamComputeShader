#include "DreamPipelineGPU.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/TextureRenderTarget2DArray.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamHalfTextureStorage, "DreamComputeShader.DCS.GPU.HalfTextureStorage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamHalfTextureStorage::RunTest(const FString&)
{
    // The inputs are exact binary32 values a quarter of a binary16 ULP above
    // the expected results. A float texture accidentally used for any port
    // will preserve that fraction, which the float readback exposes.
    const FString Source = TEXT(R"DCS(pipeline HalfStorage {
        state Scalar : texture2d<half>(size=(1,1));
        temp Pair : texture2d<half2>(size=(1,1));
        state Color : texture2d<half4>(size=(1,1));
        state Results : buffer<float4>(capacity=2);
        hlslfun Fill {
            threads=(1,1,1);
            write S : texture2d<half>;
            write P : texture2d<half2>;
            write C : texture2d<half4>;
            hlsl="""
                S[Cell] = 1.000244140625;
                P[Cell] = float2(-2.00048828125, 2048.25);
                C[Cell] = float4(1.000244140625, -2.00048828125, 2048.25, 0.25006103515625);
            """;
        }
        hlslfun Probe {
            threads=(1,1,1);
            read S : texture2d<half>;
            read P : texture2d<half2>;
            read C : texture2d<half4>;
            write Out : buffer<float4>;
            hlsl="""
                Out[0] = float4(S[Cell], P[Cell], 1.000244140625);
                Out[1] = C[Cell];
            """;
        }
        on tick {
            pass Store {run=Fill; over=one; S=Scalar; P=Pair; C=Color;}
            pass Observe {run=Probe; over=one; S=Scalar; P=Pair; C=Color; Out=Results;}
        }
    })DCS");
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU GPU;
    FDreamPipelineInvocation Tick;
    Tick.Trigger = TEXT("tick");
    FString Error;
    TArray<uint8> Bytes;
    if (!DreamPipelineLanguage::CompileText(TEXT("HalfStorage.dcomp"), Source, Plan, Error) ||
        !GPU.LoadPlan(Plan, Error) || !GPU.Execute(Tick, Error) || !GPU.SnapshotSync(TEXT("Results"), Bytes, Error))
    {
        AddError(Error);
        return false;
    }
    FVector4f Rows[2];
    if (!TestEqual(TEXT("Float readback stride"), Bytes.Num(), int32(sizeof(Rows))))
        return false;
    FMemory::Memcpy(Rows, Bytes.GetData(), sizeof(Rows));
    TestTrue(TEXT("R16F and RG16F round, float buffer retains full precision"),
             Rows[0] == FVector4f(1, -2, 2048, 1.000244140625f));
    TestTrue(TEXT("All four RGBA16F channels round"), Rows[1] == FVector4f(1, -2, 2048, 0.25f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamTextureArrayHistory, "DreamComputeShader.DCS.GPU.TextureArrayHistory",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamTextureArrayHistory::RunTest(const FString&)
{
    // All three logical dimensions end in partial thread groups. Each layer
    // stores its own coordinates, and only the selected layer advances.
    const FString Source = TEXT(R"DCS(pipeline LayerHistory {
        param Layer : uint=0;
        state History : texture2darray<half4>(size=(5,3,3));
        temp Work : texture2darray<float4>(size=(5,3,3));
        state Results : buffer<float4>(capacity=45);
        hlslfun Seed {
            threads=(4,2,2);
            write Dst : texture2darray<half4>;
            hlsl="""Dst[Id] = float4(Id.x, Id.y, Id.z, 1.000244140625);""";
        }
        hlslfun Advance {
            threads=(4,2,2);
            read Src : texture2darray<half4>;
            write Dst : texture2darray<float4>;
            param Selected : uint;
            hlsl="""
                float4 v = Src.Load(int4(Id, 0));
                if (Id.z == Selected) v.w += 1.0;
                Dst[Id] = v;
            """;
        }
        hlslfun Publish {
            threads=(4,2,2);
            read Src : texture2darray<float4>;
            write Dst : texture2darray<half4>;
            hlsl="""Dst[Id] = Src[Id];""";
        }
        hlslfun Inspect {
            threads=(4,2,2);
            read Src : texture2darray<half4>;
            write Out : buffer<float4>;
            hlsl="""
                uint w, h, layers;
                Src.GetDimensions(w, h, layers);
                if (w == 5 && h == 3 && layers == 3 && ActiveCount == 45)
                    Out[Index] = Src[Id];
            """;
        }
        on init { pass Initialize {run=Seed; over=elements(History); Dst=History;} }
        on tick {
            pass Evolve {run=Advance; over=elements(History); Src=History; Dst=Work; Selected=Layer;}
            pass Commit {run=Publish; over=elements(Work); Src=Work; Dst=History;}
        }
        on inspect { pass Observe {run=Inspect; over=elements(History); Src=History; Out=Results;} }
    })DCS");

    FDreamPipelinePlan Plan;
    FDreamPipelineGPU GPU;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("LayerHistory.dcomp"), Source, Plan, Error) || !GPU.LoadPlan(Plan, Error))
    {
        AddError(Error);
        return false;
    }

    const auto ArrayTarget = [](int32 Width, int32 Layers, EPixelFormat Format, bool bUAV)
    {
        auto* Image = NewObject<UTextureRenderTarget2DArray>(GetTransientPackage());
        Image->ClearColor = FLinearColor::Transparent;
        Image->bSupportsUAV = bUAV;
        Image->bTargetArraySlicesIndependently = true;
        Image->Init(Width, 3, Layers, Format);
        Image->UpdateResourceImmediate(true);
        return Image;
    };
    FDreamPipelineInvocation Init;
    Init.Trigger = TEXT("init");
    const auto Reject = [&](const TCHAR* Why, UTextureRenderTarget2DArray* Bad)
    {
        Init.ExternalTextureArrays.Add(TEXT("History"), Bad);
        TestFalse(Why, GPU.Execute(Init, Error));
        TestTrue(TEXT("Mismatch names the supplied resource"), Error.Contains(TEXT("History")));
    };
    Reject(TEXT("Mismatched layer count"), ArrayTarget(5, 2, PF_FloatRGBA, true));
    Reject(TEXT("Mismatched width"), ArrayTarget(4, 3, PF_FloatRGBA, true));
    Reject(TEXT("Mismatched format"), ArrayTarget(5, 3, PF_A32B32G32R32F, true));
    Reject(TEXT("Writable array requires a UAV"), ArrayTarget(5, 3, PF_FloatRGBA, false));

    for (bool bExternal : {false, true})
    {
        Init.ExternalTextureArrays.Reset();
        if (bExternal)
            Init.ExternalTextureArrays.Add(TEXT("History"), ArrayTarget(5, 3, PF_FloatRGBA, true));
        FDreamPipelineGPU Writer = GPU.CreateInstance();
        FDreamPipelineInvocation Tick = Init;
        Tick.Trigger = TEXT("tick");
        Tick.Scalars.Add(TEXT("Layer"), 2);
        FDreamPipelineInvocation Other = Tick;
        Other.Scalars[TEXT("Layer")] = 0;
        if (!Writer.Execute(Init, Error) || !Writer.ExecuteBatch({Tick, Other, Tick}, Error))
        {
            AddError(Error);
            return false;
        }
        TestTrue(TEXT("Array dispatch covers every layer"),
                 Writer.DumpLastSubmission().Contains(TEXT("extent=(5,3,3) groups=(2,2,2)")));

        // A fresh reader can see the writer's work only through the supplied
        // external render target. An internal allocation stays with its writer.
        FDreamPipelineGPU FreshReader = GPU.CreateInstance();
        FDreamPipelineGPU& Reader = bExternal ? FreshReader : Writer;
        FDreamPipelineInvocation Inspect = Init;
        Inspect.Trigger = TEXT("inspect");
        TArray<uint8> Bytes;
        if (!Reader.Execute(Inspect, Error) || !Reader.SnapshotSync(TEXT("Results"), Bytes, Error))
        {
            AddError(Error);
            return false;
        }
        FVector4f Rows[45];
        if (!TestEqual(TEXT("Every array texel has a result"), Bytes.Num(), int32(sizeof(Rows))))
            return false;
        FMemory::Memcpy(Rows, Bytes.GetData(), sizeof(Rows));
        const float Expected[] = {2, 1, 3};
        for (int32 i = 0; i < int32(UE_ARRAY_COUNT(Rows)); ++i)
        {
            const int32 Z = i / 15;
            const FVector4f Value(i % 5, (i / 5) % 3, Z, Expected[Z]);
            if (!TestTrue(FString::Printf(TEXT("%s array texel %d: expected %s, got %s"),
                bExternal ? TEXT("External") : TEXT("Internal"), i, *Value.ToString(), *Rows[i].ToString()), Rows[i] == Value))
                return false;
        }
    }
    return true;
}
#endif
