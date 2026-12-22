#if WITH_DEV_AUTOMATION_TESTS

#include "DreamPipelineActor.h"
#include "DreamTriangleMeshComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDreamTriangleMeshReload, "DreamComputeShader.TriangleMesh.Reload",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FDreamTriangleMeshReload::RunTest(const FString&)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("An editor world is loaded"), World)) return false;

    const FString Source = TEXT(R"DCS(pipeline MeshReload {
        state P:buffer<float4>(capacity=4); state N:buffer<float4>(capacity=4);
        state I:buffer<uint>(capacity=7); state C:counter(of=I);
        hlslfun Seed {
            threads=(1,1,1); write Positions:buffer<float4>; write Normals:buffer<float4>;
            write Indices:buffer<uint>; write Count:counter;
            hlsl="""for(uint v=0;v<4u;v++){
                Positions[v]=float4(100*(v&1u),100*(v>>1),0,1); Normals[v]=float4(0,0,1,0);
            } Indices[0]=0; Indices[1]=2; Indices[2]=1; Indices[3]=1; Indices[4]=2; Indices[5]=3; Count[0]=3;""";
        }
        hlslfun Lift {threads=(1,1,1); readwrite Positions:buffer<float4>; write Count:counter;
            hlsl="""Positions[0].z+=2; Count[0]=6;""";}
        on init {pass Prepare {run=Seed; over=one; Positions=P; Normals=N; Indices=I; Count=C;}}
        on tick {pass Finish {run=Lift; over=one; Positions=P; Count=C;}}
    )DCS");
    const FString Wall = TEXT("output Wall=triangle_mesh(Stone,P,N,I,C);");
    const FString File = FPaths::ConvertRelativePathToFull(
        FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("TriangleMeshReload"), TEXT(".dcomp")));
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    ADreamPipelineActor* Actor = World->SpawnActor<ADreamPipelineActor>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("Test pipeline actor"), Actor)) return false;
    ON_SCOPE_EXIT
    {
        Actor->Destroy();
        IFileManager::Get().Delete(*File);
    };

    Actor->PipelineFile = File;
    Actor->bRunSimulation = false;
    Actor->LocalBoundsExtent = FVector(125,130,45);
    UMaterialInstanceDynamic* Stone = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Actor);
    Actor->MaterialSlots.Add(TEXT("Stone"), Stone);
    auto Write = [&](const FString& Body, const FString& Outputs)
    {
        return FFileHelper::SaveStringToFile(Body + Outputs + TEXT("}"), *File);
    };
    auto Meshes = [&]()
    {
        TArray<UDreamTriangleMeshComponent*> Components;
        Actor->GetComponents(Components);
        return Components;
    };
    if (!Write(Source, TEXT("")) || !Actor->ResetPipeline() || !Actor->StepSimulation(.02f))
    {
        AddError(TEXT("Failed to seed persistent geometry: ") + Actor->LastError);
        return false;
    }
    const TArray<float> Lifted = Actor->InspectFloats(TEXT("P"));
    if (!TestTrue(TEXT("Original state has been edited"), Lifted.Num()==16 && Lifted[2]==2.f)) return false;
    if (!Write(Source, Wall) || !TestTrue(TEXT("Add the first mesh output without resetting"), Actor->ReloadPipeline())) return false;
    const auto Bound = Meshes();
    if (!TestEqual(TEXT("Exactly one mesh component"), Bound.Num(), 1)) return false;
    auto* Mesh = Bound[0];
    TestTrue(TEXT("Component registered with authored material and bounds"),
        Mesh->IsRegistered() && Mesh->GetMaterial(0)==Stone && Mesh->GetLocalBounds().BoxExtent.Equals(Actor->LocalBoundsExtent));
    TestTrue(TEXT("Rebinding an existing geometry buffer preserves the deformation"), Lifted==Actor->InspectFloats(TEXT("P")));
    auto HasDraw = [&](UDreamTriangleMeshComponent* Component, int32 Indices)
    {
        const auto Args = Component->InspectDrawArgs();
        return Args.Num()==5 && Args[0]==Indices && Args[1]==1;
    };
    TestTrue(TEXT("First binding prepares indirect draw even without a new producer pass"), HasDraw(Mesh, 6));

    const FString Broken = Source.Replace(TEXT("Positions[0].z+=2"), TEXT("Positions[0].z+=UnboundVertexOffset"));
    AddExpectedMessagePlain(TEXT("UnboundVertexOffset"), ELogVerbosity::Warning);
    if (!Write(Broken, Wall)) return false;
    TestFalse(TEXT("DXC rejects malformed replacement"), Actor->ReloadPipeline());
    TestTrue(TEXT("Bad shader retains previous component, geometry and draw arguments"),
        Meshes().Contains(Mesh) && HasDraw(Mesh,6) && Lifted==Actor->InspectFloats(TEXT("P")));
    if (!TestTrue(TEXT("Previous computation still executes"), Actor->StepSimulation(.02f))) return false;
    const auto AfterRollback = Actor->InspectFloats(TEXT("P"));
    TestTrue(TEXT("Previous kernel advances after rollback"), AfterRollback.Num()==16 && AfterRollback[2]==4.f);

    const FString Additional = TEXT("output Copy=triangle_mesh(OtherMaterial,P,N,I,C);");
    if (!Write(Source,Wall+Additional) || !Actor->ReloadPipeline()) return false;
    const auto Two = Meshes();
    if (!TestEqual(TEXT("One component per output"), Two.Num(),2)) return false;
    TestTrue(TEXT("Both outputs draw the shared live buffers"),HasDraw(Two[0],6) && HasDraw(Two[1],6));
    if (!Write(Source,TEXT("")) || !Actor->ReloadPipeline()) return false;
    TestTrue(TEXT("Removing mesh outputs retires their components and preserves state"),
        Meshes().IsEmpty() && AfterRollback==Actor->InspectFloats(TEXT("P")));

    if (!Write(Source,Wall) || !Actor->ResetPipeline()) return false;
    const auto Reset = Meshes();
    TestTrue(TEXT("Explicit reset republishes initialized buffers and count"),Reset.Num()==1 && HasDraw(Reset[0],3));
    return true;
}

#endif
