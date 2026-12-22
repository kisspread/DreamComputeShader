// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
// Adapted from DreamShader under MIT. See ThirdParty/DreamShader/LICENSE.
// DCS integration (c) 2026 kisspread and contributors.

#include "MCP/DreamComputeMCPResult.h"

#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::DreamCompute::Editor::MCP
{
	const TCHAR* LexOutcome(const EOutcome Outcome)
	{
		switch (Outcome)
		{
		case EOutcome::Ok:          return TEXT("ok");
		case EOutcome::SourceError: return TEXT("source-error");
		case EOutcome::Refused:     return TEXT("refused");
		case EOutcome::EngineError: return TEXT("engine-error");
		}
		return TEXT("engine-error");
	}

	FResult FResult::MakeOk(const FString& InSummary)
	{
		FResult Result;
		Result.Summary = InSummary;
		return Result;
	}

	FResult FResult::MakeRefused(const FString& InReason, const FString& InSummary, const FString& InNext)
	{
		FResult Result;
		Result.Outcome = EOutcome::Refused;
		Result.Reason = InReason;
		Result.Summary = InSummary;
		if (!InNext.IsEmpty())
		{
			Result.Next.Add(InNext);
		}
		return Result;
	}

	FResult FResult::MakeEngineError(const FString& InReason, const FString& InSummary, const FString& InNext)
	{
		FResult Result = MakeRefused(InReason, InSummary, InNext);
		Result.Outcome = EOutcome::EngineError;
		return Result;
	}

	TSharedRef<FJsonObject> FResult::ToJson() const
	{
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetBoolField(TEXT("ok"), Outcome == EOutcome::Ok);
		Root->SetStringField(TEXT("outcome"), LexOutcome(Outcome));
		if (Reason.IsEmpty())
		{
			Root->SetField(TEXT("reason"), MakeShared<FJsonValueNull>());
		}
		else
		{
			Root->SetStringField(TEXT("reason"), Reason);
		}
		Root->SetStringField(TEXT("summary"), Summary);
		if (!Text.IsEmpty())
		{
			Root->SetStringField(TEXT("text"), Text);
		}

		// Errors first, then warnings, then infos, each kind in the order it was found: what a summary leads with is what
		// the list leads with, and an info never sits above the error it is read next to.
		TArray<const FDiagnostic*> Ordered;
		for (const FDiagnostic& Diagnostic : Diagnostics)
		{
			Ordered.Add(&Diagnostic);
		}
		const auto Rank = [](const FDiagnostic& Diagnostic)
		{
			if (Diagnostic.Severity.Equals(TEXT("error"), ESearchCase::IgnoreCase)) { return 0; }
			if (Diagnostic.Severity.Equals(TEXT("warning"), ESearchCase::IgnoreCase)) { return 1; }
			return 2;
		};
		Ordered.StableSort([&Rank](const FDiagnostic& A, const FDiagnostic& B) { return Rank(A) < Rank(B); });

		TArray<TSharedPtr<FJsonValue>> DiagnosticValues;
		for (const FDiagnostic* DiagnosticPtr : Ordered)
		{
			const FDiagnostic& Diagnostic = *DiagnosticPtr;
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			if (!Diagnostic.Code.IsEmpty())
			{
				Object->SetStringField(TEXT("code"), Diagnostic.Code);
			}
			Object->SetStringField(TEXT("severity"), Diagnostic.Severity);
			if (!Diagnostic.File.IsEmpty())
			{
				Object->SetStringField(TEXT("file"), Diagnostic.File);
			}
			if (Diagnostic.Line > 0)
			{
				Object->SetNumberField(TEXT("line"), Diagnostic.Line);
				Object->SetNumberField(TEXT("column"), FMath::Max(1, Diagnostic.Column));
			}
			if (Diagnostic.Length > 0)
			{
				Object->SetNumberField(TEXT("length"), Diagnostic.Length);
			}
			Object->SetStringField(TEXT("message"), Diagnostic.Message);
			if (!Diagnostic.Hint.IsEmpty())
			{
				Object->SetStringField(TEXT("hint"), Diagnostic.Hint);
			}
			if (!Diagnostic.Stage.IsEmpty())
			{
				Object->SetStringField(TEXT("stage"), Diagnostic.Stage);
			}
			if (!Diagnostic.Doc.IsEmpty())
			{
				Object->SetStringField(TEXT("doc"), Diagnostic.Doc);
			}
			DiagnosticValues.Add(MakeShared<FJsonValueObject>(Object));
		}
		Root->SetArrayField(TEXT("diagnostics"), DiagnosticValues);

		TArray<TSharedPtr<FJsonValue>> WriteValues;
		for (const FWrite& Write : Writes)
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("asset"), Write.Asset);
			Object->SetStringField(TEXT("state"), Write.State);
			WriteValues.Add(MakeShared<FJsonValueObject>(Object));
		}
		Root->SetArrayField(TEXT("writes"), WriteValues);

		TArray<TSharedPtr<FJsonValue>> ArtifactValues;
		for (const FArtifact& Artifact : Artifacts)
		{
			TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("kind"), Artifact.Kind);
			Object->SetStringField(TEXT("path"), Artifact.Path);
			Object->SetStringField(TEXT("title"), Artifact.Title);
			ArtifactValues.Add(MakeShared<FJsonValueObject>(Object));
		}
		Root->SetArrayField(TEXT("artifacts"), ArtifactValues);

		Root->SetObjectField(TEXT("data"), Data.IsValid() ? Data : MakeShared<FJsonObject>());

		TArray<TSharedPtr<FJsonValue>> NextValues;
		for (const FString& Step : Next)
		{
			NextValues.Add(MakeShared<FJsonValueString>(Step));
		}
		Root->SetArrayField(TEXT("next"), NextValues);
		return Root;
	}

	FString SerializeJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Text;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
		FJsonSerializer::Serialize(Object, Writer);
		return Text;
	}

	TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Object) || !Object.IsValid())
		{
			return nullptr;
		}
		return Object;
	}

}
