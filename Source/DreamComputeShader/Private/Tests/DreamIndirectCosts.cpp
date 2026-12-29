#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && PLATFORM_WINDOWS
#include "DreamPipelineGPU.h"
#include "Scene/DreamSceneHistory.h"
#include "Scene/DreamTriangleMeshBuffers.h"
#pragma push_macro("FindResource")
#include "ID3D12DynamicRHI.h"
#pragma pop_macro("FindResource")
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"

namespace DreamCost
{
// Distinct placed address ranges, not a sum of per-pass allocation requests.
struct FFootprint
{
    TMap<uint64,uint64> Sizes;
    void Record(FRHIBuffer* Buffer)
    {
        auto* RHI=GetID3D12DynamicRHI();
        auto* Native=RHI->RHIGetResource(Buffer);
        auto* Device=RHI->RHIGetDevice(RHI->RHIGetResourceDeviceIndex(Buffer));
        const auto Desc=Native->GetDesc();
        Sizes.Add(Native->GetGPUVirtualAddress(),Device->GetResourceAllocationInfo(0,1,&Desc).SizeInBytes);
    }
    uint64 Bytes() const
    {
        uint64 Total=0;
        for (const auto& Pair:Sizes) Total+=Pair.Value;
        return Total;
    }
};

void Stamp(FRDGBuilder& Graph,FRenderQueryRHIRef Query)
{
    Graph.AddPass(RDG_EVENT_NAME("Dcs.CostStamp"),ERDGPassFlags::None,
        [Query](FRHICommandList& Cmd){ Cmd.EndRenderQuery(Query); });
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamIndirectCosts,"DreamComputeShader.Indirect.Costs",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamIndirectCosts::RunTest(const FString&)
{
    if (!IsRHID3D12() || !GSupportsTimestampRenderQueries) return true;
    FDreamPipelineGPU GPU;
    FString Error;
    const auto Plugin=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    FDreamPipelineInvocation Edit;
    Edit.Trigger=TEXT("changed");
    Edit.Changed.Add(TEXT("Opening"));
    Edit.Scalars.Add(TEXT("Opening"),1);
    Edit.Scalars.Add(TEXT("Segments"),24);
    if (!Plugin || !GPU.LoadFile(Plugin->GetBaseDir()/TEXT("DreamSource/Compute/ArchWorkshop.dcomp"),Error)
        || !GPU.Execute(Edit,Error)) {AddError(Error);return false;}
    auto State=GPU.GetRenderState();
    const auto Out=GPU.GetPlan()->TriangleMeshOutputs[0];
    const int32 V=GPU.GetPlan()->FindResource(Out.Positions)->Capacity;
    const int32 I=GPU.GetPlan()->FindResource(Out.Indices)->Capacity;
    TArray<TSharedRef<FDreamSceneOutputHistory,ESPMode::ThreadSafe>> Outputs;
    for (int32 N=0;N<22;++N) Outputs.Add(State->AcquireHistory_GameThread());
    TArray<double> Scene,Mesh;
    DreamCost::FFootprint History,Draw;
    ENQUEUE_RENDER_COMMAND(DcsIndirectCosts)([State,Outputs,Out,V,I,&Scene,&Mesh,&History,&Draw](FRHICommandListImmediate& Cmd)
    {
        TArray<TSharedPtr<FDreamTriangleMeshBuffers,ESPMode::ThreadSafe>> Meshes;
        for (int32 N=0;N<8;++N)
            Meshes.Add(State->TriangleBuffers_RenderThread(FName(*FString::Printf(TEXT("Cost%d"),N)),V,I));
        Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
        for (auto& M:Meshes)
        {
            Draw.Record(M->Tangents->GetRHI());
            Draw.Record(M->Arguments->GetRHI());
        }
        // Alternate block order. No timer covers the memory audit, compilation or CPU readback.
        constexpr int32 Repeat=12;
        for (int32 Sample=-4;Sample<21;++Sample) for (int32 Mode=0;Mode<2;++Mode)
        {
            const bool bScene=((Sample+Mode)&1)==0;
            const bool bAudit=Sample==-4;
            auto Begin=RHICreateRenderQuery(RQT_AbsoluteTime);
            auto End=RHICreateRenderQuery(RQT_AbsoluteTime);
            FRDGBuilder Graph(Cmd);
            DreamCost::Stamp(Graph,Begin);
            for (int32 Loop=0;Loop<(bAudit?1:Repeat);++Loop)
            {
                if (bScene)
                {
                    for (int32 N=0;N<Outputs.Num();++N)
                    {
                        const uint32 MaxRows=1024u+N;
                        Outputs[N]->Prepare(Graph,nullptr,MaxRows,MaxRows,0,MaxRows,false);
                    }
                }
                else for (auto& M:Meshes)
                    M->Publish(Graph,Out,Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.Positions)),
                        Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.Normals)),
                        Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.Indices)),
                        Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.IndexCount)),
                        State->GetBufferOffset_RenderThread(Out.IndexCount));
            }
            DreamCost::Stamp(Graph,End);
            Graph.Execute();
            Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            uint64 A=0,B=0;
            if (RHIGetRenderQueryResult(Begin,A,true) && RHIGetRenderQueryResult(End,B,true) && B>A && Sample>=0)
                (bScene?Scene:Mesh).Add(double(B-A)/Repeat);
            if (bScene && bAudit) History.Record(Outputs[0]->Page->Buffer->GetRHI());
        }
    });
    FlushRenderingCommands();
    AddInfo(FString::Printf(TEXT("DCS_ALLOC scene_history=%llu mesh_tangents_and_draw=%llu addresses=%d"),
        History.Bytes(),Draw.Bytes(),Draw.Sizes.Num()));
    TestEqual(TEXT("One address per mesh incl. commands"),Draw.Sizes.Num(),8);
    TestEqual(TEXT("Original one-page history budget"),History.Bytes(),uint64(65536));
    // Two exact 64 KiB tangent arrays have no padding. Keep both commands alive
    // and update only the second. The draw proxy and inspection must see different offsets.
    uint32 DrawCounts[2] = {};
    bool bShared=false;
    uint64 AlignedBytes=0;
    TArray<uint32> Records;
    ENQUEUE_RENDER_COMMAND(DcsInspectCommands)([State,Out,Outputs,&DrawCounts,&bShared,&AlignedBytes,&Records](FRHICommandListImmediate& Cmd)
    {
        auto First=State->TriangleBuffers_RenderThread(TEXT("AlignedA"),8192,12);
        auto Second=State->TriangleBuffers_RenderThread(TEXT("AlignedB"),8192,12);
        bShared=First->Arguments==Second->Arguments && First->ArgumentOffset!=Second->ArgumentOffset;
        if (!bShared) return;
        FRDGBuilder Graph(Cmd);
        auto* Points=Graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(16,8192),TEXT("Dcs.TestPoints"));
        auto* Indices=Graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4,12),TEXT("Dcs.TestIndices"));
        AddClearUAVPass(Graph,Graph.CreateUAV(Points),0u);
        AddClearUAVPass(Graph,Graph.CreateUAV(Indices),0u);
        const uint32 Counts[]={6,3,9};
        auto* Count=CreateStructuredBuffer(Graph,TEXT("Dcs.TestMeshCounts"),4,3,Counts,sizeof(Counts));
        First->Publish(Graph,Out,Points,Points,Indices,Count,0);
        Second->Publish(Graph,Out,Points,Points,Indices,Count,4);
        Second->Publish(Graph,Out,Points,Points,Indices,Count,8);
        FRHIGPUBufferReadback DrawRead(TEXT("Dcs.TestDrawArgs"));
        FRHIGPUBufferReadback HistoryRead(TEXT("Dcs.TestSceneArgs"));
        auto* Arguments=Graph.RegisterExternalBuffer(First->Arguments);
        AddEnqueueCopyPass(Graph,&DrawRead,Arguments,64);
        const uint32 Bytes=Outputs.Last()->DispatchOffset()+12;
        AddEnqueueCopyPass(Graph,&HistoryRead,Outputs[0]->Register(Graph),Bytes);
        Graph.Execute();
        Cmd.SubmitAndBlockUntilGPUIdle();
        DreamCost::FFootprint Aligned;
        Aligned.Record(First->Tangents->GetRHI());
        Aligned.Record(Second->Tangents->GetRHI());
        Aligned.Record(First->Arguments->GetRHI());
        AlignedBytes=Aligned.Bytes();
        if (const auto* Raw=static_cast<const uint32*>(DrawRead.Lock(64)))
        {
            DrawCounts[0]=Raw[First->ArgumentOffset/4];
            DrawCounts[1]=Raw[Second->ArgumentOffset/4];
            DrawRead.Unlock();
        }
        if (const auto* Raw=static_cast<const uint32*>(HistoryRead.Lock(Bytes)))
        {
            for (const auto& Lease:Outputs)
            {
                Records.Add(Raw[Lease->Base]);
                Records.Add(Raw[Lease->DispatchOffset()/4]);
            }
            HistoryRead.Unlock();
        }
    });
    FlushRenderingCommands();
    TestTrue(TEXT("Distinct draw offsets on a shared page"),bShared);
    TestEqual(TEXT("Unchanged draw"),DrawCounts[0],6u);
    TestEqual(TEXT("Last draw"),DrawCounts[1],9u);
    TestEqual(TEXT("Two aligned meshes and one shared page"),AlignedBytes,uint64(3*65536));
    if (!TestEqual(TEXT("Fixed output readbacks"),Records.Num(),44)) return false;
    for (int32 N=0;N<22;++N)
    {
        TestEqual(TEXT("Fixed length"),Records[2*N],uint32(1024+N));
        TestEqual(TEXT("Dispatch groups"),Records[2*N+1],uint32(N==0?16:17));
    }
    auto Report=[&](const TCHAR* Label,TArray<double>& Values)
    {
        if (!TestEqual(Label,Values.Num(),21)) return;
        Values.Sort();
        AddInfo(FString::Printf(TEXT("DCS_GPU %s us p10=%.3f median=%.3f p90=%.3f"),Label,Values[2],Values[10],Values[18]));
    };
    Report(TEXT("Prepare22"),Scene);
    Report(TEXT("Publish8"),Mesh);

    // Alternate two widths and counts. A stale record would update the sentinel at index 64.
    const FString Source=TEXT(R"DCS(pipeline DispatchCost {
        state Large:buffer<uint>(capacity=128);
        state Small:buffer<uint>(capacity=128);
        state LongN:counter(of=Large);
        state ShortN:counter(of=Small);
        hlslfun AddLong { threads=(32,1,1); readwrite Rows:buffer<uint>;
            hlsl="""Rows[Index]+=1;"""; }
        hlslfun AddShort { threads=(64,1,1); readwrite Rows:buffer<uint>;
            hlsl="""Rows[Index]+=1;"""; }
        on tick {
            pass Longer {run=AddLong; over=elements(LongN); Rows=Large;}
            pass Shorter {run=AddShort; over=elements(ShortN); Rows=Small;}
        }
    })DCS");
    FDreamPipelineGPU Dispatch;
    FDreamPipelinePlan Plan;
    if (!DreamPipelineLanguage::CompileText(TEXT("DispatchCost.dcomp"),Source,Plan,Error) ||
        !Dispatch.LoadPlan(Plan,Error)) {AddError(Error);return false;}
    FDreamPipelineInvocation Step;
    Step.Trigger=TEXT("tick");
    for (auto Name:{TEXT("LongN"),TEXT("ShortN")})
    {
        auto& U=Step.Uploads.AddDefaulted_GetRef();
        U.Name=Name; U.Bytes={uint8(U.Name==TEXT("LongN")?97:31),0,0,0};
    }
    if (!Dispatch.Execute(Step,Error)) {AddError(Error);return false;}
    Step.Uploads.Reset();
    TArray<double> Times;
    constexpr int32 BatchSize=32;
    // Queue spans cover CPU submission gaps as well as GPU work. Alternate the
    // dedicated and inline draw layouts in this process with the same compiled plan.
    auto Separate=GPU.CreateInstance();
    if (!Separate.Execute(Edit,Error)) { AddError(Error); return false; }
    ENQUEUE_RENDER_COMMAND(DcsDedicatedDrawControl)([Control=Separate.GetRenderState(),Out,V,I](FRHICommandListImmediate&)
    {
        auto M=Control->TriangleBuffers_RenderThread(Out.Name,V,I);
        M->Tangents=AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(4,2u*V),TEXT("Dcs.ControlTangents"));
        M->Page=MakeShared<FDreamDrawPage,ESPMode::ThreadSafe>();
        M->Page->Buffer=AllocatePooledBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDrawIndexedIndirectParameters>(),
            TEXT("Dcs.ControlDraw"));
        M->Arguments=M->Page->Buffer;
        M->ArgumentOffset=0;
        M->bPublished=false;
    });
    TArray<double> Dedicated,Inline;
    auto MeasureQueue=[&](int32 Sample,TArray<double>& Values,auto&& Submit)
    {
        FRenderQueryRHIRef Begin;
        ENQUEUE_RENDER_COMMAND(DcsBeginBatch)([&Begin](FRHICommandListImmediate& Cmd)
        {
            Begin=RHICreateRenderQuery(RQT_AbsoluteTime);
            Cmd.EndRenderQuery(Begin);
        });
        const bool bGood=Submit();
        ENQUEUE_RENDER_COMMAND(DcsEndBatch)([&Begin,&Values,Sample](FRHICommandListImmediate& Cmd)
        {
            auto End=RHICreateRenderQuery(RQT_AbsoluteTime);
            Cmd.EndRenderQuery(End);
            Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            uint64 A=0,B=0;
            if (RHIGetRenderQueryResult(Begin,A,true) && RHIGetRenderQueryResult(End,B,true) && B>A && Sample>=0)
                Values.Add(double(B-A));
        });
        FlushRenderingCommands();
        if (!bGood) AddError(Error);
        return bGood;
    };
    constexpr int32 Updates=24;
    for (int32 Sample=-4; Sample<21; ++Sample)
    {
        TArray<FDreamPipelineInvocation> Batch;
        Batch.Init(Step,BatchSize);
        if (!MeasureQueue(Sample,Times,[&]{return Dispatch.ExecuteBatch(MoveTemp(Batch),Error);})) return false;
        for (int32 Phase=0;Phase<2;++Phase)
        {
            bool bInline=((Sample+Phase)&1)!=0;
            auto& Instance=bInline ? GPU : Separate;
            if (!MeasureQueue(Sample,bInline ? Inline : Dedicated,[&]
            {
                for (int32 N=0;N<Updates;++N) if (!Instance.Execute(Edit,Error)) return false;
                return true;
            })) return false;
        }
    }
    for (double& T:Dedicated) T/=Updates;
    for (double& T:Inline) T/=Updates;
    Report(TEXT("Arch24DedicatedQueue"),Dedicated);
    Report(TEXT("Arch24InlineQueue"),Inline);
    Report(TEXT("Indirect64Queue"),Times);
    for (auto Name:{TEXT("Large"),TEXT("Small")})
    {
        TArray<uint8> Data;
        if (!Dispatch.SnapshotSync(Name,Data,Error) || Data.Num()!=512) {AddError(Error);return false;}
        const int32 Count=FName(Name)==TEXT("Large")?97:31;
        for (int32 N=0;N<128;++N)
        {
            uint32 Value;
            FMemory::Memcpy(&Value,Data.GetData()+N*4,4);
            if (!TestEqual(Name,Value,N<Count?uint32(BatchSize*25+1):0u)) return false;
        }
    }
    // The dispatch table survives an invocation boundary within a batch, but
    // a new upload must invalidate its entry even when the width is unchanged.
    TArray<FDreamPipelineInvocation> Changes;
    for (uint8 Size : {0, 1, 65, 0})
    {
        auto& Change=Changes.Add_GetRef(Step);
        auto& U=Change.Uploads.AddDefaulted_GetRef();
        U.Name=TEXT("ShortN"); U.Bytes={Size,0,0,0};
    }
    if (!Dispatch.ExecuteBatch(MoveTemp(Changes),Error)) {AddError(Error);return false;}
    TArray<uint8> Result;
    if (!Dispatch.SnapshotSync(TEXT("Small"),Result,Error) || Result.Num()!=512) {AddError(Error);return false;}
    for (int32 N=0;N<128;++N)
    {
        uint32 Value;
        FMemory::Memcpy(&Value,Result.GetData()+N*4,4);
        uint32 Expected=(N<31 ? BatchSize*25+1u : 0u)+(N<65?1u:0u)+(N==0?1u:0u);
        if (!TestEqual(TEXT("Refreshed count"),Value,Expected)) return false;
    }
    return true;
}
#endif
