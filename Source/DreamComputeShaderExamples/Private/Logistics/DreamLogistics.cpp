#include "DreamLogistics.h"
#include "DreamPipelineGPU.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

namespace DreamLogistics
{
void FNetwork::Reset(int32 Sites)
{
    check(Sites>=1 && Sites<=MaxSites);
    Phase=0;
    Slots=24;
    CutCircuit=MaxSites;
    bCollect=bPump=true;
    Stock.SetNumUninitialized(Sites);
    Routes.SetNumUninitialized(Sites);
    Orders.Init({},Sites);
    for(int32 I=0;I<Sites;++I)
    {
        const uint32 K=uint32(I);
        // One directed ring, including the links across power circuit boundaries.
        Routes[I]={(K+1)%uint32(Sites),uint32((I+Sites-1)%Sites),8u+(K*7u)%17u,(K*3u+1u)%4u};
        Stock[I]={1260u+(K*83u)%1001u,0,0,0,0,0,0,0};
    }
}

void FNetwork::Step()
{
    // Reserve using only the opening balances. A full destination offers no
    // room until the next quantum, even if it also consumes goods this tick.
    for(int32 Base=0;Base<Num();Base+=CircuitWidth)
    {
        uint32 Remaining=uint32(Base/CircuitWidth)==CutCircuit ? 0 : FMath::Min(Slots,uint32(CircuitWidth));
        for(uint32 J=0;J<CircuitWidth;++J)
        {
            const int32 I=Base+int32((Phase+J)&31u);
            if(I>=Num()) continue;
            FOrder& O=Orders[I];
            O={};
            if (!Remaining) continue;
            const FRoute& R=Routes[I];
            const FSite& S=Stock[I];
            const FSite& D=Stock[R.Next];
            O.Pump=bPump ? FMath::Min(CapacityL-D.Water,R.PumpLiters) : 0;
            const bool Supply=((Phase+R.Phase)&3u)!=3u;
            if((S.Belt!=0 || Supply) && ((S.Belt&128u)==0 || D.Empty<BinCapacity))
                O.Advance=1u | ((S.Belt>>7u)<<1u); // bit 0 moves, bit 1 delivers a can
            O.Fill=(S.Empty>0 && S.Water>=DoseL && S.Full<BinCapacity);
            O.Ship=(bCollect && (Phase&1u)==0 && S.Full>0);
            if(O.Any()) --Remaining;
        }
    }
    // Accepted transfers are frozen, so each destination owns all its writes.
    for(int32 I=0;I<Num();++I)
    {
        const FRoute& R=Routes[I];
        const FOrder& In=Orders[R.Previous];
        const FOrder& Out=Orders[I];
        FSite& S=Stock[I];
        const uint32 Feed=Out.Advance && ((Phase+R.Phase)&3u)!=3u;
        S.Water=S.Water+In.Pump-DoseL*Out.Fill;
        S.Empty=S.Empty+(In.Advance>>1u)-Out.Fill;
        if(Out.Advance) S.Belt=((S.Belt<<1u)&255u)|Feed;
        S.Full=S.Full+Out.Fill-Out.Ship;
        S.Drawn+=Out.Pump;
        S.Blanks+=Feed;
        S.Shipped+=Out.Ship;
        S.Powered+=Out.Any();
    }
    ++Phase;
}

FBalance FNetwork::Balance() const
{
    FBalance B;
    for(const FSite& S:Stock)
    {
        const int64 Packaged=int64(S.Full)+S.Shipped;
        B.Liters+=int64(S.Water)+Packaged*DoseL-S.Drawn;
        B.Cans+=int64(S.Empty)+FPlatformMath::CountBits64(uint64(S.Belt))+Packaged-S.Blanks;
        B.Collected+=S.Shipped;
        B.PowerTicks+=S.Powered;
    }
    return B;
}

uint64 FNetwork::Checksum() const
{
    // The clock can advance during a total outage without changing the inventory.
    uint64 Hash=14695981039346656037ull;
    for (const FSite& S:Stock)
    {
        const auto* Ptr=reinterpret_cast<const uint8*>(&S);
        for (int32 I=0;I<int32(sizeof(FSite));++I)
            Hash=(Hash^Ptr[I])*1099511628211ull;
    }
    return Hash;
}

bool FNetwork::InitGPU(FDreamPipelineGPU& GPU,FString& Error) const
{
    const auto Plugin=IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if(!Plugin || !Num()) { Error=TEXT("Missing DCS or empty network"); return false; }
    if(!GPU.LoadSharedFile(Plugin->GetBaseDir()/TEXT("DreamSource/Compute/Logistics/Logistics.dcomp"),Error,1,true)) return false;
    FDreamPipelineInvocation Init;
    Init.Trigger=TEXT("seed");
    auto Upload=[&](const TCHAR* Name,const void* Data,int32 Size)
    {
        auto& U=Init.Uploads.AddDefaulted_GetRef();
        U.Name=Name;
        U.Bytes.Append(static_cast<const uint8*>(Data),Size);
    };
    Upload(TEXT("Nodes"),Stock.GetData(),Num()*sizeof(FSite));
    Upload(TEXT("Links"),Routes.GetData(),Num()*sizeof(FRoute));
    Upload(TEXT("Epoch"),&Phase,sizeof(Phase));
    TArray<FDreamPipelineInvocation> Batch;
    Batch.Add(MoveTemp(Init));
    return GPU.ExecuteBatch(MoveTemp(Batch),Error);
}

bool FNetwork::StepGPU(FDreamPipelineGPU& GPU,FString& Error) const
{
    FDreamPipelineInvocation Call;
    Call.Trigger=TEXT("tick");
    Call.Spans.Add(TEXT("Sites"),FIntPoint(0,Num()));
    Call.Scalars.Add(TEXT("Slots"),FMath::Min(Slots,32u));
    Call.Scalars.Add(TEXT("ExportOn"),uint32(bCollect));
    Call.Scalars.Add(TEXT("PumpsOn"),uint32(bPump));
    Call.Scalars.Add(TEXT("Cut"),CutCircuit);
    return GPU.Execute(Call,Error);
}

bool FNetwork::MatchesGPU(FDreamPipelineGPU& GPU,FString& Error) const
{
    TArray<uint8> Bytes;
    if (!GPU.SnapshotSync(TEXT("Epoch"),Bytes,Error)) return false;
    if(Bytes.Num()!=sizeof(Phase) || FMemory::Memcmp(Bytes.GetData(),&Phase,sizeof(Phase)))
    {
        Error=TEXT("Logistics epoch mismatch");
        return false;
    }
    if (!GPU.SnapshotSync(TEXT("Nodes"),Bytes,Error)) return false;
    if(Bytes.Num()<int32(Num()*sizeof(FSite))) { Error=TEXT("Short station snapshot"); return false; }
    for (int32 I=0;I<Num();++I)
    {
        if (FMemory::Memcmp(Bytes.GetData()+I*sizeof(FSite),&Stock[I],sizeof(FSite)))
        {
            FSite Other;
            FMemory::Memcpy(&Other,Bytes.GetData()+I*sizeof(FSite),sizeof(Other));
            const auto& S=Stock[I];
            Error=FString::Printf(TEXT("Site %d after tick %u CPU %u/%u/%u/%u + %u/%u/%u/%u vs GPU %u/%u/%u/%u + %u/%u/%u/%u"),
                I,Phase,S.Water,S.Empty,S.Belt,S.Full,S.Drawn,S.Blanks,S.Shipped,S.Powered,
                Other.Water,Other.Empty,Other.Belt,Other.Full,Other.Drawn,Other.Blanks,Other.Shipped,Other.Powered);
            return false;
        }
    }
    return true;
}
}
