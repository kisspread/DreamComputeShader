#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && PLATFORM_WINDOWS
#include "DreamPipelineGPU.h"
#include "Scene/DreamTriangleMeshBuffers.h"
#include "Tests/DreamSubmitTrace.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RenderGraphUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamKernelFusionTest,"DreamComputeShader.DCS.GPU.KernelFusion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamKernelFusionTest::RunTest(const FString&)
{
    if (GMaxRHIShaderPlatform!=SP_PCD3D_SM6) return true;
    const FString Text=TEXT(R"DCS(pipeline FusedQuads {
        input Seeds:buffer<uint>(capacity=1);
        state P:buffer<float4>(capacity=4);
        state N:buffer<float4>(capacity=4);
        state I:buffer<uint>(capacity=6);
        state Used:counter(of=I);
        param Tag:uint=0;
        param Lift:float=1;
        param Shift:int=0;
        hlslfun Build {
            threads=(8,1,1); param Key:uint; param Z:float; param DX:int;
            read Seed:buffer<uint>; write Points:buffer<float4>; write Norms:buffer<float4>;
            write Faces:buffer<uint>; write SizeOut:counter;
            hlsl="""
                uint n,s; SizeOut.GetDimensions(n,s);
                Points[Index]=float4(float(DX)+Id.x,float(Key),Z+Seed[0],0.25*Index);
                Norms[Index]=float4(0.01*Key,-1,0,0.5);
                if (Index!=0) return;
                Faces[0]=Key%3; Faces[1]=2; Faces[2]=3; Faces[3]=1; Faces[4]=2; Faces[5]=3;
                SizeOut[0]=n==1 ? (Key%2==0 ? 3 : 100) : 0;
            """;
        }
        hlslfun Resize { threads=(1,1,1); param Key:uint; write Number:counter; hlsl="""Number[0]=Key;"""; }
        on init {pass Change {run=Resize; over=one; Key=Tag; Number=Used;}}
        on tick {pass Make {run=Build; over=elements(P); Seed=Seeds; Points=P; Norms=N; Faces=I;
            SizeOut=Used; Key=Tag; Z=Lift; DX=Shift;}}
        output Shape=triangle_mesh(Stone,P,N,I,Used);
    })DCS");
    FDreamPipelinePlan Plan;
    FDreamPipelineGPU Program;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("Quads.dcomp"),Text,Plan,Error) || !Program.LoadPlan(Plan,Error))
    {AddError(Error);return false;}
    constexpr int32 Count=19;
    TArray<FDreamPipelineGPU> Owners;
    Owners.Reserve(Count);
    for (int32 I=0;I<Count;++I) Owners.Add(Program.CreateInstance());
    auto Read=[&](TArray<uint8>& Bytes)
    {
        ENQUEUE_RENDER_COMMAND(DcsReadQuads)([&Owners,&Bytes](FRHICommandListImmediate& Cmd)
        {
            // Gather only the valid prefixes, including the inline indirect command.
            FRDGBuilder Graph(Cmd);
            constexpr uint32 Stride=48+32+32+12+20;
            auto* Dest=Graph.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(4,Owners.Num()*Stride/4),TEXT("Dcs.Quads"));
            uint32 Offset=0;
            for (auto& Owner:Owners)
            {
                auto M=Owner.GetRenderState()->TriangleBuffers_RenderThread(TEXT("Shape"),4,6);
                if (!M->bPublished) {Graph.Execute();return;}
                auto Copy=[&](const auto& Buffer,uint32 Size,uint32 From=0)
                {
                    AddCopyBufferPass(Graph,Dest,Offset,Graph.RegisterExternalBuffer(Buffer),From,Size);
                    Offset+=Size;
                };
                Copy(M->Positions,48); Copy(M->Tangents,32); Copy(M->UVs,32);
                Copy(M->Indices,12); Copy(M->Arguments,20,M->ArgumentOffset);
            }
            FRHIGPUBufferReadback Result(TEXT("Dcs.QuadsRead"));
            AddEnqueueCopyPass(Graph,&Result,Dest,Offset);
            Graph.Execute();
            Cmd.SubmitAndBlockUntilGPUIdle();
            if (auto* Data=static_cast<const uint8*>(Result.Lock(Offset)))
            {
                Bytes.Append(Data,Offset);
                Result.Unlock();
            }
        });
        FlushRenderingCommands();
        return TestEqual(TEXT("Complete mesh streams"),Bytes.Num(),Count*144);
    };
    auto Work=[](int32 Key)
    {
        FDreamPipelineInvocation Call;
        Call.Trigger=TEXT("tick");
        Call.Scalars.Add(TEXT("Tag"),Key);
        Call.Scalars.Add(TEXT("Lift"),Key+0.25);
        Call.Scalars.Add(TEXT("Shift"),-Key);
        auto& U=Call.Uploads.AddDefaulted_GetRef();
        U.Name=TEXT("Seeds");
        U.Bytes={uint8(Key*3),0,0,0};
        return Call;
    };
    for (int32 I=0;I<Count;++I)
        if (!Owners[I].Execute(Work(I),Error)) {AddError(Error);return false;}
    TArray<uint8> Expected,Actual;
    if (!Read(Expected)) return false;
    TArray<FDreamPipelineCall> Calls;
    for (int32 I=Count-1;I>=0;--I)
    {
        if (!Owners[I].Execute(Work(I+21),Error)) {AddError(Error);return false;}
        Calls.Emplace(Owners[I],Work(I));
    }
    TArray<FRenderQueryRHIRef> Markers;
    ENQUEUE_RENDER_COMMAND(DcsTraceQuads)([&Markers](FRHICommandListImmediate&)
    {
        DreamSubmitTrace::Single=DreamSubmitTrace::Fused=0;
        DreamSubmitTrace::Pack=DreamSubmitTrace::Clamp=0;
        DreamSubmitTrace::Queries=&Markers;
    });
    const bool Good=FDreamPipelineGPU::ExecuteTogether(MoveTemp(Calls),Error);
    ENQUEUE_RENDER_COMMAND(DcsStopQuads)([](FRHICommandListImmediate&){DreamSubmitTrace::Queries=nullptr;});
    FlushRenderingCommands();
    if (!Good) {AddError(Error);return false;}
    if (!Read(Actual)) return false;
    TestTrue(TEXT("All 19 meshes identical after reverse submission"),Expected==Actual);
    if (!FParse::Param(FCommandLine::Get(),TEXT("DcsNoFusion")) &&
        !FParse::Param(FCommandLine::Get(),TEXT("DcsNoMeshFusion")))
    {
        TestTrue(TEXT("Executed fused kernels"),DreamSubmitTrace::Fused>0);
        TestTrue(TEXT("Executed the unpaired tail"),DreamSubmitTrace::Single>0);
        TestTrue(TEXT("Combined inline mesh draws"),DreamSubmitTrace::Pack<Count);
    }
    for (int32 I=0;I<Count;++I)
    {
        uint32 Indices=0;
        FMemory::Memcpy(&Indices,Actual.GetData()+I*144+124,4);
        TestEqual(TEXT("Correct draw command per lane"),Indices,I%2==0 ? 3u : 6u);
    }
    // A count-only update must preserve the already published vertex streams.
    // Drop every triangle, then expose newly visible faces and check the inline command.
    for (int32 Size : {0,6})
    {
        Calls.Reset();
        for (auto& Owner:Owners)
        {
            FDreamPipelineInvocation Resize;
            Resize.Trigger=TEXT("init");
            Resize.Scalars.Add(TEXT("Tag"),Size);
            Calls.Emplace(Owner,MoveTemp(Resize));
        }
        if (!FDreamPipelineGPU::ExecuteTogether(MoveTemp(Calls),Error)) {AddError(Error);return false;}
        Actual.Reset();
        if (!Read(Actual)) return false;
        for (int32 I=0;I<Count;++I)
        {
            uint32 Indices=0;
            FMemory::Memcpy(&Indices,Actual.GetData()+I*144+124,4);
            TestEqual(TEXT("Resize only"),Indices,uint32(Size));
            TestTrue(TEXT("Position, tangent and UV bytes survive resize"),
                FMemory::Memcmp(Actual.GetData()+I*144,Expected.GetData()+I*144,112)==0);
        }
    }
    return true;
}
#endif
