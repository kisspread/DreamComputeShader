// SPDX-License-Identifier: MIT
#pragma once
#include "DreamComputeDiagnostics.h"

namespace DreamDCS
{
using DreamCompute::ECode;
using DreamCompute::FDiagnostic;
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

inline bool IsNameStart(TCHAR C)
{
    return (C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || C == '_';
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
                    Error = FDiagnostic{ECode::Lexical, Start, TEXT("Unterminated block comment")};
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
                    Error = FDiagnostic{ECode::Lexical, T.Span, TEXT("Number requires a digit")};
                while (FChar::IsDigit(Peek()))
                    Step();
            }
            if (Peek() == 'e' || Peek() == 'E')
            {
                Step();
                if (Peek() == '+' || Peek() == '-')
                    Step();
                if (!FChar::IsDigit(Peek()))
                    Error = FDiagnostic{ECode::Lexical, T.Span, TEXT("Exponent requires a digit")};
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
                    FDiagnostic{ECode::Lexical, T.Span, bTriple ? TEXT("Unterminated triple-quoted HLSL body") : TEXT("Unterminated file name")};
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

    DreamCompute::FDiagnostic Error;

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

}
