// SPDX-License-Identifier: MIT
#include "MCP/DreamComputeMCPActions.h"
#include "DreamComputeDiagnostics.h"
#include "MCP/DreamComputeProbe.h"
#include "DreamComputeSources.h"
#include "DreamPipelineGPU.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Internationalization/Regex.h"
#include "RHI.h"

namespace UE::DreamCompute::Editor::MCP
{
namespace
{
namespace Sources = ::DreamCompute::Sources;
using ::DreamCompute::ECode;
using FIssue = ::DreamCompute::FDiagnostic;
using FValues = TArray<TSharedPtr<FJsonValue>>;

struct FLastCompile
{
    FString ProgramHash;
    FResult Result;
};
// Only device diagnostics are sticky, and only for precisely the revision that produced them.
TMap<FString, FLastCompile> DeviceErrors;

FString TypeName(EDreamResourceKind Kind)
{
    switch (Kind)
    {
    case EDreamResourceKind::Buffer: return TEXT("buffer");
    case EDreamResourceKind::Counter: return TEXT("counter");
    case EDreamResourceKind::Texture2D: return TEXT("texture2d");
    case EDreamResourceKind::Texture2DArray: return TEXT("texture2darray");
    case EDreamResourceKind::Texture3D: return TEXT("texture3d");
    }
    return {};
}

FResult Failure(const FIssue& Issue, const TArray<FString>& Dependencies, bool bLocal)
{
    const bool bRefuse = Issue.Code == ECode::Path || Issue.Code == ECode::Device ||
                         Issue.Code == ECode::Budget || Issue.Code == ECode::Arguments;
    FResult Out;
    Out.Outcome = bRefuse ? EOutcome::Refused : EOutcome::SourceError;
    if (bRefuse) Out.Reason = Issue.Id();
    Out.Summary = Issue.Id() + TEXT(" ") + Issue.Info().Cause;
    FDiagnostic& Item = Out.Diagnostics.AddDefaulted_GetRef();
    Item.Code = Issue.Id();
    Item.Stage = Issue.Info().Stage;
    Item.Hint = Issue.Info().Fix;
    Item.Message = Issue.Message;
    if (!Issue.Span.File.IsEmpty())
    {
        Item.File = bLocal ? Issue.Span.File : Sources::DisplayName(Issue.Span.File);
        Item.Line = Issue.Span.Line;
        Item.Column = Issue.Span.Column;
        if (Issue.Span.Line == Issue.Span.EndLine)
            Item.Length = FMath::Max(1, Issue.Span.EndColumn - Item.Column);
    }
    if (!bLocal)
    {
        Item.Message.ReplaceInline(TEXT("\\"), TEXT("/"));
        for (const auto& Path : Dependencies)
            if (!Path.IsEmpty()) Item.Message.ReplaceInline(*Path, *Sources::DisplayName(Path));
        // Do not expose compiler installation paths or local paths embedded in backend errors.
        static const FRegexPattern Absolute(TEXT("[a-zA-Z]:[/\\\\][^\\r\\n]*"));
        FRegexMatcher Match(Absolute, Item.Message);
        if (Match.FindNext()) Item.Message = Item.Message.Left(Match.GetMatchBeginning()) + Issue.Info().Cause;
    }
    Out.Next.Add(Item.Hint);
    return Out;
}

FResult DescribeEnvironment(const FActionCall& Call)
{
    FResult Result = FResult::MakeOk(TEXT("DreamComputeShader uses .dcomp sources and Compushady on Win64 D3D12."));
    Result.Data = MakeShared<FJsonObject>();
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamComputeShader"));
    if (Plugin) Result.Data->SetStringField(TEXT("version"), Plugin->GetDescriptor().VersionName);
    Result.Data->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    Result.Data->SetStringField(TEXT("rhi"), GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none"));
    Result.Data->SetBoolField(TEXT("render"), Call.bCanRender);
    FValues Roots;
    for (const auto& Root : Sources::Roots())
    {
        FString Path = Root.Prefix;
        if (Path.IsEmpty())
        {
            Path = Root.Directory;
            FPaths::MakePathRelativeTo(Path, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
        }
        Roots.Add(MakeShared<FJsonValueString>(Path));
    }
    Result.Data->SetArrayField(TEXT("roots"), Roots);
    Result.Next.Add(TEXT("Check plugin:Basics/Hello.dcomp or look up a declaration."));
    return Result;
}

FResult Lookup(const FString& Name)
{
    static const TPair<const TCHAR*, const TCHAR*> Terms[] = {
        { TEXT("input"), TEXT("Host-provided, read-only resources, such as input Points:buffer<float4>(capacity=65);") },
        { TEXT("state"), TEXT("Persistent storage, retained across compatible edits. Declare size or capacity.") },
        { TEXT("temp"), TEXT("Per-invocation scratch. Write first, then read in the same trigger.") },
        { TEXT("param"), TEXT("float, int or uint scalar with a default. Bind explicitly on each pass.") },
        { TEXT("record"), TEXT("Named 32-bit scalar or vector fields, up to 2048 bytes in total.") },
        { TEXT("action"), TEXT("Digital UE keys as pressed, held or released inputs.") },
        { TEXT("hlslfun"), TEXT("Declare ports and threads for inline HLSL, or source=file(\"K.hlsl\"); entry=Main;") },
        { TEXT("on"), TEXT("Use init, tick, changed(keys) or a custom event. Passes execute in source order.") },
        { TEXT("pass"), TEXT("run=Kernel; over=elements(Resource); bind each port by name.") },
        { TEXT("over"), TEXT("one, fixed, elements, groups, range or rect. A counter can drive indirect execution.") },
        { TEXT("output"), TEXT("instances, triangle_mesh and events expose persistent streams.") },
        { TEXT("DreamInstance"), TEXT("48 bytes: Position, Rotation and Scale as float4. Position.w > 0 means visible.") }
    };
    FResult Result = FResult::MakeOk(TEXT("Dream Compute declarations and diagnostics."));
    for (const auto& Term : Terms)
        if (Name.IsEmpty() || Name.Equals(Term.Key, ESearchCase::IgnoreCase))
            Result.Text += FString::Printf(TEXT("%s  %s\n"), Term.Key, Term.Value);
    for (const auto& Item : ::DreamCompute::Catalog())
    {
        const FString Id = FString::Printf(TEXT("DCS%04d"), int32(Item.Code));
        if (Name.IsEmpty() || Id.Equals(Name, ESearchCase::IgnoreCase))
            Result.Text += FString::Printf(TEXT("%s  %s %s\n"), *Id, Item.Cause, Item.Fix);
    }
    if (Result.Text.IsEmpty()) return FResult::MakeRefused(TEXT("unknown-name"), TEXT("No matching declaration or code."),
        TEXT("Omit name to list terms or supply file to inspect pipeline symbols."));
    return Result;
}

FResult PlanResult(const FDreamPipelinePlan& Plan, const FString& Action, const FString& Filter)
{
    FResult R = FResult::MakeOk(FString::Printf(TEXT("%s: %d resources, %d kernels, %d passes. %s"),
        *Plan.Name.ToString(), Plan.Resources.Num(), Plan.Kernels.Num(), Plan.Passes.Num(),
        Action == TEXT("compile") ? TEXT("HLSL and reflection validated.") : TEXT("Static plan only.")));
    R.Data = MakeShared<FJsonObject>();
    R.Data->SetStringField(TEXT("pipeline"), Plan.Name.ToString());
    R.Data->SetStringField(TEXT("program"), Plan.ProgramHash);
    R.Data->SetStringField(TEXT("layout"), Plan.LayoutHash);
    R.Data->SetNumberField(TEXT("passCount"), Plan.Passes.Num());
    R.Data->SetBoolField(TEXT("deviceValidated"), Action == TEXT("compile"));
    if (Action != TEXT("dump") && Action != TEXT("lookup")) return R;

    FValues Resources, Kernels, Passes, Scalars;
    const auto Match = [&](FName N) { return Filter.IsEmpty() || N.ToString().Equals(Filter, ESearchCase::IgnoreCase); };
    for (const auto& Resource : Plan.Resources)
    {
        if (!Match(Resource.Name)) continue;
        const auto Data = MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("name"), Resource.Name.ToString());
        Data->SetStringField(TEXT("kind"), TypeName(Resource.Kind));
        Data->SetStringField(TEXT("element"), Resource.ElementType);
        Data->SetStringField(TEXT("life"), Resource.Life == EDreamResourceLife::State ? TEXT("state") :
            Resource.Life == EDreamResourceLife::Temp ? TEXT("temp") : TEXT("input"));
        Data->SetNumberField(TEXT("capacity"), Resource.Capacity);
        Data->SetNumberField(TEXT("stride"), Resource.Stride);
        Data->SetNumberField(TEXT("line"), Resource.Span.Line);
        Data->SetNumberField(TEXT("layers"), Resource.Layers);
        Data->SetNumberField(TEXT("width"), Resource.Size.X);
        Data->SetNumberField(TEXT("height"), Resource.Size.Y);
        Resources.Add(MakeShared<FJsonValueObject>(Data));
    }
    for (const auto& Param : Plan.Params)
    {
        if (!Match(Param.Name)) continue;
        const auto Data = MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("name"), Param.Name.ToString());
        Data->SetStringField(TEXT("type"), Param.Type);
        Data->SetNumberField(TEXT("default"), Param.DefaultValue);
        Scalars.Add(MakeShared<FJsonValueObject>(Data));
    }
    for (const auto& K : Plan.Kernels)
    {
        const bool All = Match(K.Name);
        FValues Ports;
        for (const auto& P : K.Ports)
        {
            if (!All && !Match(P.Name)) continue;
            const auto Port = MakeShared<FJsonObject>();
            Port->SetStringField(TEXT("name"), P.Name.ToString());
            Port->SetStringField(TEXT("element"), P.ElementType);
            Port->SetStringField(TEXT("kind"), P.Access == EDreamPortAccess::Param ? TEXT("scalar") : TypeName(P.Kind));
            Port->SetStringField(TEXT("access"), P.Access == EDreamPortAccess::Read ? TEXT("read") :
                P.Access == EDreamPortAccess::Write ? TEXT("write") : P.Access == EDreamPortAccess::Param ? TEXT("param") : TEXT("readwrite"));
            Ports.Add(MakeShared<FJsonValueObject>(Port));
        }
        if (!All && Ports.IsEmpty()) continue;
        const auto Data = MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("name"), K.Name.ToString());
        Data->SetStringField(TEXT("threads"), K.bThreadsSpecified ? K.Threads.ToString() : TEXT("reflection"));
        Data->SetArrayField(TEXT("ports"), Ports);
        Kernels.Add(MakeShared<FJsonValueObject>(Data));
    }
    for (const auto& P : Plan.Passes)
    {
        if (!Match(P.Name)) continue;
        const auto Data = MakeShared<FJsonObject>();
        Data->SetStringField(TEXT("name"), P.Name.ToString());
        Data->SetStringField(TEXT("trigger"), P.Trigger.ToString());
        Data->SetStringField(TEXT("kernel"), P.Kernel.ToString());
        const auto Bindings = MakeShared<FJsonObject>();
        for (const auto& Pair : P.Bindings) Bindings->SetStringField(Pair.Key.ToString(), Pair.Value.ToString());
        Data->SetObjectField(TEXT("bindings"), Bindings);
        Passes.Add(MakeShared<FJsonValueObject>(Data));
    }
    if (!Filter.IsEmpty() && Resources.IsEmpty() && Kernels.IsEmpty() && Passes.IsEmpty() && Scalars.IsEmpty())
        return FResult::MakeRefused(TEXT("unknown-symbol"), TEXT("No matching resource, parameter, kernel, port or pass."));
    R.Data->SetArrayField(TEXT("resources"), Resources);
    R.Data->SetArrayField(TEXT("kernels"), Kernels);
    R.Data->SetArrayField(TEXT("passes"), Passes);
    R.Data->SetArrayField(TEXT("parameters"), Scalars);
    R.Text = Action == TEXT("dump") ? Plan.Dump() : SerializeJson(R.Data.ToSharedRef());
    return R;
}

FIssue DeviceIssue(const FString& File, const TArray<FString>& Dependencies, const FString& Reason)
{
    FIssue Issue{Reason.Contains(TEXT("compilation failed")) ? ECode::Hlsl : ECode::Reflection, {File}, Reason};
    // DXC writes file:line:column after the kernel context supplied by the backend.
    FString Normalized = Reason.Replace(TEXT("\\"), TEXT("/"));
    for (const auto& Dependency : Dependencies)
    {
        const FString Prefix = Dependency + TEXT(":");
        const int32 Start = Normalized.Find(Prefix, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
        if (Start == INDEX_NONE) continue;
        const FString Location = Normalized.Mid(Start + Prefix.Len());
        FString Line, Rest;
        if (!Location.Split(TEXT(":"), &Line, &Rest) || !Line.IsNumeric()) continue;
        Issue.Span.File = Dependency;
        Issue.Span.Line = FMath::Max(1, FCString::Atoi(*Line));
        Issue.Span.Column = FMath::Max(1, FCString::Atoi(*Rest));
    }
    return Issue;
}

} // namespace

FResult RunAction(const FActionCall& Call, bool bLocalCLI)
{
    using namespace ::DreamCompute;
    check(IsInGameThread());
    const FString& Action = Call.Action;
    if (Action == TEXT("info")) return DescribeEnvironment(Call);
    const FString Input = Call.GetString(TEXT("file"));
    if (Action == TEXT("lookup") && Input.IsEmpty()) return Lookup(Call.GetString(TEXT("name")));
    if (Input.IsEmpty()) return FResult::MakeRefused(TEXT("missing-file"), TEXT("Supply a pipeline file."));
    FString File;
    FCompileOptions Options;
    if (bLocalCLI) File = Sources::Resolve(Input);
    else if (!Sources::ResolveRequest(Input, File, Options.RestrictedRoot))
        return Failure({ECode::Path, {}, TEXT("Use DreamSource/Compute/Name.dcomp or Plugin.Name:Name.dcomp.")}, {}, false);
    const double Batch = Call.GetNumber(TEXT("batch"), 1);
    if (!FMath::IsFinite(Batch) || Batch < 1 || Batch > 2048 || Batch != FMath::FloorToDouble(Batch))
        return FResult::MakeRefused(TEXT("bad-batch"), TEXT("batch must be an integer in [1,2048]."));
    Options.BatchSize = int32(Batch);
    TArray<FString> Dependencies;
    Options.Dependencies = &Dependencies;
    FDreamPipelinePlan Plan;
    FIssue Issue;
    if (!CheckFile(File, Plan, Issue, Options)) return Failure(Issue, Dependencies, bLocalCLI);
    const FString Key = FString::FromInt(Options.BatchSize) + TEXT("|") + File;
    if (Action == TEXT("diagnostics"))
    {
        if (const FLastCompile* Last = DeviceErrors.Find(Key); Last && Last->ProgramHash == Plan.ProgramHash)
            return Last->Result;
    }
    if (Action == TEXT("compile"))
    {
        if (!Call.bCanRender) return Failure({ECode::Device, {File}, TEXT("A rendering process is required.")}, Dependencies, bLocalCLI);
        FDreamPipelineGPU GPU;
        FString Error;
        if (!GPU.LoadPlan(Plan, Error))
        {
            FResult R = Failure(DeviceIssue(File, Dependencies, Error), Dependencies, bLocalCLI);
            if (DeviceErrors.Num() >= 128) DeviceErrors.Reset();
            DeviceErrors.Add(Key, FLastCompile{Plan.ProgramHash, R});
            return R;
        }
        DeviceErrors.Remove(Key);
    }
    if (Action == TEXT("step") || Action == TEXT("inspect") || Action == TEXT("preview") ||
        Action == TEXT("profile") || Action == TEXT("compare") || Action == TEXT("reset"))
        return RunProbe(Call, Plan, bLocalCLI);
    if (Action != TEXT("compile") && Action != TEXT("diagnostics") && Action != TEXT("check") &&
        Action != TEXT("dump") && Action != TEXT("lookup"))
        return FResult::MakeRefused(TEXT("unknown-action"), TEXT("See dream_compute help."));
    return PlanResult(Plan, Action, Call.GetString(TEXT("name")));
}

void RegisterDreamComputeMCPActions(FEndpoint& Endpoint)
{
    for (const TCHAR* Name : {TEXT("info"), TEXT("check"), TEXT("dump"), TEXT("lookup"), TEXT("diagnostics")})
    {
        FActionHandler Handler;
        Handler.Run = [](const FActionCall& Call) { return RunAction(Call); };
        Endpoint.RegisterAction(Name, MoveTemp(Handler));
    }
    for (const TCHAR* Name : {TEXT("compile"), TEXT("step"), TEXT("inspect"), TEXT("preview"),
                             TEXT("profile"), TEXT("compare"), TEXT("reset")})
    {
        FActionHandler Handler;
        Handler.Start = [](const FActionCall& Call) -> TUniquePtr<IJob>
        {
            return MakeUnique<FFunctionJob>([Call](FJobContext& Context, FResult& Result)
            {
                if (Context.IsCancelRequested()) Result = FResult::MakeRefused(TEXT("cancelled"), TEXT("Operation cancelled."));
                else Result = RunAction(Call);
                return true;
            });
        };
        Endpoint.RegisterAction(Name, MoveTemp(Handler));
    }
}

void ResetDreamComputeMCPActionState()
{
    ResetProbes();
    DeviceErrors.Reset();
}
}
