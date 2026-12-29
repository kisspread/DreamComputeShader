#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && PLATFORM_WINDOWS
#include "DreamPipelineGPU.h"
#include "Scene/DreamSceneHistory.h"
#pragma push_macro("FindResource")
#include "ID3D12DynamicRHI.h"
#pragma pop_macro("FindResource")
#include "Misc/AutomationTest.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamPackedStorageTest, "DreamComputeShader.DCS.GPU.PackedStorage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamPackedStorageTest::RunTest(const FString&)
{
    if (!IsRHID3D12()) return true;
    const FString Text = TEXT(R"DCS(pipeline Packed {
        state A : buffer<uint>(capacity=8);
        state B : buffer<uint>(capacity=7);
        state C : buffer<uint>(capacity=6);
        state D : buffer<uint>(capacity=5);
        state NA : counter(of=A);
        state NB : counter(of=B);
        state NC : counter(of=C);
        state ND : counter(of=D);
        hlslfun Seed {
            threads=(1,1,1); write X:counter; write Y:counter; readwrite Z:counter;
            hlsl="""uint n,s; Y.GetDimensions(n,s); X[0]=99; Y[0]=n+1; InterlockedAdd(Z[0],1);""";
        }
        hlslfun Derive {
            threads=(1,1,1); read InputN:counter; write ResultN:counter;
            hlsl="""uint n,s; InputN.GetDimensions(n,s); ResultN[0]=InputN[0]+n;""";
        }
        hlslfun Mark {
            threads=(4,1,1); write Rows:buffer<uint>;
            hlsl="""Rows[Index]=Index+10;""";
        }
        on tick {
            pass InitCounts {run=Seed; over=one; X=NA; Y=NB; Z=NC;}
            pass Mixed {run=Derive; over=one; InputN=NB; ResultN=ND;}
            pass Indirect {run=Mark; over=elements(ND); Rows=D;}
        }
    })DCS");
    FDreamPipelineGPU GPU;
    FDreamPipelinePlan Plan;
    FString Error;
    FDreamPipelineInvocation Call;
    Call.Trigger = TEXT("tick");
    auto& Upload = Call.Uploads.AddDefaulted_GetRef();
    Upload.Name = TEXT("NC");
    Upload.Bytes = {3,0,0,0};
    if (!DreamPipelineLanguage::CompileText(TEXT("Packed.dcomp"), Text, Plan, Error) ||
        !GPU.LoadPlan(Plan, Error) || !GPU.Execute(Call, Error))
    {
        AddError(Error);
        return false;
    }
    // A compatible reload may reorder declarations without discarding state.
    FString Reordered = Text.Replace(TEXT("state NB : counter(of=B);"), TEXT(""));
    Reordered.ReplaceInline(TEXT("state ND : counter(of=D);"), TEXT("state ND : counter(of=D); state NB : counter(of=B);"));
    Call.Uploads.Reset();
    if (!DreamPipelineLanguage::CompileText(TEXT("Packed.dcomp"), Reordered, Plan, Error) ||
        !GPU.LoadPlan(Plan, Error) || !GPU.ExecuteBatch({Call,Call}, Error))
    {
        AddError(Error);
        return false;
    }
    const TArray<FName> Names = {TEXT("NA"), TEXT("NB"), TEXT("NC"), TEXT("ND")};
    const uint32 Expected[] = {8,2,6,3};
    TArray<uint8> Bytes;
    for (int32 I=0; I<Names.Num(); ++I)
    {
        if (!GPU.SnapshotSync(Names[I], Bytes, Error) || Bytes.Num()!=4) { AddError(Error); return false; }
        uint32 Value;
        FMemory::Memcpy(&Value, Bytes.GetData(), 4);
        TestEqual(*Names[I].ToString(), Value, Expected[I]);
    }
    const uint32 Rows[] = {10,11,12,0,0};
    TestTrue(TEXT("Indirect dispatch uses ND"), GPU.SnapshotSync(TEXT("D"), Bytes, Error) &&
        Bytes.Num()==sizeof(Rows) && FMemory::Memcmp(Bytes.GetData(), Rows, sizeof(Rows))==0);

    // Use the same shader, leases and allocation routes as an actor with 22 instance outputs.
    auto State = GPU.GetRenderState();
    TArray<TSharedRef<FDreamSceneOutputHistory, ESPMode::ThreadSafe>> Outputs;
    for (int32 I=0; I<22; ++I) Outputs.Add(State->AcquireHistory_GameThread());
    struct FFootprint
    {
        uint64 OldCounters=0, NewCounters=0, OldHistory=0, NewHistory=0;
        int32 Pages=0;
        bool bOneElement=true;
    } Sizes;
    TArray<uint32> History;
    auto Publish = [&]()
    {
        ENQUEUE_RENDER_COMMAND(DcsPackedStorage)([State, Names, Outputs, &History, &Sizes](FRHICommandListImmediate& Cmd)
        {
            FRDGBuilder Graph(Cmd);
            TSet<FRHIBuffer*> Counters, Pages;
            for (FName Name : Names)
            {
                Counters.Add(State->FindBuffer_RenderThread(Name).GetReference());
                Sizes.bOneElement &= State->GetCapacity_RenderThread(Name)==1 && State->FindSRV_RenderThread(Name).IsValid();
            }
            for (int32 I=0; I<Outputs.Num(); ++I)
            {
                const FName Name = Names[I % Names.Num()];
                auto* Counts = Graph.RegisterExternalBuffer(State->FindPooled_RenderThread(Name));
                auto* Live = Graph.CreateSRV(FRDGBufferSRVDesc(Counts,State->GetBufferOffset_RenderThread(Name),1));
                Outputs[I]->Prepare(Graph,Live,8,8,0,8,false);
                Pages.Add(Outputs[I]->Page->Buffer->GetRHI());
            }
            FRHIGPUBufferReadback Readback(TEXT("Dcs.TestHistory"));
            const uint32 Words = Outputs.Num()*FDreamSceneHistoryPage::Words;
            auto* Rows = Graph.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(4,Words),TEXT("Dcs.TestRows"));
            for (int32 I=0; I<Outputs.Num(); ++I)
                AddCopyBufferPass(Graph,Rows,I*24,Outputs[I]->Register(Graph),Outputs[I]->Base*4,24);
            AddEnqueueCopyPass(Graph,&Readback,Rows,Words*4);
            Graph.Execute();
            Cmd.SubmitAndBlockUntilGPUIdle();
            if (const auto* Data = static_cast<const uint32*>(Readback.Lock(Words*4)))
            {
                History.Reset();
                History.Append(Data,Words);
                Readback.Unlock();
            }
            if (Sizes.Pages) return;
            Sizes.Pages = Pages.Num()+Counters.Num();
            auto Allocation = [](FRHIBuffer* Buffer)
            {
                auto* RHI = GetID3D12DynamicRHI();
                auto* Device = RHI->RHIGetDevice(RHI->RHIGetResourceDeviceIndex(Buffer));
                auto Desc = RHI->RHIGetResource(Buffer)->GetDesc();
                return Device->GetResourceAllocationInfo(0,1,&Desc).SizeInBytes;
            };
            for (auto* Buffer : Counters) Sizes.NewCounters += Allocation(Buffer);
            for (auto* Buffer : Pages) Sizes.NewHistory += Allocation(Buffer);
            // Hold every baseline allocation concurrently so the RDG pool cannot recycle it.
            TArray<TRefCountPtr<FRDGPooledBuffer>> Baseline;
            for (int32 I=0; I<Names.Num(); ++I)
                Baseline.Add(AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(4,1),
                    TEXT("Dcs.TestOldCounter"),ERDGPooledBufferAlignment::None));
            for (int32 I=0; I<Outputs.Num(); ++I)
                Baseline.Add(AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(4,6),TEXT("Dcs.TestOldHistory")));
            Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            for (int32 I=0; I<Baseline.Num(); ++I)
                (I<Names.Num() ? Sizes.OldCounters : Sizes.OldHistory) += Allocation(Baseline[I]->GetRHI());
        });
        FlushRenderingCommands();
    };
    Publish();
    TestEqual(TEXT("Counter and history pages"),Sizes.Pages,2);
    TestTrue(TEXT("Counter views"),Sizes.bOneElement);
    TestTrue(TEXT("Fewer allocated bytes"),Sizes.NewCounters < Sizes.OldCounters && Sizes.NewHistory < Sizes.OldHistory);
    AddInfo(FString::Printf(TEXT("D3D12 allocation bytes: counters %llu -> %llu; history %llu -> %llu"),
        Sizes.OldCounters,Sizes.NewCounters,Sizes.OldHistory,Sizes.NewHistory));
    // Release one slot and replace it. Its previous publish number must not leak.
    const uint32 OldBase=Outputs[7]->Base;
    Outputs.RemoveAt(7);
    Outputs.Insert(State->AcquireHistory_GameThread(),7);
    TestEqual(TEXT("Recycled slot"),Outputs[7]->Base,OldBase);
    Publish();
    if (!TestEqual(TEXT("Readback words"),History.Num(),132)) return false;
    for (int32 I=0; I<Outputs.Num(); ++I)
    {
        TestEqual(TEXT("Live count"),History[I*6],Expected[I%4]);
        TestEqual(TEXT("Publish number"),History[I*6+5],I==7 ? 1u : 2u);
    }
    return true;
}
#endif
