// SPDX-License-Identifier: MIT
#if WITH_DREAM_MAP_ROADS
#include "DreamMapRoad.h"
#include "DreamComputeSources.h"
#include "DreamPipelineGPU.h"
#include "DreamTriangleMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Hash/xxhash.h"
#include "Materials/MaterialInterface.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Editor.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#endif

namespace DreamRoadMesh
{
using namespace DreamMapRoad;
constexpr int32 PiecesPerRun=1024;
constexpr int32 JobsPerRun=2048;
// An edit can briefly own two generations. Cap allocations before dispatch.
constexpr int32 RunLimit=128;
constexpr auto ComponentFlags=RF_Transient|RF_DuplicateTransient|RF_TextExportTransient;

struct FPiece
{
    FVector4f A,B,C,D,UV01,UV23;
};
struct FCut
{
    uint32 Work[4];
    FVector4f Grid,Plane;
};
static_assert(sizeof(FPiece)==96 && sizeof(FCut)==48);

static bool VerifyContract(const FDreamPipelinePlan& Plan)
{
    auto Count=[&](const TCHAR* Name,int32 Expected){
        const auto* Slot=Plan.FindResource(Name);
        return Slot && Slot->Capacity==Expected;
    };
    return Plan.TriangleMeshOutputs.Num()==1 && Count(TEXT("Pieces"),PiecesPerRun) &&
        Count(TEXT("Cuts"),JobsPerRun) && Count(TEXT("Positions"),7*JobsPerRun) &&
        Count(TEXT("Normals"),7*JobsPerRun) && Count(TEXT("Indices"),15*JobsPerRun);
}

static FPiece Pack(const FPatch& Patch)
{
    return {
        FVector4f(FVector3f(Patch.A),float(Patch.Kind)), FVector4f(FVector3f(Patch.B),Patch.Width),
        FVector4f(FVector3f(Patch.C),Patch.Height), FVector4f(FVector3f(Patch.D),0.f),
        FVector4f(Patch.UV[0].X,Patch.UV[0].Y,Patch.UV[1].X,Patch.UV[1].Y),
        FVector4f(Patch.UV[2].X,Patch.UV[2].Y,Patch.UV[3].X,Patch.UV[3].Y)
    };
}
static FVector2f XY(const FVector& V) { return FVector2f(float(V.X),float(V.Y)); }

// Only determine the work domain here. No CPU triangles, indices, or sampled
// render positions are uploaded. Fan and kerb boundaries choose the same
// step count, regardless of direction. Chord error for a quadratic Bezier
// is |A-2B+C|/(4 n^2), here bounded to 0.45 cm up to the interval limit.
static int32 Intervals(const FPatch& Patch)
{
    if (Patch.Kind!=3 && Patch.Kind!=4) return 1;
    const FVector2f A=XY(Patch.Kind==3?Patch.B:Patch.A);
    const FVector2f B=XY(Patch.Kind==3?Patch.C:Patch.B);
    const FVector2f C=XY(Patch.Kind==3?Patch.D:Patch.C);
    return FMath::Clamp(FMath::CeilToInt(FMath::Sqrt((A+C-2.f*B).Size()/1.8f)),3,48);
}

struct FBounds2
{
    FVector2f Lo=FVector2f(MAX_flt,MAX_flt),Hi=-Lo;
    void Include(FVector2f P)
    {
        Lo.X=FMath::Min(Lo.X,P.X); Lo.Y=FMath::Min(Lo.Y,P.Y);
        Hi.X=FMath::Max(Hi.X,P.X); Hi.Y=FMath::Max(Hi.Y,P.Y);
    }
};

// Conservative footprints to cull unneeded grid cells. The actual intersection,
// interpolated metres, top and bevel sections are computed by RoadMesh.hlsl.
struct FEnvelope
{
    FVector2f A,B,C,D;

    FEnvelope(const FPatch& Patch,int32 Index,int32 Num)
        : A(XY(Patch.A)),B(XY(Patch.B)),C(XY(Patch.C)),D(XY(Patch.D))
    {
        if (Patch.Kind==0) D=C;
        if (Patch.Kind!=3 && Patch.Kind!=4) return;
        const FVector2f U=Patch.Kind==3?B:A;
        const FVector2f V=Patch.Kind==3?C:B;
        const FVector2f W=Patch.Kind==3?D:C;
        const FVector2f First=V-U,Last=W-V;
        auto End=[&](int J,FVector2f& Inner,FVector2f& Outer){
            const float T=float(J)/Num,S=float(Num-J)/Num;
            Inner=U*(S*S)+W*(T*T)+V*(2.f*S*T);
            FVector2f Tangent=First*S+Last*T;
            if (Tangent.SquaredLength()<1.e-8f) Tangent=First+Last;
            const float Speed=Tangent.Size();
            float Width=Patch.Width;
            const float Turn=FVector2f::CrossProduct(First,Last);
            if (Turn*Width>0.f)
            {
                // Match Rim's limit on the distance to the parabola's axis.
                const float Limit=1.72f*FMath::Abs(Turn)*Speed/FMath::Max(1.e-12f,(Last-First).SquaredLength());
                Width=FMath::Sign(Width)*FMath::Min(FMath::Abs(Width),Limit);
            }
            Outer=Inner+FVector2f(-Tangent.Y,Tangent.X)*(Width/FMath::Max(Speed,.0001f));
        };
        if (Patch.Kind==3)
        {
            FVector2f Temp;
            End(Index,B,Temp);
            End(Index+1,C,Temp);
            D=C;
        }
        else
        {
            End(Index,A,B);
            End(Index+1,D,C);
        }
    }

    FEnvelope Band(int32 Face,float Rise) const
    {
        FEnvelope Result=*this;
        if (Face>=3)
        {
            if (Face==4) {Result.A=B; Result.D=C;}
            else {Result.B=A; Result.C=D;}
        }
        else if (Face==1 || Face==2)
        {
            auto Inner=[Rise](FVector2f X,FVector2f Y){
                const float W=(Y-X).Size();
                const float Size=FMath::Min3(2.5f,Rise*.38f,W*.19f);
                return X+(Y-X)*(Size/FMath::Max(W,.0001f));
            };
            if (Face==1) { Result.B=Inner(A,B); Result.C=Inner(D,C); }
            else { Result.A=Inner(B,A); Result.D=Inner(C,D); }
        }
        return Result;
    }

    FBounds2 Bounds() const
    {
        FBounds2 Result;
        Result.Include(A); Result.Include(B); Result.Include(C); Result.Include(D);
        return Result;
    }

    // Reject a row cell if the projections on any of our four edge normals
    // are separated. Works for triangles and vertical (line) footprints too.
    bool Touches(FVector2f Origin,float Step) const
    {
        const FVector2f Centre=Origin+FVector2f(.5f*Step,.5f*Step);
        const FVector2f V[]={A,B,C,D};
        for (int I=0;I<4;++I)
        {
            const FVector2f Dir=V[(I+1)&3]-V[I];
            const FVector2f Axis(-Dir.Y,Dir.X);
            const float Range=(Step*.5f+.03f)*(FMath::Abs(Axis.X)+FMath::Abs(Axis.Y));
            const float E=FVector2f::DotProduct(V[I]-Centre,Axis);
            const float F=FVector2f::DotProduct(V[(I+2)&3]-Centre,Axis);
            const float G=FVector2f::DotProduct(V[(I+3)&3]-Centre,Axis);
            if (FMath::Min3(E,F,G)>Range || FMath::Max3(E,F,G)<-Range) return false;
        }
        return true;
    }
};

struct FWork
{
    UMaterialInterface* Material=nullptr;
    int32 Style=0,Surface=0;
    TArray<FPiece> Pieces;
    TArray<FCut> Jobs;
    FBox Bounds=FBox(ForceInit);
    int32 Last=INDEX_NONE;

    FXxHash64 Signature() const
    {
        FXxHash64Builder Hash;
        const int32 Keys[]={Style,Surface,Pieces.Num(),Jobs.Num()};
        Hash.Update(Keys,sizeof(Keys));
        Hash.Update(Pieces.GetData(),Pieces.Num()*sizeof(FPiece));
        Hash.Update(Jobs.GetData(),Jobs.Num()*sizeof(FCut));
        return Hash.Finalize();
    }

    FDreamPipelineInvocation Prepare() const
    {
        FDreamPipelineInvocation Call;
        Call.Trigger=TEXT("init");
        const auto Upload=[&](FName Key,const void* Data,int32 Bytes){
            auto& Buffer=Call.Uploads.AddDefaulted_GetRef();
            Buffer.Name=Key;
            Buffer.Bytes.Append(static_cast<const uint8*>(Data),Bytes);
        };
        const uint32 Count=Jobs.Num();
        Upload(TEXT("Header"),&Count,sizeof(Count));
        Upload(TEXT("Pieces"),Pieces.GetData(),Pieces.Num()*sizeof(FPiece));
        Upload(TEXT("Cuts"),Jobs.GetData(),Jobs.Num()*sizeof(FCut));
        return Call;
    }
};

struct FSchedule
{
    const FSurvey& Data;
    TArray<FWork> Runs;
    float MinZ=MAX_flt,MaxZ=-MAX_flt;
    float Span=0;
    explicit FSchedule(const FSurvey& Survey):Data(Survey) {}

    float Read(int X,int Y) const { return Data.Heights[Y*Data.Side+X]; }
    FVector2f Origin(int X,int Y) const { return FVector2f(X*Data.Step-Span,Y*Data.Step-Span); }
    int32 Tile(float Cm) const { return FMath::Clamp(FMath::FloorToInt((Cm+Span)/Data.Step),0,Data.Side-2); }
    FVector4f Plane(int X,int Y,bool Upper) const
    {
        const float H10=Read(X+1,Y),H01=Read(X,Y+1);
        const float H=Upper ? H10+H01-Read(X+1,Y+1) : Read(X,Y);
        return FVector4f(H,(H10-H)/Data.Step,(H01-H)/Data.Step,0.f);
    }

    bool Coplanar(int X,int Y,int LastX,int LastY,const FVector4f& Coeff,float Tolerance) const
    {
        for(int J=Y;J<=LastY+1;++J)
            for(int I=X;I<=LastX+1;++I)
            {
                const float Predicted=Coeff.X+((I-X)*Coeff.Y+(J-Y)*Coeff.Z)*Data.Step;
                if(FMath::Abs(Read(I,J)-Predicted)>Tolerance) return false;
            }
        return true;
    }

    static bool Check(const FPatch& P)
    {
        if (P.Kind<0 || P.Kind>5 || !FMath::IsFinite(P.Width) || !FMath::IsFinite(P.Height) ||
            FMath::Abs(P.Width)>30000.f || FMath::Abs(P.Height)>30000.f) return false;
        for (const auto& V:{P.A,P.B,P.C,P.D})
            if (V.ContainsNaN() || V.GetAbsMax()>1.e7) return false;
        for (const auto& UV:P.UV)
            if (UV.ContainsNaN()) return false;
        return true;
    }

    bool PackBatches(float Tolerance)
    {
        Runs.Reset();
        for(const auto& Batch:Data.Batches)
        {
            FWork* Current=nullptr;
            for(int I=0;I<Batch.Patches.Num();++I)
            {
                const auto& Patch=Batch.Patches[I];
                const int Steps=Intervals(Patch);
                const bool Curb=Patch.Kind==2 || Patch.Kind==4;
                for(int J=0;J<Steps;++J)
                {
                    const FEnvelope Section(Patch,J,Steps);
                    const auto Whole=Section.Bounds();
                    if(Whole.Lo.X>=Span || Whole.Hi.X<=-Span || Whole.Lo.Y>=Span || Whole.Hi.Y<=-Span)continue;
                    auto Push=[&](int Face,FVector2f Cell,float Step,const FVector4f& Coeff){
                        if (!Current || Current->Jobs.Num()==JobsPerRun ||
                           (Current->Last!=I && Current->Pieces.Num()==PiecesPerRun))
                        {
                            if(Runs.Num()>=RunLimit)return false;
                            Current=&Runs.AddDefaulted_GetRef();
                            Current->Material=Batch.Material;
                            Current->Style=Batch.Style;
                            Current->Surface=Batch.Surface;
                        }
                        if (Current->Last!=I)
                        {
                            Current->Pieces.Add(Pack(Patch));
                            Current->Last=I;
                        }
                        const double Low=FMath::Min(FMath::Min(Patch.A.Z,Patch.B.Z),FMath::Min(Patch.C.Z,Patch.D.Z));
                        const double High=FMath::Max(FMath::Max(Patch.A.Z,Patch.B.Z),FMath::Max(Patch.C.Z,Patch.D.Z));
                        Current->Bounds+=FVector(Whole.Lo.X,Whole.Lo.Y,MinZ+Low-8.);
                        Current->Bounds+=FVector(Whole.Hi.X,Whole.Hi.Y,MaxZ+High+FMath::Abs(Patch.Height)+8.);
                        Current->Jobs.Add(FCut{
                            {uint32(Current->Pieces.Num()-1),uint32(J),uint32(Steps),uint32(Face)},
                            FVector4f(Cell.X,Cell.Y,Step,0.f),Coeff});
                        return true;
                    };
                    // Common planar case: no need to duplicate road jobs for every
                    // grid line. On non-planar ground each clip owns one local
                    // plane and the uploaded heights form part of the chunk key.
                    const int LoX=Tile(Whole.Lo.X),LoY=Tile(Whole.Lo.Y);
                    const int HiX=Tile(Whole.Hi.X),HiY=Tile(Whole.Hi.Y);
                    const auto Plain=Plane(LoX,LoY,false);
                    const bool Flat=Whole.Lo.X>=-Span && Whole.Lo.Y>=-Span && Whole.Hi.X<=Span && Whole.Hi.Y<=Span &&
                        (MinZ==MaxZ || Coplanar(LoX,LoY,HiX,HiY,Plain,Tolerance));
                    for(int StepIndex=0;StepIndex<(Curb?5:Patch.Kind==5?2:1);++StepIndex)
                    {
                        const int Face=StepIndex && !Curb ? 5:StepIndex;
                        if ((Face==1||Face==2) && Patch.Height<=.001f)continue;
                        if (Flat)
                        {
                            if (!Push(Face,Origin(LoX,LoY),0.f,Plain))return false;
                            continue;
                        }
                        const FEnvelope Cut=Section.Band(Face,Patch.Height);
                        const auto Box=Cut.Bounds();
                        const float Pad=Patch.Kind==3 || Patch.Kind==4 || Face==1 || Face==2 ? .025f : 0.f;
                        int X0=Tile(Box.Lo.X-Pad),Y0=Tile(Box.Lo.Y-Pad);
                        const int X1=Tile(Box.Hi.X+Pad),Y1=Tile(Box.Hi.Y+Pad);
                        // An exactly grid-aligned wall belongs to only one half-space.
                        if(Face>=3 && Box.Lo.X==Box.Hi.X) X0=Tile(Box.Lo.X);
                        if(Face>=3 && Box.Lo.Y==Box.Hi.Y) Y0=Tile(Box.Lo.Y);
                        for(int Y=Y0;Y<=Y1;++Y) for(int X=X0;X<=X1;++X)
                        {
                            const auto Cell=Origin(X,Y);
                            if(!Cut.Touches(Cell,Data.Step))continue;
                            const auto Diag=[&](FVector2f P){return (P.X-Cell.X)+(P.Y-Cell.Y)-Data.Step;};
                            const float D0=Diag(Cut.A),D1=Diag(Cut.B),D2=Diag(Cut.C),D3=Diag(Cut.D);
                            const float Low=FMath::Min(FMath::Min(D0,D1),FMath::Min(D2,D3));
                            const float High=FMath::Max(FMath::Max(D0,D1),FMath::Max(D2,D3));
                            if(Low<=Pad && !Push(Face,Cell,Data.Step,Plane(X,Y,false)))return false;
                            if(High>=-Pad && !(Face>=3 && Low==0.f && High==0.f) &&
                               !Push(Face,Cell,-Data.Step,Plane(X,Y,true)))return false;
                        }
                    }
                }
            }
        }
        return true;
    }

    bool Build(FString& Problem)
    {
        if(Data.Side<2 || Data.Side>385 || Data.Heights.Num()!=Data.Side*Data.Side ||
           !FMath::IsFinite(Data.Step)|| Data.Step<1 || Data.Step>10000)
        {
            Problem=TEXT("路网高度场尺寸不合法");
            return false;
        }
        Span=.5f*(Data.Side-1)*Data.Step;
        for (float Z:Data.Heights)
        {
            if(!FMath::IsFinite(Z) || FMath::Abs(Z)>1.e7f)
            {
                Problem=TEXT("路网高度场不合法");
                return false;
            }
            MinZ=FMath::Min(MinZ,Z);
            MaxZ=FMath::Max(MaxZ,Z);
        }
        int64 Total=0;
        for(const auto& Batch:Data.Batches)
        {
            if(Batch.Patches.IsEmpty())continue;
            if(!IsValid(Batch.Material)) {Problem=TEXT("缺少道路材质");return false;}
            Total+=Batch.Patches.Num();
            if(Total>65536 || Batch.Surface<0 || Batch.Surface>2 || Batch.Patches.ContainsByPredicate(
                [](const FPatch& P){return !Check(P);}))
            {
                Problem=TEXT("道路拼片无效或数量过多");
                return false;
            }
        }
        // Limit the difference from an exact bed plane to 0.6 cm even in
        // the budget fallback, well below the 1.5 cm road surface offset.
        if(!PackBatches(.0005f) && !PackBatches(.6f))
        {
            Problem=TEXT("路网过于密集，请减小范围或简化曲线");
            return false;
        }
        return true;
    }
};

struct FRun
{
    FDreamPipelineGPU Program;
    TWeakObjectPtr<UDreamTriangleMeshComponent> Mesh;
    FXxHash64 Signature;

    ~FRun()
    {
        if(IsGarbageCollecting() || IsEngineExitRequested())return;
        if(auto* C=Mesh.Get(); C && IsValid(C->GetOwner()) && !C->GetOwner()->IsActorBeingDestroyed())
        {
            // DestroyComponent only marks a UObject as garbage. Keeping its
            // source until the next GC would pin every discarded preview's
            // GPU buffers during a drag. Render commands and the old proxy
            // each own a copy, so dropping the game-thread reference is safe.
            if(C->IsRegistered()) C->UnregisterComponent();
            C->SetMeshSource(nullptr,FDreamTriangleMeshOutputDecl{},0,0,FBox(ForceInit));
            C->DestroyComponent();
        }
    }

    void Publish(AActor& Terrain,const FWork& Work)
    {
        const auto& Plan=*Program.GetPlan();
        auto* C=NewObject<UDreamTriangleMeshComponent>(&Terrain,NAME_None,ComponentFlags);
        C->SetupAttachment(Terrain.GetRootComponent());
        C->SetMaterial(0,Work.Material);
        C->SetMeshSource(Program.GetRenderState(),Plan.TriangleMeshOutputs[0],7*JobsPerRun,15*JobsPerRun,
                         Work.Bounds.ExpandBy(1.));
        C->ComponentTags.Add(TEXT("DreamMapRoadMesh"));
        C->ComponentTags.Add(Work.Surface==0 ? TEXT("Deck") : Work.Surface==1 ? TEXT("Junction") : TEXT("Kerb"));
        C->ComponentTags.Add(FName(*FString::Printf(TEXT("RoadStyle.%d"),Work.Style)));
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetCanEverAffectNavigation(false);
        C->SetGenerateOverlapEvents(false);
#if WITH_EDITOR
        C->bSelectable=false;
#endif
        Mesh=C;
        C->RegisterComponent();
    }
};

class FDisplay final : public IDisplay
{
public:
    TWeakObjectPtr<AActor> Owner;
    TArray<TSharedPtr<FRun>> Runs;

    bool Build(AActor& Terrain,const FSurvey& Survey,const FDisplay* Previous,FString& Problem)
    {
        if(!Terrain.GetWorld() || !Terrain.GetRootComponent() || Terrain.IsActorBeingDestroyed() ||
           Terrain.GetWorld()->bIsTearingDown || !GDynamicRHI || !FApp::CanEverRender())
        {
            Problem=TEXT("路网需要可渲染的地形");
            return false;
        }
        FSchedule Schedule(Survey);
        if(!Schedule.Build(Problem))return false;
        Owner=&Terrain;
        if(Schedule.Runs.IsEmpty())return true;
        FDreamPipelineGPU Program;
        if(!Program.LoadSharedFile(DreamCompute::Sources::Resolve(TEXT("plugin:RoadMesh.dcomp")),Problem))return false;
        if(!VerifyContract(*Program.GetPlan()))
        {
            Problem=TEXT("RoadMesh.dcomp 与当前路网版本不匹配");
            return false;
        }
        TArray<FDreamPipelineCall> Calls;
        Calls.Reserve(Schedule.Runs.Num());
        TSet<const FRun*> Used;
        for(const FWork& Chunk:Schedule.Runs)
        {
            const FXxHash64 Hash=Chunk.Signature();
            if(Previous)
            {
                const auto* Shared=Previous->Runs.FindByPredicate([&](const auto& Old){
                    const auto* C=Old->Mesh.Get();
                    return !Used.Contains(Old.Get()) && C && C->IsRegistered() && C->GetMaterial(0)==Chunk.Material &&
                        Old->Signature==Hash && Old->Program.GetPlan()->ProgramHash==Program.GetPlan()->ProgramHash;
                });
                if(Shared)
                {
                    Used.Add(Shared->Get());
                    Runs.Add(*Shared);
                    continue;
                }
            }
            auto New=MakeShared<FRun>();
            New->Signature=Hash;
            New->Program=Program.CreateInstance();
            Calls.Emplace(New->Program,Chunk.Prepare());
            Runs.Add(New);
        }
        if(!FDreamPipelineGPU::ExecuteTogether(MoveTemp(Calls),Problem))return false;
        for(int I=0;I<Runs.Num();++I)
            if(!Runs[I]->Mesh.IsValid()) Runs[I]->Publish(Terrain,Schedule.Runs[I]);
        return true;
    }
};

class FProvider final : public IProvider
{
    mutable TArray<TWeakPtr<FDisplay>> Active;
public:
    TSharedPtr<IDisplay> Create(AActor& Terrain,const FSurvey& Data,FString& Problem) const override
    {
        check(IsInGameThread());
        TSharedPtr<FDisplay> Prior;
        Active.RemoveAllSwap([&](const auto& Weak) {
            const auto Old=Weak.Pin();
            if(!Old || !Old->Owner.IsValid())return true;
            if(Old->Owner.Get()==&Terrain) Prior=Old;
            return false;
        });
        auto Out=MakeShared<FDisplay>();
        if(!Out->Build(Terrain,Data,Prior.Get(),Problem))return nullptr;
        if(Prior) Active.RemoveAllSwap([&](const auto& Ref){return Ref.Pin()==Prior;});
        Active.Add(Out);
        return Out;
    }
};

static FProvider Provider;
void Register() { IModularFeatures::Get().RegisterModularFeature(FProvider::Feature(),&Provider); }
void Unregister() { IModularFeatures::Get().UnregisterModularFeature(FProvider::Feature(),&Provider); }

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
namespace QA
{
struct FSnapshot
{
    TArray<FVector4f> P,N;
    TArray<uint32> Indices;
    bool Read(const FRun& Run,FString& Error)
    {
        const auto ReadBuffer=[&](FName Key,auto& Values){
            TArray<uint8> Bytes;
            if (!Run.Program.SnapshotSync(Key,Bytes,Error)) return false;
            const int32 Stride=sizeof(Values[0]);
            if (Bytes.IsEmpty() || Bytes.Num()%Stride) return false;
            Values.SetNumUninitialized(Bytes.Num()/Stride);
            FMemory::Memcpy(Values.GetData(),Bytes.GetData(),Bytes.Num());
            return true;
        };
        TArray<uint32> Used;
        if(!ReadBuffer(TEXT("IndexCount"),Used) || !ReadBuffer(TEXT("Indices"),Indices) ||
           !ReadBuffer(TEXT("Positions"),P) || !ReadBuffer(TEXT("Normals"),N))return false;
        auto* Mesh=Run.Mesh.Get();
        if(!Mesh || !Mesh->IsRegistered() || Mesh->GetCollisionEnabled()!=ECollisionEnabled::NoCollision ||
           !Mesh->HasAllFlags(ComponentFlags) || !Mesh->ComponentHasTag(TEXT("DreamMapRoadMesh")))return false;
        auto Draw=Mesh->InspectDrawArgs();
        if(Used[0]>uint32(Indices.Num()) || !Used[0] || Used[0]%3u || Draw.Num()!=5 || Draw[0]!=int32(Used[0]))
        {
            Error=TEXT("GPU table and indirect draw disagree");
            return false;
        }
        Indices.SetNum(int32(Used[0]));
        return P.Num()==N.Num();
    }
    bool ContainsXY(float X,float Y) const
    {
        for(uint32 V:Indices)
            if(P.IsValidIndex(int32(V)) && FMath::Abs(P[V].X-X)<.01f && FMath::Abs(P[V].Y-Y)<.01f)return true;
        return false;
    }
};

// Reference interpolation uses the grid diagonal shared by DreamGeology.
static double Bed(const FSurvey& Data,FVector P)
{
    const double X=P.X/Data.Step+.5*(Data.Side-1),Y=P.Y/Data.Step+.5*(Data.Side-1);
    const int I=FMath::Clamp(FMath::FloorToInt(X),0,Data.Side-2);
    const int J=FMath::Clamp(FMath::FloorToInt(Y),0,Data.Side-2);
    const int K=I+J*Data.Side;
    const double U=X-I,V=Y-J;
    if(U+V<=1.)return Data.Heights[K]*(1.-U-V)+Data.Heights[K+1]*U+Data.Heights[K+Data.Side]*V;
    return Data.Heights[K+Data.Side+1]*(U+V-1.)+Data.Heights[K+1]*(1.-V)+Data.Heights[K+Data.Side]*(1.-U);
}

static FPatch Piece(int Kind,FVector A,FVector B,FVector C,FVector D=FVector::ZeroVector)
{
    FPatch P;
    P.A=A;P.B=B;P.C=C;P.D=D;P.Kind=Kind;
    P.UV[0]=XY(A)*.01f;P.UV[1]=XY(B)*.01f;P.UV[2]=XY(C)*.01f;P.UV[3]=XY(D)*.01f;
    return P;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadMeshGPU,"DreamWorkshop.Roads.MeshGPU",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter|EAutomationTestFlags::NonNullRHI)
bool FRoadMeshGPU::RunTest(const FString&)
{
    auto* World=GEditor && !GEditor->PlayWorld?GEditor->GetEditorWorldContext().World():nullptr;
    if(!TestNotNull(TEXT("World"),World)||!TestNotNull(TEXT("Road provider"),IProvider::Get()))return false;
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags=RF_Transient;
    auto* Terrain=World->SpawnActor<AActor>(AActor::StaticClass(),FTransform::Identity,Spawn);
    if(!TestNotNull(TEXT("Transient road host"),Terrain))return false;
    ON_SCOPE_EXIT{Terrain->Destroy();};
    Terrain->SetRootComponent(NewObject<USceneComponent>(Terrain,NAME_None,RF_Transient));
    Terrain->GetRootComponent()->RegisterComponent();
    FSurvey S;
    S.Side=41; S.Step=75.f; S.bPreview=true;
    for(int Y=-20;Y<=20;Y++) for(int X=-20;X<=20;X++)
        S.Heights.Add(.24f*X*S.Step+.07f*Y*S.Step+17.f*FMath::Sin(.47f*X+.39f*Y));
    S.Batches.SetNum(3);
    for(int I=0;I<3;++I)
    {
        S.Batches[I].Material=UMaterial::GetDefaultMaterial(MD_Surface);
        S.Batches[I].Surface=I;
    }
    // Clockwise deck, counter-clockwise infill, capped deck and a concave
    // corner whose quadratic control is the centre of its junction fan.
    auto& Deck=S.Batches[0].Patches;
    Deck.Add(QA::Piece(1,{-690,-410,0},{-690,-56,0},{225,-56,0},{225,-410,0}));
    Deck.Add(QA::Piece(0,{335,-399,0},{629,-236,0},{460,-19,0}));
    Deck.Add(QA::Piece(5,{-960,112,0},{-730,112,0},{-730,490,0},{-960,490,0}));
    const auto Sector=QA::Piece(3,{0,0,0},{450,0,0},{0,0,0},{0,450,0});
    S.Batches[1].Patches.Add(Sector);
    auto& Kerbs=S.Batches[2].Patches;
    auto Bend=QA::Piece(4,{450,0,0},{0,0,0},{0,450,0});
    Bend.Width=-26.f; Bend.Height=9.f;
    Kerbs.Add(Bend);
    auto Straight=QA::Piece(2,{450,0,0},{450,26,0},{900,26,0},{900,0,0});
    Straight.Width=26.f; Straight.Height=9.f;
    Kerbs.Add(Straight);
    FString Why;
    FDisplay Preview;
    if(!Preview.Build(*Terrain,S,nullptr,Why)){AddError(Why);return false;}
    if(!TestEqual(TEXT("Independent deck, crossing and kerb streams"),Preview.Runs.Num(),3))return false;
    QA::FSnapshot Streams[3];
    double Area[3]={},Error=0.,MaxKerb=-1.e9,MinKerb=1.e9;
    int32 Total=0,Walls=0;
    for(int Batch=0;Batch<3;++Batch)
    {
        auto& Snapshot=Streams[Batch];
        if(!Snapshot.Read(*Preview.Runs[Batch],Why))
        {
            AddError(FString::Printf(TEXT("Cannot inspect batch %d: %s"),Batch,*Why));return false;
        }
        Total+=Snapshot.Indices.Num();
        for(int J=0;J<Snapshot.Indices.Num();J+=3)
        {
            FVector Points[3],Normal=FVector::ZeroVector;
            double Offsets[3];
            for(int V=0;V<3;++V)
            {
                const int32 Id=int32(Snapshot.Indices[J+V]);
                if(!Snapshot.P.IsValidIndex(Id) || Snapshot.P[Id].ContainsNaN() || Snapshot.N[Id].ContainsNaN())
                { AddError(TEXT("Invalid vertex index or nonfinite attribute"));return false; }
                const FVector4f P=Snapshot.P[Id],N=Snapshot.N[Id];
                const FVector Face(N.X,N.Y,N.Z);
                if(!FMath::IsNearlyEqual(Face.SquaredLength(),1.,.0003))
                { AddError(TEXT("Normal is not unit length"));return false; }
                Points[V]=FVector(P.X,P.Y,P.Z);
                Normal+=Face;
                Offsets[V]=P.Z-QA::Bed(S,Points[V]);
                if(Batch<2 && Face.Z>.1 && (FMath::Abs(P.W-.01f*P.X)>.0001f || FMath::Abs(N.W-.01f*P.Y)>.0001f))
                { AddError(TEXT("Metre chart lost at a clipped vertex"));return false; }
                if(Batch==2)
                {
                    MaxKerb=FMath::Max(MaxKerb,Offsets[V]);
                    MinKerb=FMath::Min(MinKerb,Offsets[V]);
                }
            }
            const auto Cross=(Points[1]-Points[0])^(Points[2]-Points[0]);
            if ((Cross|Normal)>.0001)
            { AddError(TEXT("Winding is not clockwise with respect to the surface normal"));return false; }
            Area[Batch]+=FMath::Abs(Cross.Z)*.5;
            if(Batch<2 && FMath::Abs(Cross.Z)>.01)
                for(double H:Offsets)Error=FMath::Max(Error,FMath::Abs(H-1.5));
            if(Batch==2 && FMath::Abs(Normal.Z)<.001)++Walls;
        }
    }
    const double Expected=915.*354.+.5*(294.*380.-163.*125.)+230.*378.;
    const int32 Steps=Intervals(Sector);
    const double Fan=450.*450.*(1./6.+1./(3.*Steps*Steps));
    AddInfo(FString::Printf(TEXT("Road GPU: %d indices, %.3f cm2 deck, %.3f cm2 fan (%d intervals), max bed error %.6f cm, %d wall faces"),
        Total,Area[0],Area[1],Steps,Error,Walls));
    TestTrue(TEXT("Area preserved without doubled patches"),FMath::Abs(Area[0]-Expected)<2. && FMath::Abs(Area[1]-Fan)<1.);
    TestTrue(TEXT("Deck conforms to a folded 24 percent grade"),Error<.005 && Total>800);
    TestTrue(TEXT("Raised kerbs have sunk, nondegenerate sidewalls"),Walls>=2*Steps &&
        FMath::IsNearlyEqual(MaxKerb,10.5,.01) && FMath::IsNearlyEqual(MinKerb,-3.5,.01));
    for(int J=0;J<=Steps;++J)
    {
        const float T=float(J)/Steps;
        const float X=450.f*(1-T)*(1-T),Y=450.f*T*T;
        if(!Streams[1].ContainsXY(X,Y)||!Streams[2].ContainsXY(X,Y))
        {AddError(TEXT("Fan and curved kerb do not share all arc stations"));return false;}
    }
    FDisplay Commit;
    S.bPreview=false;
    S.Batches[0].Patches[0].A.X-=23.;
    if(!Commit.Build(*Terrain,S,&Preview,Why)){AddError(Why);return false;}
    TestTrue(TEXT("Only the moved deck is re-dispatched"),
        Commit.Runs.Num()==3 && Commit.Runs[0]!=Preview.Runs[0] &&
        Commit.Runs[1]==Preview.Runs[1] && Commit.Runs[2]==Preview.Runs[2]);
    auto Old=Preview.Runs[0]->Mesh;
    Preview.Runs.Reset();
    TestTrue(TEXT("Superseded preview is removed"),!Old.IsValid()||!Old->IsRegistered());
    if(auto* Pending=Old.Get(true))
        TestFalse(TEXT("Retired component releases buffers before garbage collection"),
            Pending->GetMeshSource().State.IsValid());
    FDisplay Invalid;
    S.Heights.Pop();
    TestTrue(TEXT("Invalid input leaves the last good draw untouched"),
        !Invalid.Build(*Terrain,S,&Commit,Why) && Commit.Runs[0]->Mesh->IsRegistered());
    S.Heights.Init(0.f,S.Side*S.Side);
    S.Batches.SetNum(1);
    auto& Tight=S.Batches[0];
    Tight.Surface=2;
    Tight.Patches.Reset();
    // Mirror a 152-degree turn. At the endpoints a local curvature bound
    // would allow the full 40 cm kerb to cross the axis by nearly 14 cm.
    for (double Side:{-1.,1.})
    {
        const double Centre=Side*160.;
        auto Edge=QA::Piece(4,{Centre+Side*25.,100,0},{Centre,0,0},{Centre-Side*25.,100,0});
        Edge.Width=float(-Side*40.); Edge.Height=8.f;
        for(int K=0;K<3;++K)Edge.UV[K]=FVector2f(float(K),0.f);
        Tight.Patches.Add(Edge);
    }
    FDisplay Hairpins;
    if(!Hairpins.Build(*Terrain,S,nullptr,Why)){AddError(Why);return false;}
    QA::FSnapshot Sharp;
    if(Hairpins.Runs.Num()!=1 || !Sharp.Read(*Hairpins.Runs[0],Why))
    {AddError(TEXT("No draw for the mirrored tight turns"));return false;}
    for(uint32 Id:Sharp.Indices)
    {
        if(!Sharp.P.IsValidIndex(int32(Id))){AddError(TEXT("Bad sharp turn index"));return false;}
        const auto P=Sharp.P[Id];
        if(P.ContainsNaN() || (FMath::Abs(P.X)-160.f)*(P.W-1.f)>.001f)
        {AddError(TEXT("A kerb crossed the symmetry axis of its sharp bend"));return false;}
    }
    for(float Side:{-1.f,1.f})
        TestTrue(TEXT("Mirrored widths retain 86 percent of available space"),
            Sharp.ContainsXY(Side*163.5f,105.375f) && Sharp.ContainsXY(Side*156.5f,105.375f));
    Tight.Surface=0;
    auto& Many=S.Batches[0].Patches;
    Many.Reset();
    for(int J=0;J<PiecesPerRun+1;++J)
    {
        const double X=(J%32)*30.-950,Y=(J/32)*30.-950;
        Many.Add(QA::Piece(1,{X,Y,0},{X+29,Y,0},{X+29,Y+29,0},{X,Y+29,0}));
    }
    FDisplay Large;
    if(!Large.Build(*Terrain,S,nullptr,Why)){AddError(Why);return false;}
    if(!TestEqual(TEXT("Oversized batch split safely"),Large.Runs.Num(),2))return false;
    QA::FSnapshot Tail;
    if(!Tail.Read(*Large.Runs.Last(),Why)){AddError(Why);return false;}
    TestEqual(TEXT("Last partial batch draws just one quad"),Tail.Indices.Num(),6);
    Commit.Runs.Reset();
    Hairpins.Runs.Reset();
    Large.Runs.Reset();

    // Each straight kerb uses five jobs. This crosses the job ceiling in
    // the middle of a section, before we hit the source patch ceiling.
    S.Batches[0].Surface=2;
    Many.Reset();
    constexpr int KerbCount=JobsPerRun/5+2;
    for(int J=0;J<KerbCount;++J)
    {
        const double X=(J%21)*60.-650,Y=(J/21)*60.-650;
        auto Edge=QA::Piece(2,{X,Y,0},{X,Y+8,0},{X+44,Y+8,0},{X+44,Y,0});
        Edge.Height=6.f;Edge.Width=8.f;
        Many.Add(Edge);
    }
    auto Redraw=[&](){return StaticCastSharedPtr<FDisplay>(Provider.Create(*Terrain,S,Why));};
    S.bPreview=true;
    auto Live=Redraw();
    if(!Live || Live->Runs.Num()!=2 || !Tail.Read(*Live->Runs.Last(),Why))
    {AddError(TEXT("Cannot draw kerb crossing the dispatch boundary ")+Why);return false;}
    TestEqual(TEXT("All remaining kerb faces survive the split"),Tail.Indices.Num(),6*(KerbCount*5-JobsPerRun));
    const auto* Stable=Live->Runs[1].Get();
    constexpr int DragSteps=8;
    for(int Edit=0;Edit<DragSteps;++Edit)
    {
        auto Retired=Live->Runs[0]->Mesh;
        Many[0].A.X-=1.;Many[0].B.X-=1.;
        Live=Redraw();
        if(!Live || Live->Runs.Num()!=2 || Live->Runs[1].Get()!=Stable)
        {AddError(TEXT("Dragging a single kerb disturbed an untouched batch"));return false;}
        if(auto* Pending=Retired.Get(true); Pending && (Pending->IsRegistered() || Pending->GetMeshSource().State))
        {AddError(TEXT("An old drag preview still owns GPU buffers"));return false;}
    }
    // Reject a budget overflow during scheduling, without ever dispatching
    // those 129 runs or disturbing the current preview.
    Many.SetNum(1);
    const FBatch One=S.Batches[0];
    S.Batches.Init(One,RunLimit+1);
    const bool Refused=!Redraw() && !Why.IsEmpty();
    TestTrue(TEXT("Over-budget edit preserves the active draw"),Refused && Live->Runs[0]->Mesh.IsValid() &&
        Live->Runs[0]->Mesh->IsRegistered() && Live->Runs[1].Get()==Stable);
    AddInfo(FString::Printf(TEXT("Road cache: %d kerbs, %d tail indices, %d retired previews, %d-run overflow rejected=%d"),
        KerbCount,Tail.Indices.Num(),DragSteps,RunLimit+1,int(Refused)));
    return true;
}
#endif
} // namespace DreamRoadMesh
#endif
