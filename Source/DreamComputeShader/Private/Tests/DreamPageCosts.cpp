#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && PLATFORM_WINDOWS
#include "DreamPipelineGPU.h"
#include "Scene/DreamSceneHistory.h"
#include "Scene/DreamTriangleMeshBuffers.h"
#include "Tests/DreamCostUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPageCosts, "DreamComputeShader.Pages.Scale",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamPageCosts::RunTest(const FString&)
{
    if (!IsRHID3D12() || !GSupportsTimestampRenderQueries) return true;
    // 8192 vertices exactly fill a tangent page. Every pipeline needs a fallback draw slot.
    const FString Text=TEXT(R"DCS(pipeline PageCost {
        state Rows:buffer<DreamInstance>(capacity=128);
        state Live:counter(of=Rows);
        state Points:buffer<float4>(capacity=8192);
        state Normals:buffer<float4>(capacity=8192);
        state Indices:buffer<uint>(capacity=12);
        state Used:counter(of=Indices);
        param Tag:uint=0;
        hlslfun SetCounts {
            threads=(1,1,1); param Key:uint; write N:counter; write M:counter;
            hlsl="""N[0]=Key%129; M[0]=3*(Key%5);""";
        }
        on tick {pass Counts {run=SetCounts; over=one; Key=Tag; N=Live; M=Used;}}
        output Crowd=instances(Agent,Rows,Live);
        output Wall=triangle_mesh(Stone,Points,Normals,Indices,Used);
    })DCS");
    FDreamPipelineGPU Program;
    FDreamPipelinePlan Plan;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("PageCost.dcomp"),Text,Plan,Error) || !Program.LoadPlan(Plan,Error))
    { AddError(Error); return false; }
    const auto Out=Plan.TriangleMeshOutputs[0];
    // Keep the instances alive together, including their production storage and publication state.
    TArray<FDreamPipelineGPU> Pipelines;
    TArray<TSharedPtr<FDreamPipelineRenderState,ESPMode::ThreadSafe>> States;
    TArray<TSharedRef<FDreamSceneOutputHistory,ESPMode::ThreadSafe>> Outputs;
    FDreamPipelineInvocation Tick;
    Tick.Trigger=TEXT("tick");
    auto Submit=[&](int32 Index)
    {
        Tick.Scalars.Add(TEXT("Tag"),Index);
        return Pipelines[Index].Execute(Tick,Error);
    };
    for (int32 Count : {128,1024})
    {
        while (Pipelines.Num()<Count)
        {
            const int32 Index=Pipelines.Add(Program.CreateInstance());
            auto State=Pipelines[Index].GetRenderState();
            States.Add(State);
            Outputs.Add(State->AcquireHistory_GameThread());
            if (!Submit(Index)) { AddError(Error);return false; }
        }
        FlushRenderingCommands();
        // The full graph queue interval includes any gaps while the host feeds
        // independent submissions. Prime the same counters in both builds.
        TArray<double> Queue;
        for (int32 Sample=-3;Sample<15;++Sample)
        {
            FRenderQueryRHIRef Begin;
            ENQUEUE_RENDER_COMMAND(DcsStartPages)([&Begin](FRHICommandListImmediate& Cmd)
            {
                Begin=RHICreateRenderQuery(RQT_AbsoluteTime);
                Cmd.EndRenderQuery(Begin);
            });
            bool Good=true;
            for (int32 N=0;N<Count;++N) if (!Submit(N)) {Good=false;break;}
            ENQUEUE_RENDER_COMMAND(DcsStopPages)([&Begin,&Queue,Sample](FRHICommandListImmediate& Cmd)
            {
                auto End=RHICreateRenderQuery(RQT_AbsoluteTime);
                Cmd.EndRenderQuery(End);
                Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                uint64 A=0,B=0;
                if (RHIGetRenderQueryResult(Begin,A,true) && RHIGetRenderQueryResult(End,B,true) && B>A && Sample>=0)
                    Queue.Add(double(B-A));
            });
            FlushRenderingCommands();
            if (!Good) {AddError(Error);return false;}
        }
        if (!TestEqual(TEXT("Queue timestamp samples"),Queue.Num(),15)) return false;
        Queue.Sort();
        AddInfo(FString::Printf(TEXT("DCS_PAGES n=%d tick_queue us p10=%.0f median=%.0f p90=%.0f"),
            Count,Queue[1],Queue[7],Queue[13]));
        DreamCost::FFootprint Counters,History,Arguments,Total;
        const bool bCompare=FParse::Param(FCommandLine::Get(),TEXT("DcsPagePair"));
        TArray<double> Times[4];
        TArray<uint32> Captured;
        ENQUEUE_RENDER_COMMAND(DcsPageScale)([&States,&Outputs,Count,Out,bCompare,&Counters,&History,&Arguments,&Total,&Times,&Captured]
            (FRHICommandListImmediate& Cmd)
        {
            TArray<TSharedPtr<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe>> Meshes;
            for (auto& State:States)
                Meshes.Add(State->TriangleBuffers_RenderThread(Out.Name,8192,12));
            // Optional in-process control. Keep the same geometry and shaders,
            // but give each state a private counter buffer, history and draw page.
            TArray<TRefCountPtr<FRDGPooledBuffer>> PrivateCounts;
            TArray<TSharedPtr<FDreamSceneOutputHistory,ESPMode::ThreadSafe>> PrivateHistory;
            TArray<TSharedPtr<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe>> PrivateMeshes;
            if (bCompare)
            {
                FRDGBuilder Init(Cmd);
                for (int32 N=0;N<Count;++N)
                {
                    auto Counts=AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(4,2),
                        TEXT("Dcs.ControlCounters"),ERDGPooledBufferAlignment::None);
                    auto* Src=Init.RegisterExternalBuffer(States[N]->FindPooled_RenderThread(TEXT("Live")));
                    AddCopyBufferPass(Init,Init.RegisterExternalBuffer(Counts),0,Src,
                        States[N]->GetBufferOffset_RenderThread(TEXT("Live")),8);
                    PrivateCounts.Add(Counts);
                    auto H=MakeShared<FDreamSceneOutputHistory,ESPMode::ThreadSafe>();
                    H->Page=MakeShared<FDreamSceneHistoryPage,ESPMode::ThreadSafe>();
                    PrivateHistory.Add(H);
                    auto M=MakeShared<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe>();
                    M->Positions=Meshes[N]->Positions; M->Tangents=Meshes[N]->Tangents;
                    M->UVs=Meshes[N]->UVs; M->Indices=Meshes[N]->Indices;
                    M->VertexCapacity=8192; M->IndexCapacity=12;
                    M->Page=MakeShared<FDreamDrawPage,ESPMode::ThreadSafe>();
                    M->Page->Buffer=AllocatePooledBuffer(FRDGBufferDesc::CreateIndirectDesc(16384u),TEXT("Dcs.ControlDraw"));
                    M->Arguments=M->Page->Buffer;
                    PrivateMeshes.Add(M);
                }
                Init.Execute();
            }
            Cmd.SubmitAndBlockUntilGPUIdle();
            for (int32 Sample=-3;Sample<15;++Sample) for (int32 Phase=0;Phase<2;++Phase)
            for (int32 Side=0;Side<(bCompare?2:1);++Side)
            {
                const int32 Mode=(Sample+Phase)&1;
                const bool bPrivate=bCompare && ((Sample+Side)&1);
                auto Begin=RHICreateRenderQuery(RQT_AbsoluteTime);
                auto End=RHICreateRenderQuery(RQT_AbsoluteTime);
                FRDGBuilder Graph(Cmd);
                DreamCost::Stamp(Graph,Begin);
                for (int32 N=0;N<Count;++N)
                {
                    auto& S=*States[N];
                    auto Register=[&](FName Name){return Graph.RegisterExternalBuffer(S.FindPooled_RenderThread(Name));};
                    const FName Name=Mode==0 ? FName(TEXT("Live")) : Out.IndexCount;
                    auto* Data=bPrivate ? Graph.RegisterExternalBuffer(PrivateCounts[N]) : Register(Name);
                    const uint32 Offset=bPrivate ? uint32(Mode*4) : S.GetBufferOffset_RenderThread(Name);
                    if (Mode==0)
                    {
                        auto* Live=Graph.CreateSRV(FRDGBufferSRVDesc(Data,Offset,1));
                        auto* H=bPrivate ? PrivateHistory[N].Get() : &Outputs[N].Get();
                        H->Prepare(Graph,Live,128,128,0,128,false);
                    }
                    else (bPrivate ? PrivateMeshes : Meshes)[N]->Publish(Graph,Out,Register(Out.Positions),
                        Register(Out.Normals),Register(Out.Indices),Data,Offset);
                }
                DreamCost::Stamp(Graph,End);
                Graph.Execute();
                Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                uint64 A=0,B=0;
                if (RHIGetRenderQueryResult(Begin,A,true) && RHIGetRenderQueryResult(End,B,true) && B>A && Sample>=0)
                    Times[Mode+(bPrivate?2:0)].Add(double(B-A));
            }
            // Collect one live count and one draw count per pipeline after timing.
            FRDGBuilder Graph(Cmd);
            auto* Result=Graph.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(4,Count*2),TEXT("Dcs.PageResults"));
            for (int32 N=0;N<Count;++N)
            {
                auto& S=*States[N];
                auto& M=*Meshes[N];
                for (FName Name:{FName(TEXT("Rows")),Out.Positions,Out.Normals,Out.Indices,Out.IndexCount,FName(TEXT("Live"))})
                    Total.Record(S.FindBuffer_RenderThread(Name));
                for (auto* Buffer:{M.Positions->GetRHI(),M.Tangents->GetRHI(),M.UVs->GetRHI(),M.Indices->GetRHI(),
                    M.Arguments->GetRHI(),Outputs[N]->Page->Buffer->GetRHI()}) Total.Record(Buffer);
                Counters.Record(S.FindBuffer_RenderThread(TEXT("Live")));
                Counters.Record(S.FindBuffer_RenderThread(Out.IndexCount));
                History.Record(Outputs[N]->Page->Buffer->GetRHI());
                Arguments.Record(M.Arguments->GetRHI());
                AddCopyBufferPass(Graph,Result,N*8,Outputs[N]->Register(Graph),Outputs[N]->Base*4,4);
                auto* Args=Graph.RegisterExternalBuffer(M.Arguments);
                AddCopyBufferPass(Graph,Result,N*8+4,Args,M.ArgumentOffset,4);
                Graph.SetBufferAccessFinal(Args,M.ArgumentAccess());
            }
            FRHIGPUBufferReadback Readback(TEXT("Dcs.PageValidation"));
            AddEnqueueCopyPass(Graph,&Readback,Result,Count*8);
            Graph.Execute();
            Cmd.SubmitAndBlockUntilGPUIdle();
            if (const auto* Values=static_cast<const uint32*>(Readback.Lock(Count*8)))
            {
                Captured.Append(Values,Count*2);
                Readback.Unlock();
            }
        });
        FlushRenderingCommands();
        if (!TestEqual(TEXT("Readback"),Captured.Num(),2*Count)) return false;
        for (int32 N=0;N<Count;++N)
            if (Captured[2*N]!=uint32(N%129) || Captured[2*N+1]!=uint32(3*(N%5)))
            { AddError(FString::Printf(TEXT("Pipeline %d read %u/%u"),N,Captured[2*N],Captured[2*N+1]));return false; }
        TestTrue(TEXT("Counters shared across instances"), Counters.Sizes.Num() < Count);
        TestTrue(TEXT("History shared across instances"), History.Sizes.Num() < Count);
        TestTrue(TEXT("Fallback draws shared across instances"), Arguments.Sizes.Num() < Count);
        AddInfo(FString::Printf(TEXT("DCS_PAGES n=%d bytes counters=%llu history=%llu draw=%llu total=%llu resources=%d"),
            Count,Counters.Bytes(),History.Bytes(),Arguments.Bytes(),Total.Bytes(),Total.Sizes.Num()));
        for (int32 Mode=0;Mode<(bCompare?4:2);++Mode)
        {
            auto& Values=Times[Mode];
            if (!TestEqual(TEXT("GPU samples"),Values.Num(),15)) return false;
            Values.Sort();
            AddInfo(FString::Printf(TEXT("DCS_PAGES n=%d %s us p10=%.0f median=%.0f p90=%.0f"),
                Count,Mode==0 ? TEXT("prepare") : Mode==1 ? TEXT("publish") :
                    Mode==2 ? TEXT("private_prepare") : TEXT("private_publish"),Values[1],Values[7],Values[13]));
        }
    }
    return true;
}
// Single-counter programs used to take the stand-alone allocation path. Release a
// middle instance with work queued, reuse its range and check both neighbours.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPageReuse, "DreamComputeShader.DCS.GPU.PageReuse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamPageReuse::RunTest(const FString&)
{
    if (!IsRHID3D12()) return true;
    const FString Text=TEXT(R"DCS(pipeline Recycle {
        state Values:buffer<uint>(capacity=128);
        state N:counter(of=Values);
        param StepSize:uint=1;
        hlslfun Advance {threads=(1,1,1); param Step:uint; readwrite Count:counter;
            hlsl="""InterlockedAdd(Count[0],Step);""";}
        on tick {pass Increment {run=Advance; over=one; Step=StepSize; Count=N;}}
    })DCS");
    FDreamPipelineGPU Program;
    FDreamPipelinePlan Plan;
    FString Error;
    if (!DreamPipelineLanguage::CompileText(TEXT("Recycle.dcomp"),Text,Plan,Error) || !Program.LoadPlan(Plan,Error))
    { AddError(Error);return false; }
    auto A=Program.CreateInstance(), B=Program.CreateInstance(), C=Program.CreateInstance();
    auto Step=[&](FDreamPipelineGPU& Instance,int32 Amount)
    {
        FDreamPipelineInvocation Call;
        Call.Trigger=TEXT("tick");
        Call.Scalars.Add(TEXT("StepSize"),Amount);
        if (!Instance.Execute(Call,Error)) {AddError(Error);return false;}
        return true;
    };
    auto Check=[&](FDreamPipelineGPU& Instance,uint32 Expected)
    {
        TArray<uint8> Bytes;
        if (!Instance.SnapshotSync(TEXT("N"),Bytes,Error) || Bytes.Num()!=4) {AddError(Error);return false;}
        uint32 Value;
        FMemory::Memcpy(&Value,Bytes.GetData(),4);
        return TestEqual(TEXT("Isolated counter"),Value,Expected);
    };
    if (!Step(A,11) || !Step(B,17) || !Step(C,23)) return false;
    uint32 Before=0,After=0;
    auto Offset=[&](uint32& Out)
    {
        ENQUEUE_RENDER_COMMAND(DcsPageOffset)([State=B.GetRenderState(),&Out](FRHICommandListImmediate&)
        {
            Out=State->GetBufferOffset_RenderThread(TEXT("N"));
        });
    };
    Offset(Before);
    if (!Step(B,28)) return false;
    B=Program.CreateInstance();
    // Retire the queued render commands, without an explicit GPU idle wait.
    FlushRenderingCommands();
    if (!Step(B,3)) return false;
    Offset(After);
    FlushRenderingCommands();
    TestEqual(TEXT("Reused byte offset"),After,Before);
    if (!Check(A,11) || !Check(B,3) || !Check(C,23)) return false;

    // More simultaneous leases than fit on one page.
    struct FTestPage : FDreamDataPage {};
    using FLease=TDreamPageLease<FTestPage>;
    TArray<TUniquePtr<FLease>> Leases;
    TSet<TPair<FTestPage*,uint32>> Live;
    for (uint32 I=0;I<FDreamDrawPage::Slots+1;++I)
    {
        auto& Lease=Leases.Add_GetRef(MakeUnique<FLease>());
        uint32 Index=Lease->Acquire(FDreamDrawPage::Stride);
        Live.Add(TPair<FTestPage*,uint32>(Lease->Page.Get(),Index));
    }
    TestEqual(TEXT("All addresses distinct across page boundary"),Live.Num(),Leases.Num());
    TestTrue(TEXT("Draw page overflow"),Leases[0]->Page!=Leases.Last()->Page);
    return true;
}
#endif
