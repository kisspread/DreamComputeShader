#include "DreamTownTraffic.h"
#include "DreamMedievalTown.h"
#include "EngineUtils.h"

namespace
{
const FName StatusChannel(TEXT("Status"));
uint32 Value(const TMap<FName,double>& Parameters,FName Name) { return uint32(Parameters.FindRef(Name)); }
}

ADreamTownTraffic::ADreamTownTraffic()
{
    PipelineFile=TEXT("plugin:Villagers.dcomp");
    LocalBoundsExtent=FVector(4900,4900,1900);
}

bool ADreamTownTraffic::GatherSceneInputs(const FDreamPipelinePlan& Plan, FDreamPipelineInvocation& Call, bool bFull, FString& Error)
{
    if (!IsValid(Town) || Town->GetWorld()!=GetWorld())
    {
        Town=nullptr;
        for (TActorIterator<ADreamMedievalTown> It(GetWorld()); It; ++It) { Town=*It; break; }
    }
    if (CachedTown.Get()!=Town)
    {
        if (CachedTown.IsValid()) RemoveTickPrerequisiteActor(CachedTown.Get());
        CachedTown=Town;
        if (Town) AddTickPrerequisiteActor(Town);
        ObservedRevision=INDEX_NONE;
    }
    if (!Town) { Error=TEXT("Market traffic requires a town in this world."); return false; }
    if (!GetActorTransform().Equals(Town->GetActorTransform())) SetActorTransform(Town->GetActorTransform());
    const int32 Revision=Town->GetRoadRevision();
    const bool bNewGraph=Revision!=ObservedRevision;
    if (!bFull && !bNewGraph) return true;
    const auto* Resource=Plan.FindResource(TEXT("Routes"));
    if (!Resource || Resource->Stride!=sizeof(FTownTrafficNode) || Resource->Life!=EDreamResourceLife::Input)
    { Error=TEXT("Villager pipeline needs a Routes input matching FTownTrafficNode."); return false; }
    if (bNewGraph)
    {
        FTownTrafficRoutes Next;
        FString RouteError;
        if (!Next.Build(Town->GetRoadNetwork(),RouteError) || Next.Nodes.Num()>Resource->Capacity)
        {
            // A demolished or over-capacity graph must never leave walkers using obsolete bridge edges.
            Next=FTownTrafficRoutes();
            Notice=RouteError.IsEmpty()?TEXT("Crowd waiting: road graph exceeds the route buffer."):RouteError;
        }
        else Notice.Reset();
        Roads=MoveTemp(Next); ObservedRevision=Revision; ++PublishedVersion; ++RouteBuilds;
        MarketDistanceCm=Roads.MarketDistance();
    }
    if (Roads.Nodes.Num()>Resource->Capacity) {Error=TEXT("The reloaded route input is smaller than the town graph."); return false;}
    if (!Roads.Nodes.IsEmpty())
    {
        auto& Up=Call.Uploads.AddDefaulted_GetRef();
        Up.Name=TEXT("Routes");
        Up.Bytes.Append(reinterpret_cast<const uint8*>(Roads.Nodes.GetData()), Roads.Nodes.Num()*sizeof(FTownTrafficNode));
    }
    auto Supply=[&](FName Key,double Number){ Parameters.Add(Key,Number); Call.Scalars.Add(Key,Number); };
    Supply(TEXT("RouteCount"),Roads.Nodes.Num());
    Supply(TEXT("RouteVersion"),PublishedVersion);
    Supply(TEXT("WestMarket"),Roads.WestMarket);
    Supply(TEXT("EastMarket"),Roads.EastMarket);
    Call.Changed.Add(TEXT("Routes"));
    if (bFull) { LastIssued=LastRetiredCount=0; RefusedRecruits=0; }
    RequestStatus();
    return true;
}

bool ADreamTownTraffic::PickPending() const { return PickAcknowledged!=Value(Parameters,TEXT("PickSerial")); }
void ADreamTownTraffic::RequestStatus()
{
    // Also works when a caller issues a command and manually steps before the next actor tick.
    bRequestStatus=!RequestNextEvents(StatusChannel);
}
void ADreamTownTraffic::Pick(bool bCycle,FVector2D XY)
{
    Parameters.Add(TEXT("PickMode"),bCycle?1:0);
    Parameters.Add(TEXT("PickX"),XY.X); Parameters.Add(TEXT("PickY"),XY.Y);
    Parameters.Add(TEXT("PickSerial"),Value(Parameters,TEXT("PickSerial"))+1u);
    RequestStatus(); Notice.Reset();
}
void ADreamTownTraffic::PickVillager(FVector2D XY) { if (!XY.ContainsNaN()) Pick(false,XY); }
void ADreamTownTraffic::PickFromView(FVector Origin,FVector Direction)
{
    const FVector O=GetActorTransform().InverseTransformPosition(Origin);
    const FVector D=GetActorTransform().InverseTransformVector(Direction).GetSafeNormal();
    if (O.ContainsNaN() || D.ContainsNaN() || D.IsNearlyZero()) return;
    Pick(false,FVector2D(O));
    Parameters.Add(TEXT("PickMode"),2); Parameters.Add(TEXT("PickZ"),O.Z);
    Parameters.Add(TEXT("PickDX"),D.X); Parameters.Add(TEXT("PickDY"),D.Y); Parameters.Add(TEXT("PickDZ"),D.Z);
}
void ADreamTownTraffic::PickNextVillager() { Pick(true,FVector2D::ZeroVector); }
void ADreamTownTraffic::RecruitVillagers(int32 Count)
{
    if (Count<=0) return;
    Parameters.Add(TEXT("RecruitTotal"),Value(Parameters,TEXT("RecruitTotal"))+uint32(FMath::Min(10000,Count)));
    RequestStatus(); Notice.Reset();
}
bool ADreamTownTraffic::RetireTracked()
{
    if (TrackedId==0 || PickPending()) { Notice=TEXT("Select a villager first."); return false; }
    Parameters.Add(TEXT("RetireId"),uint32(TrackedId));
    Parameters.Add(TEXT("RetireTotal"),Value(Parameters,TEXT("RetireTotal"))+1u);
    RequestStatus(); Notice.Reset(); return true;
}
bool ADreamTownTraffic::CrossingOpen(int32 Id) const
{
    return Town && Town->Strokes.ContainsByPredicate([Id](const FTownStroke& S){return S.Id==Id && S.Brush==ETownBrush::Road;});
}
bool ADreamTownTraffic::SetCrossing(int32 Id,bool bOpen)
{
    if (!Town || (Id!=10 && Id!=11)) return false;
    if (!Town->SetMarketBridgeOpen(Id,bOpen)) { Notice=Town->BrushMessage; return false; }
    Notice.Reset(); return UpdateInputs();
}
bool ADreamTownTraffic::RestartTraffic(int32 People,bool bCrowded)
{
    Parameters.Add(TEXT("InitialPopulation"),FMath::Clamp(People,0,10000));
    Parameters.Add(TEXT("CrowdPattern"),bCrowded?1:0);
    for (FName Key:{FName(TEXT("PickSerial")),FName(TEXT("RetireId")),FName(TEXT("RetireTotal")),FName(TEXT("RecruitTotal"))})
        Parameters.Add(Key,0);
    TrackedId=0; PopulationCount=0; RefusedRecruits=0; PickAcknowledged=0; LastIssued=0; LastRetiredCount=0;
    LastReceived=ReceivedPackets; bRequestStatus=true; Notice.Reset();
    return ResetPipeline();
}

void ADreamTownTraffic::ReadStatus()
{
    if (LastReceived==ReceivedPackets) return;
    LastReceived=ReceivedPackets;
    if (LastPacket.Channel!=StatusChannel) return;
    if (!LastPacket.Error.IsEmpty()) {Notice=LastPacket.Error; bRequestStatus=true; return;}
    if (LastPacket.Count!=1 || LastPacket.Bytes.Num()!=48) {bRequestStatus=true; return;}
    uint32 Words[8];
    FMemory::Memcpy(Words,LastPacket.Bytes.GetData(),sizeof(Words));
    if (Words[2]!=Value(Parameters,TEXT("PickSerial"))) return; // a newer click is already in flight
    if (Words[5]<LastIssued || Words[6]<LastRetiredCount || Words[7]<uint32(RefusedRecruits)) return;
    LastIssued=Words[5]; LastRetiredCount=Words[6];
    PickAcknowledged=Words[2]; TrackedId=Words[0]; PopulationCount=int32(Words[4]);
    if (int64(Words[7])>RefusedRecruits) Notice=TEXT("Market population limit reached.");
    RefusedRecruits=Words[7];
}
void ADreamTownTraffic::Tick(float Delta)
{
    ReadStatus();
    if (bRequestStatus && RequestNextEvents(StatusChannel)) bRequestStatus=false;
    Super::Tick(Delta);
}
