#include "DreamPipelineLanguage.h"

#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

namespace DreamDCS
{
enum class EToken : uint8
{
    End,
    Name,
    Number,
    Symbol,
    Quoted,
    Body
};
struct FToken
{
    EToken Kind = EToken::End;
    FString Text;
    FDreamSourceSpan Span;
};

FString Diagnostic(const FDreamSourceSpan &S, const FString &Message)
{
    return FString::Printf(TEXT("%s:%d:%d: %s"), *S.File, S.Line, S.Column, *Message);
}

bool IsNameStart(TCHAR C)
{
    return (C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || C == '_';
}

// Inline wrappers may return before reaching the user's code for out-of-domain
// lanes. A synchronization intrinsic must be reached by every lane in a group.
bool FindGroupRendezvous(const FDreamKernelDecl &Kernel, FDreamSourceSpan &Out)
{
    const FString &Text = Kernel.Source;
    bool bLineComment = false;
    bool bBlockComment = false;
    TCHAR Quote = 0;
    int32 Line = Kernel.SourceLine;
    int32 Column = Kernel.SourceColumn;
    for (int32 I = 0; I < Text.Len();)
    {
        const TCHAR C = Text[I];
        const TCHAR Next = Text.IsValidIndex(I + 1) ? Text[I + 1] : TCHAR(0);
        if (C == '\n')
        {
            ++Line;
            Column = 1;
            ++I;
            bLineComment = false;
            continue;
        }
        if (bLineComment)
        {
            ++I;
            ++Column;
            continue;
        }
        if (bBlockComment)
        {
            if (C == '*' && Next == '/')
            {
                bBlockComment = false;
                I += 2;
                Column += 2;
            }
            else
            {
                ++I;
                ++Column;
            }
            continue;
        }
        if (Quote)
        {
            if (C == '\\' && Next && Next != '\n')
            {
                I += 2;
                Column += 2;
                continue;
            }
            if (C == Quote)
                Quote = 0;
            ++I;
            ++Column;
            continue;
        }
        if (C == '/' && Next == '/')
        {
            bLineComment = true;
            I += 2;
            Column += 2;
            continue;
        }
        if (C == '/' && Next == '*')
        {
            bBlockComment = true;
            I += 2;
            Column += 2;
            continue;
        }
        if (C == '"' || C == '\'')
        {
            Quote = C;
            ++I;
            ++Column;
            continue;
        }
        if (IsNameStart(C))
        {
            const int32 Start = I++;
            while (I < Text.Len() && (IsNameStart(Text[I]) || FChar::IsDigit(Text[I])))
                ++I;
            const FStringView Word(*Text + Start, I - Start);
            if (Word == TEXT("GroupMemoryBarrierWithGroupSync") || Word == TEXT("DeviceMemoryBarrierWithGroupSync") ||
                Word == TEXT("AllMemoryBarrierWithGroupSync"))
            {
                Out = {Kernel.SourceFile, Line, Column, Line, Column + I - Start};
                return true;
            }
            Column += I - Start;
            continue;
        }
        ++I;
        ++Column;
    }
    return false;
}

class FLexer
{
  public:
    FLexer(const FString &InFile, const FString &InText) : File(InFile), Source(InText) {}

    FToken Next()
    {
        for (;;)
        {
            while (FChar::IsWhitespace(Peek()))
                Step();
            if (Peek() == '/' && Peek(1) == '/')
            {
                while (Peek() && Peek() != '\n')
                    Step();
            }
            else if (Peek() == '/' && Peek(1) == '*')
            {
                const FDreamSourceSpan Start = Here();
                Step();
                Step();
                while (Peek() && !(Peek() == '*' && Peek(1) == '/'))
                    Step();
                if (!Peek())
                {
                    Error = Diagnostic(Start, TEXT("Unterminated block comment"));
                    break;
                }
                Step();
                Step();
            }
            else
                break;
        }
        FToken T;
        T.Span = Here();
        const int32 Start = Offset;
        const TCHAR C = Peek();
        if (!C)
            return T;
        if (IsNameStart(C))
        {
            T.Kind = EToken::Name;
            do
            {
                Step();
            } while (IsNameStart(Peek()) || FChar::IsDigit(Peek()));
        }
        else if (FChar::IsDigit(C) || C == '.' || ((C == '-' || C == '+') && (FChar::IsDigit(Peek(1)) || Peek(1) == '.')))
        {
            T.Kind = EToken::Number;
            if (C == '+' || C == '-')
                Step();
            const bool bLeadingDigits = FChar::IsDigit(Peek());
            while (FChar::IsDigit(Peek()))
                Step();
            if (Peek() == '.')
            {
                Step();
                if (!bLeadingDigits && !FChar::IsDigit(Peek()))
                    Error = Diagnostic(T.Span, TEXT("Number requires a digit"));
                while (FChar::IsDigit(Peek()))
                    Step();
            }
            if (Peek() == 'e' || Peek() == 'E')
            {
                Step();
                if (Peek() == '+' || Peek() == '-')
                    Step();
                if (!FChar::IsDigit(Peek()))
                    Error = Diagnostic(T.Span, TEXT("Exponent requires a digit"));
                while (FChar::IsDigit(Peek()))
                    Step();
            }
        }
        else if (C == '"')
        {
            const bool bTriple = Peek(1) == '"' && Peek(2) == '"';
            T.Kind = bTriple ? EToken::Body : EToken::Quoted;
            Step();
            if (bTriple)
            {
                Step();
                Step();
            }
            const int32 Contents = Offset;
            while (Peek())
            {
                if (Peek() == '"' && (!bTriple || (Peek(1) == '"' && Peek(2) == '"')))
                    break;
                if (!bTriple && (Peek() == '\n' || Peek() == '\r'))
                    break;
                Step();
            }
            T.Text = Source.Mid(Contents, Offset - Contents);
            if (Peek() != '"')
                Error =
                    Diagnostic(T.Span, bTriple ? TEXT("Unterminated triple-quoted HLSL body") : TEXT("Unterminated file name"));
            else
            {
                Step();
                if (bTriple)
                {
                    Step();
                    Step();
                }
            }
            T.Span.EndLine = Line;
            T.Span.EndColumn = Column;
            return T;
        }
        else
        {
            T.Kind = EToken::Symbol;
            Step();
        }
        T.Text = Source.Mid(Start, Offset - Start);
        T.Span.EndLine = Line;
        T.Span.EndColumn = Column;
        return T;
    }

    FString Error;

  private:
    const FString &File;
    const FString &Source;
    int32 Offset = 0, Line = 1, Column = 1;
    TCHAR Peek(int32 N = 0) const
    {
        return Source.IsValidIndex(Offset + N) ? Source[Offset + N] : TCHAR(0);
    }
    FDreamSourceSpan Here() const
    {
        return {File, Line, Column, Line, Column};
    }
    void Step()
    {
        if (Source[Offset++] == '\n')
        {
            ++Line;
            Column = 1;
        }
        else
            ++Column;
    }
};

int32 BuiltinStride(const FString &Type)
{
    if (Type == TEXT("DreamInstance"))
        return 48;
    for (const TCHAR *Base : {TEXT("float"), TEXT("int"), TEXT("uint")})
    {
        const FString Prefix(Base);
        if (Type == Prefix)
            return 4;
        if (Type.StartsWith(Prefix, ESearchCase::CaseSensitive) && Type.Len() == Prefix.Len() + 1)
        {
            const TCHAR Digit = Type[Prefix.Len()];
            if (Digit >= '2' && Digit <= '4')
                return 4 * (Digit - '0');
        }
    }
    return 0;
}

int32 HalfTexelStride(const FString &Type)
{
    if (Type == TEXT("half")) return 2;
    if (Type == TEXT("half2")) return 4;
    if (Type == TEXT("half4")) return 8;
    return 0;
}

FString HashString(const FString &Text)
{
    FTCHARToUTF8 Bytes(*Text);
    return FMD5::HashBytes(reinterpret_cast<const uint8 *>(Bytes.Get()), Bytes.Length());
}

const TCHAR *KindName(EDreamResourceKind K)
{
    return K == EDreamResourceKind::Buffer           ? TEXT("buffer")
           : K == EDreamResourceKind::Counter        ? TEXT("counter")
           : K == EDreamResourceKind::Texture3D      ? TEXT("texture3d")
           : K == EDreamResourceKind::Texture2DArray ? TEXT("texture2darray")
                                                     : TEXT("texture2d");
}
const TCHAR *LifeName(EDreamResourceLife K)
{
    return K == EDreamResourceLife::Input ? TEXT("input") : K == EDreamResourceLife::State ? TEXT("state") : TEXT("temp");
}

class FParser
{
  public:
    FParser(const FString &Filename, const FString &Source, FString &OutError, int32 InBatchSize)
        : Lexer(Filename, Source), Error(OutError), BatchSize(InBatchSize)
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
                Fail(Token.Span, TEXT("Expected input, state, temp, param, action, record, hlslfun, on or output"));
            Accept(TEXT(";"));
        }
        if (bOk && Token.Kind != EToken::End)
            Fail(Token.Span, TEXT("Unexpected text after pipeline"));
        return bOk && Validate();
    }

    FDreamPipelinePlan Plan;
    bool bUsesBatch = false;

  private:
    FLexer Lexer;
    FString &Error;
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
        if (!Lexer.Error.IsEmpty() && bOk)
        {
            bOk = false;
            Error = Lexer.Error;
        }
    }
    void Fail(const FDreamSourceSpan &S, const FString &Text)
    {
        if (bOk)
            Error = Diagnostic(S, Text);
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
            Fail(Token.Span, FString::Printf(TEXT("Expected '%s', got '%s'"), Text, *Token.Text));
    }
    FString Identifier()
    {
        if (Token.Kind != EToken::Name)
        {
            Fail(Token.Span, TEXT("Expected an identifier"));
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
            Fail(S, TEXT("Identifier too long"));
            return NAME_None;
        }
        const FName Id(*Spelling);
        if (Id.IsNone())
            Fail(S, TEXT("Name 'None' is reserved"));
        return Id;
    }
    FName Unique(TMap<FName, FDreamSourceSpan> &Names)
    {
        const auto S = Token.Span;
        const FName Id = Name();
        if (const auto *Earlier = Names.Find(Id))
            Fail(S, FString::Printf(TEXT("Duplicate name '%s' (first declared at line %d)"), *Id.ToString(), Earlier->Line));
        Names.Add(Id, S);
        return Id;
    }
    int32 Integer(int32 Min = 0)
    {
        if (Token.Kind != EToken::Number || !Token.Text.IsNumeric() || Token.Text.Contains(TEXT(".")) ||
            Token.Text.Contains(TEXT("e"), ESearchCase::IgnoreCase))
        {
            Fail(Token.Span, TEXT("Expected an integer"));
            return Min;
        }
        const int64 Value = FCString::Atoi64(*Token.Text);
        if (Value < Min || Value > MAX_int32)
        {
            Fail(Token.Span, TEXT("Integer out of range"));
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
            Fail(At, TEXT("batch must be in [1,2048]"));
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
            Fail(Token.Span, TEXT("Expected buffer<T>, texture2d<T>, texture2darray<T>, texture3d<T>, or counter"));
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
                Fail(S, TEXT("A texture3d resource must be a read-only input"));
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
                    Fail(S, TEXT("texture2darray requires size=(width,height,layers)"));
                if (Life == EDreamResourceLife::Temp)
                    Fail(S, TEXT("An external texture cannot be temporary"));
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
                        Fail(S, TEXT("texture2darray exceeds 2048 layers"));
                }
                if (R.Size.X > 16384 || R.Size.Y > 16384)
                    Fail(S, TEXT("Texture dimensions exceed the D3D12 limit of 16384"));
                Expect(TEXT(")"));
            }
            const int64 Plane = int64(R.Size.X) * R.Size.Y;
            if (Plane > MAX_int32 / R.Layers)
                Fail(S, TEXT("Texture size exceeds addressable range"));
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
                Fail(KeySpan, TEXT("Expected a digital UE key, got '") + KeyName.ToString() + TEXT("'"));
            if (A.Keys.Contains(KeyName))
                Fail(KeySpan, TEXT("Duplicate action key '") + KeyName.ToString() + TEXT("'"));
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
            Fail(Token.Span, TEXT("Expected a numeric parameter default"));
            return;
        }
        if (!FDefaultValueHelper::ParseDouble(Token.Text, P.DefaultValue) || !FMath::IsFinite(P.DefaultValue))
            Fail(Token.Span, TEXT("Invalid parameter default"));
        if (P.Type == TEXT("uint") &&
            (P.DefaultValue < 0 || P.DefaultValue > double(MAX_uint32) || P.DefaultValue != FMath::FloorToDouble(P.DefaultValue)))
            Fail(Token.Span, TEXT("Default does not fit uint"));
        if (P.Type == TEXT("int") &&
            (P.DefaultValue < MIN_int32 || P.DefaultValue > MAX_int32 || P.DefaultValue != FMath::FloorToDouble(P.DefaultValue)))
            Fail(Token.Span, TEXT("Default does not fit int"));
        if (P.Type != TEXT("float") && P.Type != TEXT("int") && P.Type != TEXT("uint"))
            Fail(S, TEXT("Expected a float, int or uint parameter"));
        if (P.Type == TEXT("float") && !FMath::IsFinite(float(P.DefaultValue)))
            Fail(Token.Span, TEXT("Default does not fit float"));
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
            Fail(S, TEXT("Record shadows a built-in type"));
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
                Fail(F.Span, TEXT("Record fields must be 32-bit scalar/vector types"));
            R.Stride += Stride;
            R.Fields.Add(MoveTemp(F));
        }
        if (!R.Stride || R.Stride > 2048)
            Fail(S, TEXT("Record stride must be between 4 and 2048 bytes"));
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
                    Fail(At, TEXT("Duplicate threads declaration"));
                K.bThreadsSpecified = true;
                Expect(TEXT("="));
                K.Threads = Tuple(1);
                if (K.Threads.X > 1024 || K.Threads.Y > 1024 || K.Threads.Z > 64 ||
                    int64(K.Threads.X) * K.Threads.Y * K.Threads.Z > 1024)
                    Fail(At, TEXT("Thread-group dimensions exceed D3D12 limits"));
            }
            else if (Accept(TEXT("hlsl")))
            {
                if (bSource)
                    Fail(At, TEXT("Multiple kernel source declarations"));
                Expect(TEXT("="));
                if (Token.Kind != EToken::Body)
                {
                    Fail(Token.Span, TEXT("Expected triple-quoted HLSL"));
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
                    Fail(At, TEXT("Multiple kernel source declarations"));
                bSource = true;
                K.bExternal = true;
                Expect(TEXT("="));
                Expect(TEXT("file"));
                Expect(TEXT("("));
                if (Token.Kind != EToken::Quoted)
                {
                    Fail(Token.Span, TEXT("Expected a quoted HLSL file name"));
                    return;
                }
                const FString Path = FPaths::Combine(FPaths::GetPath(Plan.SourceFile), Token.Text);
                K.SourceFile = FPaths::ConvertRelativePathToFull(Path);
                FPaths::NormalizeFilename(K.SourceFile);
                FPaths::CollapseRelativeDirectories(K.SourceFile);
                if (!FFileHelper::LoadFileToString(K.Source, *K.SourceFile))
                    Fail(Token.Span, FString::Printf(TEXT("Unable to load HLSL file '%s'"), *K.SourceFile));
                Advance();
                Expect(TEXT(")"));
            }
            else if (Accept(TEXT("entry")))
            {
                if (bEntry)
                    Fail(At, TEXT("Duplicate entry declaration"));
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
                    Fail(At, TEXT("Expected a kernel port, threads, hlsl, source or entry"));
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
            Fail(S, TEXT("Kernel source is empty"));
        if (!K.bExternal && !K.bThreadsSpecified)
            Fail(S, TEXT("An inline kernel requires threads=(x,y,z)"));
        if (K.bExternal && !bEntry)
            Fail(S, TEXT("An external kernel requires entry=FunctionName"));
        if (bEntry && !K.bExternal)
            Fail(S, TEXT("entry is only valid for a full external HLSL unit"));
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
            Fail(Token.Span, TEXT("Expected one, fixed, elements, groups, range or rect"));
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
                    Fail(At, TEXT("Duplicate run declaration"));
                bRun = true;
                Expect(TEXT("="));
                P.Kernel = Name();
            }
            else if (Accept(TEXT("over")))
            {
                if (bOver)
                    Fail(At, TEXT("Duplicate over declaration"));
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
                    Fail(At, TEXT("Duplicate port binding"));
                P.Bindings.Add(Port, ResourceName);
                Result.Bindings.Add(Port, At);
            }
            Expect(TEXT(";"));
        }
        if (!bRun || !bOver)
            Fail(P.Span, TEXT("Pass requires run and over"));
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
            Fail(P.Span, TEXT("Pipeline exceeds 4096 expanded passes"));
            return;
        }
        if (Iteration != INDEX_NONE)
        {
            const FString Generated = FString::Printf(TEXT("%s_%d"), *P.Name.ToString(), Iteration);
            if (Generated.Len() >= NAME_SIZE)
            {
                Fail(Item.NameSpan, TEXT("Expanded pass name too long"));
                return;
            }
            P.Name = FName(*Generated);
        }
        if (const auto *Earlier = PassNames.Find(P.Name))
        {
            Fail(Item.NameSpan, FString::Printf(TEXT("Duplicate name '%s' (first declared at line %d)"),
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
                    Fail(Token.Span, TEXT("Duplicate changed key"));
                Watch.Add(Key);
            } while (bOk && Accept(TEXT(",")));
            Expect(TEXT(")"));
            if (Trigger != TEXT("changed"))
                Fail(Token.Span, TEXT("Watch keys are supported on changed(...) only"));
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
                Fail(At, TEXT("repeat count exceeds 1024"));
            Expect(TEXT(")"));
            Expect(TEXT("{"));
            // Parse the body once and expand in iteration order. Each emitted pass
            // keeps its original source locations for the normal validation path.
            TArray<FPassTemplate> Body;
            while (bOk && !Accept(TEXT("}")))
            {
                if (Accept(TEXT("repeat")))
                {
                    Fail(At, TEXT("Nested repeat is not supported"));
                    return;
                }
                if (Body.Num() >= (MaxExpandedPasses - Plan.Passes.Num()) / Count)
                {
                    Fail(At, TEXT("Pipeline exceeds 4096 expanded passes"));
                    return;
                }
                Body.Add(ParsePass(Trigger, Watch));
            }
            if (Body.IsEmpty())
                Fail(At, TEXT("repeat requires at least one pass"));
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
            Fail(Token.Span, TEXT("Expected instances(...), triangle_mesh(...) or events(...) output"));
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

bool FParser::Validate()
{
    TMap<FString, int32> RecordStrides;
    for (const auto &R : Plan.Records)
        RecordStrides.Add(R.Name.ToString(), R.Stride);
    auto StrideOf = [&](EDreamResourceKind Kind, const FString &T)
    {
        if (Kind == EDreamResourceKind::Texture2D || Kind == EDreamResourceKind::Texture2DArray)
            if (const int32 HalfBytes = HalfTexelStride(T))
                return HalfBytes;
        if (Kind != EDreamResourceKind::Buffer && Kind != EDreamResourceKind::Counter)
        {
            if (T != TEXT("float") && T != TEXT("float2") && T != TEXT("float4") &&
                T != TEXT("uint") && T != TEXT("uint2") && T != TEXT("uint4") && T != TEXT("int"))
                return 0;
            return BuiltinStride(T);
        }
        const int32 Basic = BuiltinStride(T);
        return Basic ? Basic : RecordStrides.FindRef(T);
    };
    for (auto &R : Plan.Resources)
    {
        R.Stride = StrideOf(R.Kind, R.ElementType);
        if (!R.Stride)
        {
            Fail(R.Span, TEXT("Unknown element type '") + R.ElementType + TEXT("' for ") + KindName(R.Kind));
            return false;
        }
        if (int64(R.Stride) * R.Capacity > MAX_int32)
        {
            Fail(R.Span, TEXT("Resource allocation exceeds 2 GiB"));
            return false;
        }
        if (R.Kind == EDreamResourceKind::Counter)
        {
            const auto *Owner = Plan.FindResource(R.CounterFor);
            if (!Owner || Owner->Kind != EDreamResourceKind::Buffer)
            {
                Fail(R.Span, TEXT("Counter must name an existing buffer in of=..."));
                return false;
            }
        }
    }
    for (const auto &K : Plan.Kernels)
    {
        FDreamSourceSpan Rendezvous;
        if (!K.bExternal && FindGroupRendezvous(K, Rendezvous))
        {
            Fail(Rendezvous,
                 TEXT("A group synchronization barrier requires a full external entry; guard individual memory accesses there"));
            return false;
        }
        for (const auto &Port : K.Ports)
        {
            if (!StrideOf(Port.Kind, Port.ElementType))
            {
                Fail(Port.Span, TEXT("Unknown port element type '") + Port.ElementType + TEXT("' for ") + KindName(Port.Kind));
                return false;
            }
            if (Port.Access == EDreamPortAccess::Param && Port.ElementType != TEXT("float") && Port.ElementType != TEXT("uint") &&
                Port.ElementType != TEXT("int"))
            {
                Fail(Port.Span, TEXT("Scalar kernel parameter must be float, uint or int"));
                return false;
            }
            if (Port.Kind == EDreamResourceKind::Texture3D && Port.Access != EDreamPortAccess::Read)
            {
                Fail(Port.Span, TEXT("A texture3d port must be read-only"));
                return false;
            }
            if (Port.Kind == EDreamResourceKind::Texture3D && Port.Name == TEXT("DcsActiveCounter"))
            {
                Fail(Port.Span, TEXT("DcsActiveCounter is reserved for indirect dispatch"));
                return false;
            }
            if (!K.bExternal &&
                (Port.Name == TEXT("Index") || Port.Name == TEXT("Cell") || Port.Name == TEXT("ActiveCount") ||
                 Port.Name == TEXT("Id") || Port.Name == TEXT("DreamGlobals") || Port.Name == TEXT("DreamKernelMain") ||
                 Port.Name.ToString().StartsWith(TEXT("Dcs"), ESearchCase::CaseSensitive)))
            {
                Fail(Port.Span, TEXT("Port name collides with an inline kernel builtin"));
                return false;
            }
        }
    }
    for (const auto &P : Plan.Passes)
    {
        const auto *K = Plan.FindKernel(P.Kernel);
        if (!K)
        {
            Fail(P.Span, TEXT("Unknown hlslfun '") + P.Kernel.ToString() + TEXT("'"));
            return false;
        }
        for (const auto &Entry : P.Bindings)
        {
            if (!K->Ports.ContainsByPredicate(
                    [&](const FDreamKernelPort &Port)
                    { return Port.Name.ToString().Equals(Entry.Key.ToString(), ESearchCase::CaseSensitive); }))
            {
                Fail(BindingSpans.FindChecked(P.Name).FindChecked(Entry.Key),
                     TEXT("Unknown port '") + Entry.Key.ToString() + TEXT("' on ") + P.Kernel.ToString());
                return false;
            }
        }
        TSet<FName> Reads, Writes;
        for (const auto &Port : K->Ports)
        {
            const FName *Bound = P.Bindings.Find(Port.Name);
            if (!Bound)
            {
                Fail(P.Span, TEXT("Missing binding for '") + Port.Name.ToString() + TEXT("'"));
                return false;
            }
            const auto &At = BindingSpans.FindChecked(P.Name).FindChecked(Port.Name);
            if (Port.Access == EDreamPortAccess::Param)
            {
                const auto *Scalar = Plan.FindParam(*Bound);
                if (!Scalar || Scalar->Type != Port.ElementType)
                {
                    Fail(At,
                         TEXT("Scalar binding requires ") + Port.ElementType + TEXT(" for '") + Port.Name.ToString() + TEXT("'"));
                    return false;
                }
                continue;
            }
            const auto *R = Plan.FindResource(*Bound);
            const bool bCounterBuffer = R && R->Kind == EDreamResourceKind::Counter && Port.Kind == EDreamResourceKind::Buffer;
            if (!R || (R->Kind != Port.Kind && !bCounterBuffer) || R->ElementType != Port.ElementType)
            {
                Fail(At,
                     TEXT("Resource binding for '") + Port.Name.ToString() + TEXT("' must match its storage and element type"));
                return false;
            }
            if (Port.Access != EDreamPortAccess::Read && R->Life == EDreamResourceLife::Input)
            {
                Fail(At, TEXT("Imported inputs are read-only: ") + R->Name.ToString());
                return false;
            }
            if (Writes.Contains(R->Name) || (Reads.Contains(R->Name) && Port.Access != EDreamPortAccess::Read))
            {
                Fail(At, TEXT("Aliased writes to '") + R->Name.ToString() +
                             TEXT("' in the same pass; declare a single readwrite port"));
                return false;
            }
            if (Port.Access != EDreamPortAccess::Read)
                Writes.Add(R->Name);
            if (Port.Access != EDreamPortAccess::Write)
                Reads.Add(R->Name);
        }
        if (P.Domain.Kind == EDreamDomainKind::Elements)
        {
            const auto *Source = Plan.FindResource(P.Domain.Source);
            if (!Source)
            {
                Fail(P.Span, TEXT("Unknown elements() resource '") + P.Domain.Source.ToString() + TEXT("'"));
                return false;
            }
            if (Source->Kind == EDreamResourceKind::Texture3D)
            {
                Fail(P.Span, TEXT("Use fixed(x,y,z) or a different resource to dispatch a texture3d reader"));
                return false;
            }
        }
        if (P.Domain.Kind == EDreamDomainKind::Groups)
        {
            const auto* Count = Plan.FindResource(P.Domain.Source);
            if (!Count || Count->Kind != EDreamResourceKind::Counter)
            {
                Fail(P.Span, TEXT("groups() requires a GPU counter"));
                return false;
            }
            if (!K->bExternal && K->Ports.ContainsByPredicate([](const FDreamKernelPort& Port) {
                return Port.Name == TEXT("GroupId") || Port.Name == TEXT("GroupThreadId") || Port.Name == TEXT("GroupLane");
            }))
            {
                Fail(P.Span, TEXT("Port name collides with a groups() builtin"));
                return false;
            }
        }
    }

    // A temporary exists only in this invocation of the graph. Check dependencies
    // for each possible individual event (including an unmatched changed key).
    TMap<FName, TSet<FName>> TriggerKeys;
    for (const auto &P : Plan.Passes)
    {
        auto &Keys = TriggerKeys.FindOrAdd(P.Trigger);
        Keys.Add(NAME_None);
        for (const FName Key : P.Watch)
            Keys.Add(Key);
    }
    for (const auto &Group : TriggerKeys)
    {
        for (FName Key : Group.Value)
        {
            TSet<FName> Produced;
            for (const auto &P : Plan.Passes)
            {
                if (P.Trigger != Group.Key || (!P.Watch.IsEmpty() && !P.Watch.Contains(Key)))
                    continue;
                auto RequireReady = [&](const FDreamResourceDecl *R)
                {
                    if (R && R->Life == EDreamResourceLife::Temp && !Produced.Contains(R->Name))
                    {
                        Fail(P.Span, TEXT("Transient '") + R->Name.ToString() +
                                         TEXT("' is read before it is produced for event ") + Group.Key.ToString() +
                                         (Key.IsNone() ? FString{} : TEXT("(") + Key.ToString() + TEXT(")")));
                        return false;
                    }
                    return true;
                };
                if (P.Domain.Kind == EDreamDomainKind::Elements || P.Domain.Kind == EDreamDomainKind::Groups)
                {
                    const auto *R = Plan.FindResource(P.Domain.Source);
                    if (R->Kind == EDreamResourceKind::Counter && !RequireReady(R))
                        return false;
                }
                const FDreamKernelDecl *K = Plan.FindKernel(P.Kernel);
                for (const auto &Port : K->Ports)
                    if (Port.Access == EDreamPortAccess::Read || Port.Access == EDreamPortAccess::ReadWrite)
                        if (!RequireReady(Plan.FindResource(P.Bindings.FindChecked(Port.Name))))
                            return false;
                for (const auto &Port : K->Ports)
                    if (Port.Access == EDreamPortAccess::Write || Port.Access == EDreamPortAccess::ReadWrite)
                        Produced.Add(P.Bindings.FindChecked(Port.Name));
            }
        }
    }
    for (const auto &O : Plan.Outputs)
    {
        const auto *R = Plan.FindResource(O.Instances);
        if (!R || R->Life != EDreamResourceLife::State || R->Kind != EDreamResourceKind::Buffer ||
            R->ElementType != TEXT("DreamInstance"))
        {
            Fail(O.Span, TEXT("instances() requires a persistent buffer<DreamInstance>"));
            return false;
        }
        if (O.RowsPerSite > R->Capacity)
        {
            Fail(O.Span, TEXT("per_site exceeds the instance buffer capacity"));
            return false;
        }
        if (!O.Count.IsNone())
        {
            const auto *Count = Plan.FindResource(O.Count);
            if (!Count || Count->Kind != EDreamResourceKind::Counter || Count->Life != EDreamResourceLife::State ||
                Count->CounterFor != R->Name)
            {
                Fail(O.Span, TEXT("instances() count must be a persistent counter attached to the instance buffer"));
                return false;
            }
        }
    }
    for (const auto &Mesh : Plan.TriangleMeshOutputs)
    {
        const auto PersistentBuffer = [&](FName Name, const TCHAR* Type)
        {
            const auto* R = Plan.FindResource(Name);
            return R && R->Life == EDreamResourceLife::State && R->Kind == EDreamResourceKind::Buffer &&
                   R->ElementType == Type ? R : nullptr;
        };
        const auto* Positions = PersistentBuffer(Mesh.Positions, TEXT("float4"));
        const auto* Normals = PersistentBuffer(Mesh.Normals, TEXT("float4"));
        if (!Positions || !Normals || Positions->Capacity != Normals->Capacity)
        {
            Fail(Mesh.Span, TEXT("triangle_mesh() positions and normals require equal-capacity persistent buffer<float4> streams"));
            return false;
        }
        if (!PersistentBuffer(Mesh.Indices, TEXT("uint")))
        {
            Fail(Mesh.Span, TEXT("triangle_mesh() indices require a persistent buffer<uint>"));
            return false;
        }
        const auto* Count = Plan.FindResource(Mesh.IndexCount);
        if (!Count || Count->Life != EDreamResourceLife::State || Count->Kind != EDreamResourceKind::Counter ||
            Count->CounterFor != Mesh.Indices)
        {
            Fail(Mesh.Span, TEXT("triangle_mesh() index count must be a persistent counter attached to the index buffer"));
            return false;
        }
    }
    for (const auto &O : Plan.EventOutputs)
    {
        const auto *Data = Plan.FindResource(O.Buffer);
        if (!Data || Data->Life != EDreamResourceLife::State || Data->Kind != EDreamResourceKind::Buffer)
        {
            Fail(O.Span, TEXT("events() requires a persistent event buffer"));
            return false;
        }
        const auto *Count = Plan.FindResource(O.Count);
        if (!Count || Count->Life != EDreamResourceLife::State || Count->Kind != EDreamResourceKind::Counter ||
            Count->CounterFor != O.Buffer)
        {
            Fail(O.Span, TEXT("events() count must be a persistent counter attached to the event buffer"));
            return false;
        }
        if (O.Limit > Data->Capacity)
        {
            Fail(O.Span, TEXT("events() limit exceeds the event buffer capacity"));
            return false;
        }
    }
    if (Plan.Passes.IsEmpty())
    {
        Fail(Token.Span, TEXT("Pipeline has no executable pass"));
        return false;
    }

    // State schema is canonical by name; reordering independent declarations
    // does not erase persistent buffers. Include the field schema, not just stride.
    TArray<FString> Schema;
    for (const auto &R : Plan.Resources)
    {
        if (R.Life == EDreamResourceLife::Temp)
            continue;
        FString Row = FString::Printf(TEXT("%s|%s|%s|%s|%d|%d|%d|%s"), LifeName(R.Life), *R.Name.ToString(), KindName(R.Kind),
                                      *R.ElementType, R.Capacity, R.Size.X, R.Size.Y, *R.CounterFor.ToString());
        if (R.Kind == EDreamResourceKind::Texture2DArray)
            Row += FString::Printf(TEXT("|layers=%d"), R.Layers);
        for (const auto &Record : Plan.Records)
            if (Record.Name.ToString() == R.ElementType)
                for (const auto &F : Record.Fields)
                    Row += TEXT("|") + F.Type + TEXT(":") + F.Name.ToString();
        Schema.Add(MoveTemp(Row));
    }
    Schema.Sort();
    Plan.LayoutHash = HashString(FString::Join(Schema, TEXT("\n")));
    return true;
}
} // namespace DreamDCS

const FDreamResourceDecl *FDreamPipelinePlan::FindResource(FName Key) const
{
    return Resources.FindByPredicate([Key](const FDreamResourceDecl &Item) { return Item.Name == Key; });
}
const FDreamKernelDecl *FDreamPipelinePlan::FindKernel(FName Key) const
{
    return Kernels.FindByPredicate([Key](const FDreamKernelDecl &Item) { return Item.Name == Key; });
}
const FDreamParamDecl *FDreamPipelinePlan::FindParam(FName Key) const
{
    return Params.FindByPredicate([Key](const FDreamParamDecl &Item) { return Item.Name == Key; });
}

FString FDreamPipelinePlan::Dump() const
{
    FString Out = FString::Printf(TEXT("pipeline %s\nlayout %s\nprogram %s\n"), *Name.ToString(), *LayoutHash, *ProgramHash);
    for (const auto &R : Resources)
    {
        Out += FString::Printf(TEXT("  %s %s %s<%s> capacity=%d stride=%d"), DreamDCS::LifeName(R.Life), *R.Name.ToString(),
                               DreamDCS::KindName(R.Kind), *R.ElementType, R.Capacity, R.Stride);
        if (R.Kind == EDreamResourceKind::Texture2DArray)
            Out += FString::Printf(TEXT(" size=(%d,%d,%d)"), R.Size.X, R.Size.Y, R.Layers);
        Out += TEXT("\n");
    }
    for (const auto &P : Params)
        Out += FString::Printf(TEXT("  param %s %s = %.9g\n"), *P.Type, *P.Name.ToString(), P.DefaultValue);
    for (const auto &A : Actions)
    {
        const TCHAR* Mode = A.Mode == EDreamButtonMode::Held ? TEXT("held") :
                            A.Mode == EDreamButtonMode::Released ? TEXT("released") : TEXT("pressed");
        Out += FString::Printf(TEXT("  action %s = %s(%s)\n"), *A.Name.ToString(), Mode,
            *FString::JoinBy(A.Keys, TEXT(", "), [](FName Key) { return Key.ToString(); }));
    }
    for (const auto &P : Passes)
    {
        const auto *K = FindKernel(P.Kernel);
        TArray<FString> Keys;
        for (FName Key : P.Watch)
            Keys.Add(Key.ToString());
        FString Domain;
        switch (P.Domain.Kind)
        {
        case EDreamDomainKind::One:
            Domain = TEXT("one");
            break;
        case EDreamDomainKind::Fixed:
            Domain = FString::Printf(TEXT("fixed(%d,%d,%d)"), P.Domain.Fixed.X, P.Domain.Fixed.Y, P.Domain.Fixed.Z);
            break;
        case EDreamDomainKind::Elements:
            Domain = TEXT("elements(") + P.Domain.Source.ToString() + TEXT(")");
            break;
        case EDreamDomainKind::Groups:
            Domain = TEXT("groups(") + P.Domain.Source.ToString() + TEXT(")");
            break;
        case EDreamDomainKind::Range:
            Domain = FString::Printf(TEXT("range(%s,%d)"), *P.Domain.Source.ToString(), P.Domain.Expand);
            break;
        case EDreamDomainKind::Rect:
            Domain = FString::Printf(TEXT("rect(%s,%d)"), *P.Domain.Source.ToString(), P.Domain.Expand);
            break;
        }
        const FString Threads = K->bThreadsSpecified
                                    ? FString::Printf(TEXT("(%d,%d,%d)"), K->Threads.X, K->Threads.Y, K->Threads.Z)
                                    : FString(TEXT("(reflected)"));
        Out += FString::Printf(TEXT("  on %s%s pass %s run=%s over=%s threads=%s\n"), *P.Trigger.ToString(),
                               *(Keys.IsEmpty() ? FString() : TEXT("(") + FString::Join(Keys, TEXT(",")) + TEXT(")")),
                               *P.Name.ToString(), *P.Kernel.ToString(), *Domain, *Threads);
        for (const auto &Port : K->Ports)
        {
            const TCHAR *Access = Port.Access == EDreamPortAccess::Read        ? TEXT("read")
                                  : Port.Access == EDreamPortAccess::Write     ? TEXT("write")
                                  : Port.Access == EDreamPortAccess::ReadWrite ? TEXT("readwrite")
                                                                               : TEXT("param");
            Out += FString::Printf(TEXT("    %s %s = %s\n"), Access, *Port.Name.ToString(),
                                   *P.Bindings.FindChecked(Port.Name).ToString());
        }
    }
    for (const auto &O : Outputs)
        Out += FString::Printf(TEXT("  output %s = instances(%s, %s%s%s)\n"), *O.Name.ToString(), *O.Mesh.ToString(),
            *O.Instances.ToString(), O.Count.IsNone() ? TEXT("") : *FString(TEXT(", ") + O.Count.ToString()),
            O.RowsPerSite == 1 ? TEXT("") : *FString::Printf(TEXT(", per_site=%d"), O.RowsPerSite));
    for (const auto &Mesh : TriangleMeshOutputs)
        Out += FString::Printf(TEXT("  output %s = triangle_mesh(%s, %s, %s, %s, %s)\n"),
            *Mesh.Name.ToString(), *Mesh.Material.ToString(), *Mesh.Positions.ToString(), *Mesh.Normals.ToString(),
            *Mesh.Indices.ToString(), *Mesh.IndexCount.ToString());
    for (const auto &O : EventOutputs)
        Out += FString::Printf(TEXT("  output %s = events(%s, %s, limit=%d)\n"), *O.Name.ToString(), *O.Buffer.ToString(),
                               *O.Count.ToString(), O.Limit);
    return Out;
}

bool DreamPipelineLanguage::CompileText(const FString &Filename, const FString &Source, FDreamPipelinePlan &OutPlan,
                                        FString &Error)
{
    return CompileText(Filename, Source, OutPlan, Error, 1);
}

bool DreamPipelineLanguage::CompileText(const FString &Filename, const FString &Source, FDreamPipelinePlan &OutPlan,
                                        FString &Error, int32 BatchSize)
{
    Error.Reset();
    DreamDCS::FParser Parser(Filename, Source, Error, BatchSize);
    if (!Parser.Parse())
        return false;
    FString Contents = Source;
    if (Parser.bUsesBatch)
        Contents += FString::Printf(TEXT("\nbatch=%d"), BatchSize);
    for (const auto &K : Parser.Plan.Kernels)
        if (K.bExternal)
            Contents += TEXT("\n") + K.SourceFile + TEXT("|") + DreamDCS::HashString(K.Source);
    Parser.Plan.ProgramHash = DreamDCS::HashString(Contents);
    OutPlan = MoveTemp(Parser.Plan);
    return true;
}
bool DreamPipelineLanguage::CompileFile(const FString &Filename, FDreamPipelinePlan &OutPlan, FString &Error)
{
    return CompileFile(Filename, OutPlan, Error, 1);
}
bool DreamPipelineLanguage::CompileFile(const FString &Filename, FDreamPipelinePlan &OutPlan, FString &Error, int32 BatchSize)
{
    FString Source;
    if (!FFileHelper::LoadFileToString(Source, *Filename))
    {
        Error = DreamDCS::Diagnostic({Filename, 1, 1, 1, 1}, TEXT("Could not open pipeline file"));
        return false;
    }
    return CompileText(Filename, Source, OutPlan, Error, BatchSize);
}
