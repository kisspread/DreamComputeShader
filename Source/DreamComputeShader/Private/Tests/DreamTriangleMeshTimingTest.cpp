#if WITH_DEV_AUTOMATION_TESTS

#include "DreamPipelineGPU.h"
#include "Scene/DreamTriangleMeshBuffers.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamTriangleMeshTimings,"DreamComputeShader.TriangleMesh.ArchTimings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamTriangleMeshTimings::RunTest(const FString&)
{
    if (!GSupportsTimestampRenderQueries) { AddError(TEXT("GPU timestamps unavailable")); return false; }
    FDreamPipelineGPU GPU;
    FString Error;
    const auto Plugin=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (!Plugin || !GPU.LoadFile(Plugin->GetBaseDir()/TEXT("DreamSource/Compute/ArchWorkshop.dcomp"),Error))
    { AddError(Error); return false; }
    const auto& Out=GPU.GetPlan()->TriangleMeshOutputs[0];
    const int32 VertexLimit=GPU.GetPlan()->FindResource(Out.Positions)->Capacity;
    const int32 IndexLimit=GPU.GetPlan()->FindResource(Out.Indices)->Capacity;
    const int32 Segments[]={0,6,24,64};
    for (int32 N:Segments)
    {
        FDreamPipelineInvocation Edit;
        Edit.Trigger=TEXT("changed");
        Edit.Changed.Add(TEXT("Opening"));
        Edit.Scalars.Add(TEXT("Opening"),N?1.:0.); Edit.Scalars.Add(TEXT("Segments"),N);
        for (int32 Warm=0;Warm<8;++Warm) if (!GPU.Execute(Edit,Error)) {AddError(Error);return false;}
        TArray<uint8> CountBytes;
        if (!GPU.SnapshotSync(Out.IndexCount,CountBytes,Error) || CountBytes.Num()!=4) { AddError(Error); return false; }
        uint32 IndexCount=0; FMemory::Memcpy(&IndexCount,CountBytes.GetData(),4);
        if (!TestTrue(TEXT("Expected arch detail level generated"),IndexCount==uint32(N?(4*N+18)*6:36))) return false;
        TArray<double> Regeneration, Publication;
        for (int32 Sample=0;Sample<18;++Sample)
        {
            // Alternate the two paths; the publish-only microbenchmark registers the same resident source/target buffers.
            const bool PackOnly=(Sample%2)==1;
            constexpr int32 PerBlock=24;
            FRenderQueryRHIRef Begin;
            ENQUEUE_RENDER_COMMAND(ArchStartTimestamp)([&Begin](FRHICommandListImmediate& Cmd)
            {
                Begin=RHICreateRenderQuery(RQT_AbsoluteTime);Cmd.EndRenderQuery(Begin);
            });
            bool Good=true;
            if (PackOnly)
            {
                ENQUEUE_RENDER_COMMAND(ArchPublishTiming)([State=GPU.GetRenderState(),Out,VertexLimit,IndexLimit](FRHICommandListImmediate& Cmd)
                {
                    auto Mesh=State->TriangleBuffers_RenderThread(Out.Name,VertexLimit,IndexLimit);
                    for (int I=0;I<PerBlock;++I)
                    {
                        FRDGBuilder Graph(Cmd);
                        auto Position=Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.Positions));
                        auto Normal=Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.Normals));
                        auto Index=Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.Indices));
                        auto Count=Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Out.IndexCount));
                        Mesh->Publish(Graph,Out,Position,Normal,Index,Count,State->GetBufferOffset_RenderThread(Out.IndexCount));
                        Graph.Execute();
                    }
                });
            }
            else
            {
                for (int I=0;I<PerBlock;++I) if (!GPU.Execute(Edit,Error)) { Good=false; break; }
            }
            double Microseconds=0;
            ENQUEUE_RENDER_COMMAND(ArchStopTimestamp)([&Begin,&Microseconds](FRHICommandListImmediate& Cmd)
            {
                auto End=RHICreateRenderQuery(RQT_AbsoluteTime); Cmd.EndRenderQuery(End);
                Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
                uint64 A=0,B=0;
                if (RHIGetRenderQueryResult(Begin,A,true) && RHIGetRenderQueryResult(End,B,true) && B>A) Microseconds=double(B-A);
            });
            FlushRenderingCommands();
            if (!Good || Microseconds<=0) { AddError(TEXT("Invalid GPU timing: ")+Error); return false; }
            (PackOnly?Publication:Regeneration).Add(Microseconds/(1000.*PerBlock));
        }
        Regeneration.Sort(); Publication.Sort();
        AddInfo(FString::Printf(TEXT("%s | arch segments=%d, live triangles=%u, capacities=%d vertices/%d indices | regenerate+publish %.4f ms, publish-only %.4f ms | median of 9 block means (24 updates/block), graphics queue; excludes drawing, readbacks and compilation."),
            *GRHIAdapterName,N,IndexCount/3,VertexLimit,IndexLimit,Regeneration[4],Publication[4]));
    }
    return true;
}
#endif
