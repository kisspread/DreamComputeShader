// SPDX-License-Identifier: MIT
#include "MCP/DreamComputeProbe.h"
#include "DreamComputeDiagnostics.h"
#include "DreamComputeSources.h"
#include "DreamPipelineGPU.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Math/Float16.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "RenderingThread.h"
#include "RHICommandList.h"

namespace UE::DreamCompute::Editor::MCP
{
namespace Probe
{
struct FSession
{
    FDreamPipelineGPU GPU;
    int32 Ticks = 0;
};
TMap<FString, TSharedPtr<FSession>> Sessions;
constexpr int64 MaxStorage = 64ll * 1024 * 1024;

FResult Refuse(const TCHAR* Reason, const FString& Message)
{
    FResult R = FResult::MakeRefused(Reason, Message);
    FDiagnostic& D = R.Diagnostics.AddDefaulted_GetRef();
    D.Code = Reason;
    D.Message = Message;
    for (const auto& Item : ::DreamCompute::Catalog())
    {
        if (D.Code == FString::Printf(TEXT("DCS%04d"), int32(Item.Code)))
        {
            D.Stage = Item.Stage;
            D.Hint = Item.Fix;
            break;
        }
    }
    return R;
}

bool Accepts(const FDreamPipelinePlan& Plan, int32 Steps, int64& Bytes, FString& Error)
{
    Bytes = 0;
    for (const auto& R : Plan.Resources)
    {
        if (R.Life == EDreamResourceLife::Input || R.Capacity <= 0)
        {
            Error = TEXT("This program needs a host input or external texture. Use compile, then run it in its level.");
            return false;
        }
        Bytes += int64(R.Capacity) * R.Stride;
    }
    if (Bytes > MaxStorage || Plan.Passes.Num() * (Steps + 1) > 4096)
    {
        Error = TEXT("Probe limit: 64 MiB of declared resources and 4096 potential passes.");
        return false;
    }
    for (const auto& P : Plan.Passes)
    {
        if (P.Domain.Kind == EDreamDomainKind::Rect || P.Domain.Kind == EDreamDomainKind::Range)
        {
            Error = TEXT("This program needs host-supplied dirty spans. Run it on its actor.");
            return false;
        }
        if (P.Domain.Kind == EDreamDomainKind::Fixed && double(P.Domain.Fixed.X)*P.Domain.Fixed.Y*P.Domain.Fixed.Z > 16777216)
        {
            Error = TEXT("Fixed domain exceeds the probe limit.");
            return false;
        }
    }
    return true;
}

FDreamPipelineInvocation Work(const FDreamPipelinePlan& Plan, FName Trigger, double Dt)
{
    FDreamPipelineInvocation I;
    I.Trigger = Trigger;
    for (const auto& Param : Plan.Params) I.Scalars.Add(Param.Name, Param.Name == TEXT("DeltaTime") ? Dt : Param.DefaultValue);
    for (const auto& Key : Plan.Actions) I.Scalars.Add(Key.Name, 0);
    return I;
}

bool Start(FSession& S, const FDreamPipelinePlan& Plan, double Dt, FString& Error)
{
    if (!S.GPU.LoadPlan(Plan, Error, true)) return false;
    return S.GPU.Execute(Work(Plan, TEXT("init"), Dt), Error) &&
           S.GPU.Execute(Work(Plan, TEXT("changed"), Dt), Error);
}

struct FMeasurement
{
    double SubmitMs = 0;
    double GpuMs = -1;
    double ElapsedMs = 0;
    FRenderQueryRHIRef Start, Stop;
};

bool Advance(FSession& S, int32 Steps, double Dt, FMeasurement* Stats, FString& Error)
{
    if (Steps == 0) return true;
    const FDreamPipelinePlan& Plan = *S.GPU.GetPlan();
    TArray<FDreamPipelineInvocation> Batch;
    Batch.Reserve(Steps);
    for (int32 I = 0; I < Steps; ++I) Batch.Add(Work(Plan, TEXT("tick"), Dt));
    if (Stats)
    {
        FlushRenderingCommands();
        ENQUEUE_RENDER_COMMAND(DcsProbeBegin)([Stats](FRHICommandListImmediate& Cmd)
        {
            if (GSupportsTimestampRenderQueries)
            {
                Stats->Start = RHICreateRenderQuery(RQT_AbsoluteTime);
                Stats->Stop = RHICreateRenderQuery(RQT_AbsoluteTime);
                if (Stats->Start && Stats->Stop) Cmd.EndRenderQuery(Stats->Start);
            }
        });
    }
    const double Begin = FPlatformTime::Seconds();
    const bool Ok = S.GPU.ExecuteBatch(MoveTemp(Batch), Error);
    if (Stats)
    {
        Stats->SubmitMs = (FPlatformTime::Seconds() - Begin) * 1000;
        ENQUEUE_RENDER_COMMAND(DcsProbeEnd)([Stats](FRHICommandListImmediate& Cmd)
        {
            if (!Stats->Start || !Stats->Stop) { Cmd.SubmitAndBlockUntilGPUIdle(); return; }
            Cmd.EndRenderQuery(Stats->Stop);
            Cmd.ImmediateFlush(EImmediateFlushType::FlushRHIThread);
            uint64 A = 0, B = 0;
            if (RHIGetRenderQueryResult(Stats->Start, A, true) && RHIGetRenderQueryResult(Stats->Stop, B, true) && B >= A)
                Stats->GpuMs = double(B-A) / 1000.0;
        });
        FlushRenderingCommands();
        Stats->ElapsedMs = (FPlatformTime::Seconds() - Begin) * 1000;
    }
    if (Ok) S.Ticks += Steps;
    return Ok;
}

bool Snapshot(const FSession& S, const FDreamResourceDecl& R, int32 Slice, TArray<uint8>& Bytes, FString& Error)
{
    if (R.Kind == EDreamResourceKind::Buffer || R.Kind == EDreamResourceKind::Counter)
        return S.GPU.SnapshotSync(R.Name, Bytes, Error);
    return S.GPU.SnapshotTextureSync(R.Name, Slice, Bytes, Error);
}

double ReadNumber(const uint8* At, const FString& Type, int32 Component)
{
    const auto Read = [At,Component]<class T>()
    {
        T Value;
        FMemory::Memcpy(&Value, At + Component * sizeof(T), sizeof(T));
        return Value;
    };
    if (Type.StartsWith(TEXT("half"))) return float(Read.operator()<FFloat16>());
    if (Type.StartsWith(TEXT("uint"))) return Read.operator()<uint32>();
    if (Type.StartsWith(TEXT("int"))) return Read.operator()<int32>();
    return Read.operator()<float>();
}

void Values(const FDreamResourceDecl& R, const TArray<uint8>& Bytes, int32 Offset, int32 Count, FJsonObject& Data)
{
    // Records are reported as raw words unless the declaration is a built-in vector or DreamInstance.
    const bool bWords = R.ElementType != TEXT("DreamInstance") && !R.ElementType.StartsWith(TEXT("float")) &&
        !R.ElementType.StartsWith(TEXT("half")) && !R.ElementType.StartsWith(TEXT("uint")) && !R.ElementType.StartsWith(TEXT("int"));
    const FString Type = bWords ? TEXT("uint") : R.ElementType;
    const int32 Components = FMath::Min(16, R.Stride / (Type.StartsWith(TEXT("half")) ? 2 : 4));
    Data.SetBoolField(TEXT("rawWords"), bWords);
    Data.SetNumberField(TEXT("offset"), Offset);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 I = Offset; I < FMath::Min(Offset+Count, Bytes.Num()/R.Stride); ++I)
    {
        TArray<TSharedPtr<FJsonValue>> Row;
        for (int32 C = 0; C < Components; ++C)
        {
            const double V = ReadNumber(Bytes.GetData() + I * R.Stride, Type, C);
            if (FMath::IsFinite(V)) Row.Add(MakeShared<FJsonValueNumber>(V));
            else Row.Add(MakeShared<FJsonValueNull>());
        }
        Rows.Add(MakeShared<FJsonValueArray>(Row));
    }
    Data.SetArrayField(TEXT("values"), Rows);
}

bool Preview(const FDreamResourceDecl& R, const TArray<uint8>& Bytes, FResult& Result)
{
    const bool bTexture = R.Size.X > 0;
    const int32 W = bTexture ? FMath::Min(1024, R.Size.X) : 640;
    const int32 H = bTexture ? FMath::Min(1024, R.Size.Y) : 360;
    const int32 Count = Bytes.Num() / R.Stride;
    if (!Count || W < 1 || H < 1) return false;
    TArray<FColor> Pixels;
    Pixels.Init(FColor(12,22,39), W*H);
    const int32 Components = R.Stride / (R.ElementType.StartsWith(TEXT("half")) ? 2 : 4);
    auto Value = [&](int32 I, int32 C)
    {
        const double V = ReadNumber(Bytes.GetData()+I*R.Stride, R.ElementType, C);
        return FMath::IsFinite(V) ? FMath::Clamp(V, -1.e20, 1.e20) : 0.0;
    };
    if (bTexture)
    {
        for (int32 Y = 0; Y < H; ++Y)
            for (int32 X = 0; X < W; ++X)
            {
                const int32 I = (Y*R.Size.Y/H)*R.Size.X + X*R.Size.X/W;
                const double V = Value(I,0);
                const FLinearColor Color(float(V), float(Components>1 ? Value(I,1) : V),
                    float(Components>2 ? Value(I,2) : V), 1.f);
                Pixels[Y*W+X] = Color.GetClamped().ToFColorSRGB();
            }
        Result.Data->SetStringField(TEXT("projection"), TEXT("linear RGB, clamped 0..1"));
    }
    else
    {
        const bool bPlot = R.ElementType == TEXT("DreamInstance") || (R.ElementType.StartsWith(TEXT("float")) && Components >= 2);
        const bool bInstance = R.ElementType == TEXT("DreamInstance");
        const int32 Limit = FMath::Min(Count, 65536);
        auto Point = [&](int32 I) { return bPlot ? FVector2D(Value(I,0),Value(I,1)) : FVector2D(I,Value(I,0)); };
        FBox2D Bounds(ForceInit);
        for (int32 I = 0; I < Limit; ++I)
            if (!bInstance || Value(I,3)>0) Bounds += Point(I);
        if (Bounds.bIsValid)
        {
            const FVector2D Extent = Bounds.GetSize();
            const double XScale = (W-33) / FMath::Max(Extent.X,1.e-6);
            const double YScale = (H-33) / FMath::Max(Extent.Y,1.e-6);
            const double Scale = FMath::Min(XScale,YScale);
            for (int32 I = 0; I < Limit; ++I)
            {
                if (bInstance && Value(I,3)<=0) continue;
                const FVector2D P = Point(I) - Bounds.GetCenter();
                const int32 X = W/2 + FMath::RoundToInt(P.X*(bPlot ? Scale : XScale));
                const int32 Y = H/2 - FMath::RoundToInt(P.Y*(bPlot ? Scale : YScale));
                for (int32 Row = -1; Row <= 1; ++Row)
                    for (int32 Col = -1; Col <= 1; ++Col)
                        if (X+Col >= 0 && X+Col < W && Y+Row >= 0 && Y+Row < H)
                            Pixels[(Y+Row)*W+X+Col] = FColor(74,223,208);
            }
        }
        Result.Data->SetNumberField(TEXT("plotLimit"), Limit);
        Result.Data->SetStringField(TEXT("projection"), bPlot ? TEXT("XY point cloud") : TEXT("value versus index"));
    }
    const FString Dir = FPaths::ProjectSavedDir() / TEXT("DreamMCP/artifacts");
    IFileManager::Get().MakeDirectory(*Dir,true);
    const FString Leaf = TEXT("compute-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png");
    if (!FImageUtils::SaveImageByExtension(*(Dir / Leaf), FImageView(Pixels.GetData(), W, H))) return false;
    Result.Artifacts.Add(FArtifact{TEXT("image"), TEXT("Saved/DreamMCP/artifacts/")+Leaf, R.Name.ToString()});
    Result.Data->SetNumberField(TEXT("width"), W);
    Result.Data->SetNumberField(TEXT("height"), H);
    return true;
}
} // namespace Probe

void ResetProbes() { Probe::Sessions.Reset(); }

FResult RunProbe(const FActionCall& Call, const FDreamPipelinePlan& Plan, bool bLocal)
{
    using namespace Probe;
    const FString& A = Call.Action;
    if (!Call.bCanRender) return Refuse(TEXT("DCS6002"), TEXT("Use a rendering host."));
    const bool bCompare = A == TEXT("compare"), bReset = A == TEXT("reset"), bProfile = A == TEXT("profile");
    const FString Session = Call.GetString(TEXT("session"));
    if (Session.Len() > 64 || (bCompare && !Session.IsEmpty()) || (bReset && Session.IsEmpty()))
        return Refuse(TEXT("DCS9003"), TEXT("Use a short session name for reset and omit it for compare."));
    auto Integer = [&](const TCHAR* Key, int32 Fallback, int32 Maximum)
    {
        const double V = Call.GetNumber(Key, Fallback);
        return V>=0 && V<=Maximum && V==FMath::FloorToDouble(V) ? int32(V) : -1;
    };
    const int32 Slice = Integer(TEXT("slice"),0,2047), Offset = Integer(TEXT("offset"),0,1000000);
    const int32 Count = Integer(TEXT("count"),16,256);
    const int32 Steps = bReset ? 0 : Integer(TEXT("steps"), !Session.IsEmpty() &&
        (A == TEXT("inspect") || A == TEXT("preview")) ? 0 : 1, 256);
    const double Dt = Call.GetNumber(TEXT("dt"), 1.0/60.0);
    if (Count<1 || Slice<0 || Steps<0 || Offset<0 || !(Dt>=0.000001 && Dt<=1.0))
        return Refuse(TEXT("DCS9003"), TEXT("Invalid steps, dt, slice, offset or count. See help."));
    const bool bHasTick = Plan.Passes.ContainsByPredicate([](const FDreamPassDecl& P) { return P.Trigger==TEXT("tick"); });
    if (bProfile && (!bHasTick || !Steps)) return Refuse(TEXT("DCS9003"), TEXT("Profiling needs an on tick block and steps > 0."));
    FString Error;
    int64 Bytes = 0;
    if (!Accepts(Plan, Steps, Bytes, Error)) return Refuse(TEXT("DCS8001"), Error);
    const FString Selected = Call.GetString(TEXT("resource"));
    const auto* R = Plan.Resources.FindByPredicate([&](const FDreamResourceDecl& Resource)
    {
        return Resource.Life == EDreamResourceLife::State &&
            (Selected.IsEmpty() || Resource.Name.ToString().Equals(Selected, ESearchCase::IgnoreCase));
    });
    if (!R || Slice>=R->Layers || Offset>=R->Capacity/R->Layers)
        return Refuse(TEXT("DCS9003"), TEXT("Select an existing state resource and in-range layer and offset. See dump."));
    TSharedPtr<FSession> State = Session.IsEmpty() ? nullptr : Sessions.FindRef(Session);
    if (State && !bReset && (State->GPU.GetPlan()->ProgramHash != Plan.ProgramHash ||
        State->GPU.GetPlan()->SourceFile != Plan.SourceFile))
        return Refuse(TEXT("DCS6001"), TEXT("This session holds a different program revision. Reset it explicitly."));
    if (!State || bReset)
    {
        if (!Session.IsEmpty() && !State && Sessions.Num()>=4)
            return Refuse(TEXT("DCS8001"), TEXT("Four sessions are live. Reuse an existing name with reset."));
        State = MakeShared<FSession>();
        if (!Start(*State,Plan,Dt,Error)) return Refuse(TEXT("DCS6003"), TEXT("Initialization failed. Run compile for this source."));
        if (!Session.IsEmpty()) Sessions.Add(Session, State);
    }
    const int32 Ticks = bHasTick ? Steps : 0;
    FMeasurement Stats;
    if (!Advance(*State,Ticks,Dt,bProfile ? &Stats : nullptr,Error)) return Refuse(TEXT("DCS6003"),Error);
    FResult Result = FResult::MakeOk(FString::Printf(TEXT("%s: %s, %d tick(s) advanced, %d total."),
        *Plan.Name.ToString(), *R->Name.ToString(), Ticks, State->Ticks));
    Result.Data = MakeShared<FJsonObject>();
    FJsonObject& Data = *Result.Data;
    Data.SetStringField(TEXT("resource"), R->Name.ToString());
    Data.SetNumberField(TEXT("ticks"), State->Ticks);
    Data.SetNumberField(TEXT("resourceBytes"), double(Bytes));
    Data.SetNumberField(TEXT("stride"), R->Stride);
    Data.SetNumberField(TEXT("capacity"), R->Capacity);
    Data.SetNumberField(TEXT("passCount"), Plan.Passes.Num());
    Data.SetStringField(TEXT("program"), Plan.ProgramHash);
    if (bProfile)
    {
        Data.SetNumberField(TEXT("cpuSubmitMs"), Stats.SubmitMs);
        Data.SetNumberField(TEXT("elapsedMs"), Stats.ElapsedMs);
        Data.SetBoolField(TEXT("gpuTimestampAvailable"), Stats.GpuMs >= 0);
        if (Stats.GpuMs >= 0)
        {
            Data.SetNumberField(TEXT("gpuMs"), Stats.GpuMs);
            Data.SetNumberField(TEXT("gpuMsPerTick"), Stats.GpuMs/Ticks);
        }
        Data.SetStringField(TEXT("scope"), TEXT("Tick batch, including GPU queue gaps. No compile, init or readback."));
        return Result;
    }
    if (bReset) return Result;
    TArray<uint8> Output;
    if (!Snapshot(*State,*R,Slice,Output,Error)) return Refuse(TEXT("DCS6003"),Error);
    Data.SetStringField(TEXT("digest"),FMD5::HashBytes(Output.GetData(), Output.Num()));
    if (A == TEXT("preview"))
    {
        if (!Preview(*R,Output,Result)) return FResult::MakeEngineError(TEXT("image-write"),TEXT("Could not write preview."));
    }
    else if (bCompare)
    {
        FDreamPipelinePlan Alternate;
        const FString Other = Call.GetString(TEXT("other"));
        if (Other.IsEmpty()) Alternate = Plan;
        else
        {
            ::DreamCompute::FCompileOptions Opt;
            Opt.BatchSize = int32(Call.GetNumber(TEXT("batch"),1));
            FString File;
            if (bLocal) File = ::DreamCompute::Sources::Resolve(Other);
            else if (!::DreamCompute::Sources::ResolveRequest(Other,File,Opt.RestrictedRoot))
                return Refuse(TEXT("DCS9002"),TEXT("Invalid comparison source."));
            ::DreamCompute::FDiagnostic D;
            if (!::DreamCompute::CheckFile(File,Alternate,D,Opt)) return Refuse(*D.Id(),D.Info().Cause);
        }
        const auto* OtherR = Alternate.Resources.FindByPredicate([R](const FDreamResourceDecl& D) { return D.Name == R->Name; });
        if (!OtherR || OtherR->ElementType!=R->ElementType || OtherR->Kind!=R->Kind ||
            OtherR->Capacity!=R->Capacity || OtherR->Size!=R->Size || OtherR->Stride!=R->Stride ||
            OtherR->Life!=EDreamResourceLife::State || !Accepts(Alternate,Steps,Bytes,Error))
            return Refuse(TEXT("DCS9003"),TEXT("Comparison requires a compatible state resource and a bounded, self-contained program."));
        FSession Second;
        TArray<uint8> B;
        if (!Start(Second,Alternate,Dt,Error) || !Advance(Second,Ticks,Dt,nullptr,Error) ||
            !Snapshot(Second,*OtherR,Slice,B,Error)) return Refuse(TEXT("DCS6003"),TEXT("Comparison source could not run."));
        Data.SetStringField(TEXT("otherDigest"),FMD5::HashBytes(B.GetData(), B.Num()));
        const bool bSame = Output==B;
        Data.SetBoolField(TEXT("equal"),bSame);
        Result.Summary += bSame ? TEXT(" Outputs match exactly.") : TEXT(" Outputs differ.");
    }
    else Values(*R,Output,Offset,Count,Data);
    return Result;
}
}
