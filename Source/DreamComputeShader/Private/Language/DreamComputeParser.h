#pragma once

#include "DreamComputeLexer.h"
#include "DreamComputeTypes.h"
#include "DreamComputeSources.h"
#include "InputCoreTypes.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace DreamDCS
{
class FParser
{
  public:
    FParser(const FString &Filename, const FString &Source, FDiagnostic &OutError, const DreamCompute::FCompileOptions& InOptions)
        : Lexer(Filename, Source), Error(OutError), Options(InOptions), BatchSize(InOptions.BatchSize)
    {
        Plan.SourceFile = Filename;
        Advance();
    }

    bool Parse()
    {
        Expect(TEXT("pipeline"));
        Plan.Name = Name();
        Expect(TEXT("{"));
        while (bOk && !Accept(TEXT("}")))
        {
            const FToken Key = Token;
            if (Accept(TEXT("input")))
                Resource(EDreamResourceLife::Input, Key.Span);
            else if (Accept(TEXT("state")))
                Resource(EDreamResourceLife::State, Key.Span);
            else if (Accept(TEXT("temp")))
                Resource(EDreamResourceLife::Temp, Key.Span);
            else if (Accept(TEXT("param")))
                Parameter(Key.Span);
            else if (Accept(TEXT("action")))
                Action(Key.Span);
            else if (Accept(TEXT("record")))
                Record(Key.Span);
            else if (Accept(TEXT("hlslfun")))
                Kernel(Key.Span);
            else if (Accept(TEXT("on")))
                Event();
            else if (Accept(TEXT("output")))
                Output(Key.Span);
            else
                Fail(ECode::Syntax, Token.Span, TEXT("Expected input, state, temp, param, action, record, hlslfun, on or output"));
            Accept(TEXT(";"));
        }
        if (bOk && Token.Kind != EToken::End)
            Fail(ECode::Syntax, Token.Span, TEXT("Unexpected text after pipeline"));
        return bOk && Validate();
    }

    FDreamPipelinePlan Plan;
    bool bUsesBatch = false;

  private:
    FLexer Lexer;
    FDiagnostic &Error;
    const DreamCompute::FCompileOptions& Options;
    const int32 BatchSize;
    static constexpr int32 MaxLayers = 2048;
    FToken Token;
    bool bOk = true;
    TMap<FName, FDreamSourceSpan> Symbols;
    TMap<FName, FDreamSourceSpan> PassNames;
    TMap<FName, TMap<FName, FDreamSourceSpan>> BindingSpans;
    static constexpr int32 MaxExpandedPasses = 4096;

    void Advance()
    {
        Token = Lexer.Next();
        if (Lexer.Error.Code != ECode::None && bOk)
        {
            bOk = false;
            Error = Lexer.Error;
        }
    }
    void Fail(ECode Code, const FDreamSourceSpan &S, const FString &Text)
    {
        if (bOk)
            Error = {Code, S, Text};
        bOk = false;
    }
    bool Accept(const TCHAR *Text)
    {
        if ((Token.Kind != EToken::Name && Token.Kind != EToken::Symbol) || !Token.Text.Equals(Text, ESearchCase::CaseSensitive))
            return false;
        Advance();
        return true;
    }
    void Expect(const TCHAR *Text)
    {
        if (!Accept(Text))
            Fail(ECode::Syntax, Token.Span, FString::Printf(TEXT("Expected '%s', got '%s'"), Text, *Token.Text));
    }
    FString Identifier()
    {
        if (Token.Kind != EToken::Name)
        {
            Fail(ECode::Syntax, Token.Span, TEXT("Expected an identifier"));
            return {};
        }
        FString Value = Token.Text;
        Advance();
        return Value;
    }
    FName Name()
    {
        const auto S = Token.Span;
        const FString Spelling = Identifier();
        if (Spelling.Len() >= NAME_SIZE)
        {
            Fail(ECode::Syntax, S, TEXT("Identifier too long"));
            return NAME_None;
        }
        const FName Id(*Spelling);
        if (Id.IsNone())
            Fail(ECode::Syntax, S, TEXT("Name 'None' is reserved"));
        return Id;
    }
    FName Unique(TMap<FName, FDreamSourceSpan> &Names)
    {
        const auto S = Token.Span;
        const FName Id = Name();
        if (const auto *Earlier = Names.Find(Id))
            Fail(ECode::Duplicate, S, FString::Printf(TEXT("Duplicate name '%s' (first declared at line %d)"), *Id.ToString(), Earlier->Line));
        Names.Add(Id, S);
        return Id;
    }
    int32 Integer(int32 Min = 0)
    {
        if (Token.Kind != EToken::Number || !Token.Text.IsNumeric() || Token.Text.Contains(TEXT(".")) ||
            Token.Text.Contains(TEXT("e"), ESearchCase::IgnoreCase))
        {
            Fail(ECode::Syntax, Token.Span, TEXT("Expected an integer"));
            return Min;
        }
        const int64 Value = FCString::Atoi64(*Token.Text);
        if (Value < Min || Value > MAX_int32)
        {
            Fail(ECode::Syntax, Token.Span, TEXT("Integer out of range"));
            return Min;
        }
        Advance();
        return static_cast<int32>(Value);
    }
    int32 CountOrBatch()
    {
        const auto At = Token.Span;
        if (!Accept(TEXT("batch")))
            return Integer(1);
        bUsesBatch = true;
        if (BatchSize < 1 || BatchSize > MaxLayers)
        {
            Fail(ECode::Syntax, At, TEXT("batch must be in [1,2048]"));
            return 1;
        }
        return BatchSize;
    }
    void Shape(EDreamResourceKind &Kind, FString &Element)
    {
        if (Accept(TEXT("counter")))
        {
            Kind = EDreamResourceKind::Counter;
            Element = TEXT("uint");
            return;
        }
        if (Accept(TEXT("buffer")))
            Kind = EDreamResourceKind::Buffer;
        else if (Accept(TEXT("texture2d")))
            Kind = EDreamResourceKind::Texture2D;
        else if (Accept(TEXT("texture2darray")))
            Kind = EDreamResourceKind::Texture2DArray;
        else if (Accept(TEXT("texture3d")))
            Kind = EDreamResourceKind::Texture3D;
        else
        {
            Fail(ECode::Declaration, Token.Span, TEXT("Expected buffer<T>, texture2d<T>, texture2darray<T>, texture3d<T>, or counter"));
            return;
        }
        Expect(TEXT("<"));
        Element = Identifier();
        Expect(TEXT(">"));
    }
    void Resource(EDreamResourceLife Life, const FDreamSourceSpan &S)
    {
        FDreamResourceDecl R;
        R.Span = S;
        R.Life = Life;
        R.Name = Unique(Symbols);
        Expect(TEXT(":"));
        Shape(R.Kind, R.ElementType);
        Expect(TEXT("("));
        if (R.Kind == EDreamResourceKind::Counter)
        {
            Expect(TEXT("of"));
            Expect(TEXT("="));
            R.CounterFor = Name();
            R.Capacity = 1;
        }
        else if (R.Kind == EDreamResourceKind::Texture3D)
        {
            if (Life != EDreamResourceLife::Input)
                Fail(ECode::Declaration, S, TEXT("A texture3d resource must be a read-only input"));
            Expect(TEXT("size"));
            Expect(TEXT("="));
            Expect(TEXT("external"));
        }
        else if (R.Kind == EDreamResourceKind::Texture2D || R.Kind == EDreamResourceKind::Texture2DArray)
        {
            const bool bArray = R.Kind == EDreamResourceKind::Texture2DArray;
            Expect(TEXT("size"));
            Expect(TEXT("="));
            if (Accept(TEXT("external")))
            {
                if (bArray)
                    Fail(ECode::Capacity, S, TEXT("texture2darray requires size=(width,height,layers)"));
                if (Life == EDreamResourceLife::Temp)
                    Fail(ECode::Declaration, S, TEXT("An external texture cannot be temporary"));
            }
            else
            {
                Expect(TEXT("("));
                R.Size.X = Integer(1);
                Expect(TEXT(","));
                R.Size.Y = Integer(1);
                if (bArray)
                {
                    Expect(TEXT(","));
                    R.Layers = CountOrBatch();
                    if (R.Layers > MaxLayers)
                        Fail(ECode::Capacity, S, TEXT("texture2darray exceeds 2048 layers"));
                }
                if (R.Size.X > 16384 || R.Size.Y > 16384)
                    Fail(ECode::Capacity, S, TEXT("Texture dimensions exceed the D3D12 limit of 16384"));
                Expect(TEXT(")"));
            }
            const int64 Plane = int64(R.Size.X) * R.Size.Y;
            if (Plane > MAX_int32 / R.Layers)
                Fail(ECode::Capacity, S, TEXT("Texture size exceeds addressable range"));
            else
                R.Capacity = static_cast<int32>(Plane * R.Layers);
        }
        else
        {
            Expect(TEXT("capacity"));
            Expect(TEXT("="));
            R.Capacity = CountOrBatch();
        }
        Expect(TEXT(")"));
        Expect(TEXT(";"));
        Plan.Resources.Add(MoveTemp(R));
    }
    void Action(const FDreamSourceSpan &S)
    {
        FDreamButtonAction A;
        A.Name = Unique(Symbols);
        Expect(TEXT("="));
        if (Accept(TEXT("held"))) A.Mode = EDreamButtonMode::Held;
        else if (Accept(TEXT("released"))) A.Mode = EDreamButtonMode::Released;
        else Expect(TEXT("pressed"));
        Expect(TEXT("("));
        do
        {
            const auto KeySpan = Token.Span;
            const FName KeyName = Name();
            const FKey Key(KeyName);
            if (!Key.IsValid() || Key.IsAnalog() || Key == EKeys::AnyKey)
                Fail(ECode::Declaration, KeySpan, TEXT("Expected a digital UE key, got '") + KeyName.ToString() + TEXT("'"));
            if (A.Keys.Contains(KeyName))
                Fail(ECode::Duplicate, KeySpan, TEXT("Duplicate action key '") + KeyName.ToString() + TEXT("'"));
            A.Keys.Add(KeyName);
        } while (bOk && Accept(TEXT(",")));
        Expect(TEXT(")"));
        Expect(TEXT(";"));
        Plan.Params.Add({A.Name, TEXT("uint"), 0, S});
        Plan.Actions.Add(MoveTemp(A));
    }
    void Parameter(const FDreamSourceSpan &S)
    {
        FDreamParamDecl P;
        P.Span = S;
        P.Name = Unique(Symbols);
        Expect(TEXT(":"));
        P.Type = Identifier();
        Expect(TEXT("="));
        if (Token.Kind != EToken::Number || Token.Text.IsEmpty())
        {
            Fail(ECode::Declaration, Token.Span, TEXT("Expected a numeric parameter default"));
            return;
        }
        if (!FDefaultValueHelper::ParseDouble(Token.Text, P.DefaultValue) || !FMath::IsFinite(P.DefaultValue))
            Fail(ECode::Declaration, Token.Span, TEXT("Invalid parameter default"));
        if (P.Type == TEXT("uint") &&
            (P.DefaultValue < 0 || P.DefaultValue > double(MAX_uint32) || P.DefaultValue != FMath::FloorToDouble(P.DefaultValue)))
            Fail(ECode::Declaration, Token.Span, TEXT("Default does not fit uint"));
        if (P.Type == TEXT("int") &&
            (P.DefaultValue < MIN_int32 || P.DefaultValue > MAX_int32 || P.DefaultValue != FMath::FloorToDouble(P.DefaultValue)))
            Fail(ECode::Declaration, Token.Span, TEXT("Default does not fit int"));
        if (P.Type != TEXT("float") && P.Type != TEXT("int") && P.Type != TEXT("uint"))
            Fail(ECode::Declaration, S, TEXT("Expected a float, int or uint parameter"));
        if (P.Type == TEXT("float") && !FMath::IsFinite(float(P.DefaultValue)))
            Fail(ECode::Declaration, Token.Span, TEXT("Default does not fit float"));
        Advance();
        Expect(TEXT(";"));
        Plan.Params.Add(MoveTemp(P));
    }
    void Record(const FDreamSourceSpan &S)
    {
        FDreamRecordDecl R;
        R.Span = S;
        R.Name = Unique(Symbols);
        if (BuiltinStride(R.Name.ToString()) || HalfTexelStride(R.Name.ToString()))
            Fail(ECode::Declaration, S, TEXT("Record shadows a built-in type"));
        Expect(TEXT("{"));
        TMap<FName, FDreamSourceSpan> Fields;
        while (bOk && !Accept(TEXT("}")))
        {
            FDreamRecordField F;
            F.Span = Token.Span;
            F.Type = Identifier();
            F.Name = Unique(Fields);
            Expect(TEXT(";"));
            const int32 Stride = BuiltinStride(F.Type);
            if (!Stride || F.Type == TEXT("DreamInstance"))
                Fail(ECode::Declaration, F.Span, TEXT("Record fields must be 32-bit scalar/vector types"));
            R.Stride += Stride;
            R.Fields.Add(MoveTemp(F));
        }
        if (!R.Stride || R.Stride > 2048)
            Fail(ECode::Declaration, S, TEXT("Record stride must be between 4 and 2048 bytes"));
        Plan.Records.Add(MoveTemp(R));
    }
    FIntVector Tuple(int32 Min)
    {
        Expect(TEXT("("));
        const int32 X = Integer(Min);
        Expect(TEXT(","));
        const int32 Y = Integer(Min);
        Expect(TEXT(","));
        const int32 Z = Integer(Min);
        Expect(TEXT(")"));
        return FIntVector(X, Y, Z);
    }
    void Kernel(const FDreamSourceSpan &S)
    {
        FDreamKernelDecl K;
        K.Span = S;
        K.Name = Unique(Symbols);
        K.SourceFile = Plan.SourceFile;
        Expect(TEXT("{"));
        TMap<FName, FDreamSourceSpan> Ports;
        bool bSource = false, bEntry = false;
        while (bOk && !Accept(TEXT("}")))
        {
            const FDreamSourceSpan At = Token.Span;
            if (Accept(TEXT("threads")))
            {
                if (K.bThreadsSpecified)
                    Fail(ECode::Duplicate, At, TEXT("Duplicate threads declaration"));
                K.bThreadsSpecified = true;
                Expect(TEXT("="));
                K.Threads = Tuple(1);
                if (K.Threads.X > 1024 || K.Threads.Y > 1024 || K.Threads.Z > 64 ||
                    int64(K.Threads.X) * K.Threads.Y * K.Threads.Z > 1024)
                    Fail(ECode::Kernel, At, TEXT("Thread-group dimensions exceed D3D12 limits"));
            }
            else if (Accept(TEXT("hlsl")))
            {
                if (bSource)
                    Fail(ECode::Kernel, At, TEXT("Multiple kernel source declarations"));
                Expect(TEXT("="));
                if (Token.Kind != EToken::Body)
                {
                    Fail(ECode::Kernel, Token.Span, TEXT("Expected triple-quoted HLSL"));
                    return;
                }
                bSource = true;
                K.SourceLine = Token.Span.Line;
                K.SourceColumn = Token.Span.Column + 3;
                K.Source = Token.Text;
                Advance();
            }
            else if (Accept(TEXT("source")))
            {
                if (bSource)
                    Fail(ECode::Kernel, At, TEXT("Multiple kernel source declarations"));
                bSource = true;
                K.bExternal = true;
                Expect(TEXT("="));
                Expect(TEXT("file"));
                Expect(TEXT("("));
                if (Token.Kind != EToken::Quoted)
                {
                    Fail(ECode::Kernel, Token.Span, TEXT("Expected a quoted HLSL file name"));
                    return;
                }
                const FString Path = FPaths::Combine(FPaths::GetPath(Plan.SourceFile), Token.Text);
                K.SourceFile = FPaths::ConvertRelativePathToFull(Path);
                FPaths::NormalizeFilename(K.SourceFile);
                FPaths::CollapseRelativeDirectories(K.SourceFile);
                if (!Options.RestrictedRoot.IsEmpty() &&
                    (!FPaths::IsRelative(Token.Text) || Token.Text.Contains(TEXT(":")) ||
                     !DreamCompute::Sources::IsAllowedFile(K.SourceFile, Options.RestrictedRoot, TEXT("hlsl"))))
                {
                    Fail(ECode::Path, Token.Span, TEXT("External kernels must stay within the source root"));
                    return;
                }
                if (Options.Dependencies) Options.Dependencies->AddUnique(K.SourceFile);
                if (!FFileHelper::LoadFileToString(K.Source, *K.SourceFile))
                    Fail(ECode::File, Token.Span, FString::Printf(TEXT("Unable to load HLSL file '%s'"), *K.SourceFile));
                Advance();
                Expect(TEXT(")"));
            }
            else if (Accept(TEXT("entry")))
            {
                if (bEntry)
                    Fail(ECode::Duplicate, At, TEXT("Duplicate entry declaration"));
                bEntry = true;
                Expect(TEXT("="));
                K.Entry = Identifier();
            }
            else
            {
                FDreamKernelPort P;
                P.Span = At;
                if (Accept(TEXT("read")))
                    P.Access = EDreamPortAccess::Read;
                else if (Accept(TEXT("write")))
                    P.Access = EDreamPortAccess::Write;
                else if (Accept(TEXT("readwrite")))
                    P.Access = EDreamPortAccess::ReadWrite;
                else if (Accept(TEXT("param")))
                    P.Access = EDreamPortAccess::Param;
                else
                {
                    Fail(ECode::Kernel, At, TEXT("Expected a kernel port, threads, hlsl, source or entry"));
                    return;
                }
                P.Name = Unique(Ports);
                Expect(TEXT(":"));
                if (P.Access == EDreamPortAccess::Param)
                    P.ElementType = Identifier();
                else
                    Shape(P.Kind, P.ElementType);
                K.Ports.Add(MoveTemp(P));
            }
            Expect(TEXT(";"));
        }
        if (!bSource || K.Source.TrimStartAndEnd().IsEmpty())
            Fail(ECode::Kernel, S, TEXT("Kernel source is empty"));
        if (!K.bExternal && !K.bThreadsSpecified)
            Fail(ECode::Kernel, S, TEXT("An inline kernel requires threads=(x,y,z)"));
        if (K.bExternal && !bEntry)
            Fail(ECode::Kernel, S, TEXT("An external kernel requires entry=FunctionName"));
        if (bEntry && !K.bExternal)
            Fail(ECode::Kernel, S, TEXT("entry is only valid for a full external HLSL unit"));
        Plan.Kernels.Add(MoveTemp(K));
    }
    FDreamPassDomain Domain()
    {
        FDreamPassDomain D;
        if (Accept(TEXT("one")))
            return D;
        if (Accept(TEXT("fixed")))
        {
            D.Kind = EDreamDomainKind::Fixed;
            D.Fixed = Tuple(0);
            return D;
        }
        if (Accept(TEXT("elements")))
            D.Kind = EDreamDomainKind::Elements;
        else if (Accept(TEXT("groups")))
            D.Kind = EDreamDomainKind::Groups;
        else if (Accept(TEXT("range")))
            D.Kind = EDreamDomainKind::Range;
        else if (Accept(TEXT("rect")))
            D.Kind = EDreamDomainKind::Rect;
        else
        {
            Fail(ECode::Domain, Token.Span, TEXT("Expected one, fixed, elements, groups, range or rect"));
            return D;
        }
        Expect(TEXT("("));
        D.Source = Name();
        if ((D.Kind == EDreamDomainKind::Range || D.Kind == EDreamDomainKind::Rect) && Accept(TEXT(",")))
            D.Expand = Integer();
        Expect(TEXT(")"));
        return D;
    }
    struct FPassTemplate
    {
        FDreamPassDecl Pass;
        FDreamSourceSpan NameSpan;
        TMap<FName, FDreamSourceSpan> Bindings;
    };

    FPassTemplate ParsePass(FName Trigger, const TArray<FName> &Watch)
    {
        FPassTemplate Result;
        auto &P = Result.Pass;
        P.Span = Token.Span;
        P.Trigger = Trigger;
        P.Watch = Watch;
        Expect(TEXT("pass"));
        Result.NameSpan = Token.Span;
        P.Name = Name();
        Expect(TEXT("{"));
        bool bRun = false, bOver = false;
        while (bOk && !Accept(TEXT("}")))
        {
            const FDreamSourceSpan At = Token.Span;
            if (Accept(TEXT("run")))
            {
                if (bRun)
                    Fail(ECode::Duplicate, At, TEXT("Duplicate run declaration"));
                bRun = true;
                Expect(TEXT("="));
                P.Kernel = Name();
            }
            else if (Accept(TEXT("over")))
            {
                if (bOver)
                    Fail(ECode::Duplicate, At, TEXT("Duplicate over declaration"));
                bOver = true;
                Expect(TEXT("="));
                P.Domain = Domain();
            }
            else
            {
                const FName Port = Name();
                Expect(TEXT("="));
                const FName ResourceName = Name();
                if (P.Bindings.Contains(Port))
                    Fail(ECode::Duplicate, At, TEXT("Duplicate port binding"));
                P.Bindings.Add(Port, ResourceName);
                Result.Bindings.Add(Port, At);
            }
            Expect(TEXT(";"));
        }
        if (!bRun || !bOver)
            Fail(ECode::Domain, P.Span, TEXT("Pass requires run and over"));
        Accept(TEXT(";"));
        return Result;
    }

    void EmitPass(FPassTemplate Item, int32 Iteration = INDEX_NONE)
    {
        if (!bOk)
            return;
        auto &P = Item.Pass;
        if (Plan.Passes.Num() >= MaxExpandedPasses)
        {
            Fail(ECode::Domain, P.Span, TEXT("Pipeline exceeds 4096 expanded passes"));
            return;
        }
        if (Iteration != INDEX_NONE)
        {
            const FString Generated = FString::Printf(TEXT("%s_%d"), *P.Name.ToString(), Iteration);
            if (Generated.Len() >= NAME_SIZE)
            {
                Fail(ECode::Domain, Item.NameSpan, TEXT("Expanded pass name too long"));
                return;
            }
            P.Name = FName(*Generated);
        }
        if (const auto *Earlier = PassNames.Find(P.Name))
        {
            Fail(ECode::Duplicate, Item.NameSpan, FString::Printf(TEXT("Duplicate name '%s' (first declared at line %d)"),
                                               *P.Name.ToString(), Earlier->Line));
            return;
        }
        PassNames.Add(P.Name, Item.NameSpan);
        BindingSpans.Add(P.Name, MoveTemp(Item.Bindings));
        Plan.Passes.Add(MoveTemp(P));
    }

    void Event()
    {
        const FName Trigger = Name();
        TArray<FName> Watch;
        if (Accept(TEXT("(")))
        {
            do
            {
                const FName Key = Name();
                if (Watch.Contains(Key))
                    Fail(ECode::Duplicate, Token.Span, TEXT("Duplicate changed key"));
                Watch.Add(Key);
            } while (bOk && Accept(TEXT(",")));
            Expect(TEXT(")"));
            if (Trigger != TEXT("changed"))
                Fail(ECode::Domain, Token.Span, TEXT("Watch keys are supported on changed(...) only"));
        }
        Expect(TEXT("{"));
        while (bOk && !Accept(TEXT("}")))
        {
            const auto At = Token.Span;
            if (!Accept(TEXT("repeat")))
            {
                EmitPass(ParsePass(Trigger, Watch));
                continue;
            }
            Expect(TEXT("("));
            const int32 Count = Integer(1);
            if (Count > 1024)
                Fail(ECode::Domain, At, TEXT("repeat count exceeds 1024"));
            Expect(TEXT(")"));
            Expect(TEXT("{"));
            // Parse the body once and expand in iteration order. Each emitted pass
            // keeps its original source locations for the normal validation path.
            TArray<FPassTemplate> Body;
            while (bOk && !Accept(TEXT("}")))
            {
                if (Accept(TEXT("repeat")))
                {
                    Fail(ECode::Domain, At, TEXT("Nested repeat is not supported"));
                    return;
                }
                if (Body.Num() >= (MaxExpandedPasses - Plan.Passes.Num()) / Count)
                {
                    Fail(ECode::Domain, At, TEXT("Pipeline exceeds 4096 expanded passes"));
                    return;
                }
                Body.Add(ParsePass(Trigger, Watch));
            }
            if (Body.IsEmpty())
                Fail(ECode::Domain, At, TEXT("repeat requires at least one pass"));
            Accept(TEXT(";"));
            for (int32 I = 0; bOk && I < Count; ++I)
                for (const auto &Item : Body)
                    EmitPass(Item, I);
        }
    }
    void Output(const FDreamSourceSpan &S)
    {
        const FName OutputName = Unique(Symbols);
        Expect(TEXT("="));
        if (Accept(TEXT("triangle_mesh")))
        {
            FDreamTriangleMeshOutputDecl Mesh;
            Mesh.Name = OutputName;
            Mesh.Span = S;
            Expect(TEXT("("));
            Mesh.Material = Name();
            Expect(TEXT(","));
            Mesh.Positions = Name();
            Expect(TEXT(","));
            Mesh.Normals = Name();
            Expect(TEXT(","));
            Mesh.Indices = Name();
            Expect(TEXT(","));
            Mesh.IndexCount = Name();
            Expect(TEXT(")"));
            Expect(TEXT(";"));
            Plan.TriangleMeshOutputs.Add(MoveTemp(Mesh));
            return;
        }
        if (Accept(TEXT("events")))
        {
            FDreamEventOutputDecl E;
            E.Name = OutputName;
            E.Span = S;
            Expect(TEXT("("));
            E.Buffer = Name();
            Expect(TEXT(","));
            E.Count = Name();
            Expect(TEXT(","));
            Expect(TEXT("limit"));
            Expect(TEXT("="));
            E.Limit = Integer(1);
            Expect(TEXT(")"));
            Expect(TEXT(";"));
            Plan.EventOutputs.Add(MoveTemp(E));
            return;
        }
        if (!Accept(TEXT("instances")))
        {
            Fail(ECode::Output, Token.Span, TEXT("Expected instances(...), triangle_mesh(...) or events(...) output"));
            return;
        }
        FDreamOutputDecl O;
        O.Span = S;
        O.Name = OutputName;
        Expect(TEXT("("));
        O.Mesh = Name();
        Expect(TEXT(","));
        O.Instances = Name();
        if (Accept(TEXT(",")))
        {
            const FName Third = Name();
            if (Third == TEXT("per_site") && Accept(TEXT("=")))
                O.RowsPerSite = Integer(1);
            else
            {
                O.Count = Third;
                if (Accept(TEXT(",")))
                {
                    Expect(TEXT("per_site"));
                    Expect(TEXT("="));
                    O.RowsPerSite = Integer(1);
                }
            }
        }
        Expect(TEXT(")"));
        Expect(TEXT(";"));
        Plan.Outputs.Add(MoveTemp(O));
    }
    bool Validate();
};

}
