// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
// Adapted from DreamShader under MIT. See ThirdParty/DreamShader/LICENSE.
// DCS integration (c) 2026 kisspread and contributors.
//
// The result body every DreamMCP action answers with, and the conversions into it.
//
// One shape for every action, short or long, success or refusal: `ok`, `outcome`, `reason`, `summary`,
// `diagnostics`, `writes`, `artifacts`, `data`, `next`. The MCP server reads only these fields -- never
// the wording -- so `outcome` and `reason` carry the decision and the text is free to change. Every
// string here is wire text: invariant English (ToInvariantWireString for an FText from the compiler),
// and every path is relative to the project root with forward slashes, never absolute.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace UE::DreamCompute::Editor::MCP
{
	/** `ok` / `source-error` / `refused` / `engine-error`. */
	enum class EOutcome : uint8
	{
		/** The action did what it was asked. */
		Ok,
		/** The source has an error: the diagnostics say where; the fix is an edit. */
		SourceError,
		/** Not the source's fault: bad arguments, a missing file, an asset that may not be rebuilt. `reason` is a stable code. */
		Refused,
		/** Something inside the engine or the plugin failed. */
		EngineError,
	};

	const TCHAR* LexOutcome(EOutcome Outcome);

	/** One diagnostic, as the result body carries it. */
	struct FDiagnostic
	{
		FString Code;
		/** `error` / `warning` / `info`. */
		FString Severity = TEXT("error");
		/** Relative to the project root. Empty when the diagnostic names no file. */
		FString File;
		int32 Line = 0;
		int32 Column = 0;
		/** The span's length in characters; 0 when it has none. */
		int32 Length = 0;
		FString Message;
		/** The record's detail, when it has one: what to do about it. */
		FString Hint;
		/** The pipeline stage the code belongs to (`parse`, `bind`, `shader`...). */
		FString Stage;
		/** The documentation page of the code. Empty when there is no code. */
		FString Doc;
	};

	/** One asset the action wrote. `state`: `memory` / `saved` / `created` / `deleted`. */
	struct FWrite
	{
		FString Asset;
		FString State;
	};

	/** A file the action produced for the caller to read: an image, a source text. */
	struct FArtifact
	{
		FString Kind;
		/** Relative to the project root. */
		FString Path;
		FString Title;
	};

	struct FResult
	{
		EOutcome Outcome = EOutcome::Ok;
		/** A stable machine code for a refusal or an engine error, `kebab-case`. Empty for `ok` and `source-error`. */
		FString Reason;
		/** One line for the model: what happened. */
		FString Summary;
		/**
		 * Optional: preformatted lines for the model, which a server prints as they are, after the summary. For content
		 * too long for one line that a model reads rather than parses -- `lookup`'s entry. Not written when empty.
		 */
		FString Text;
		TArray<FDiagnostic> Diagnostics;
		TArray<FWrite> Writes;
		TArray<FArtifact> Artifacts;
		/** Action-specific payload. Null serializes as an empty object. */
		TSharedPtr<FJsonObject> Data;
		/** What the model should do next, one sentence each. */
		TArray<FString> Next;

		bool IsOk() const { return Outcome == EOutcome::Ok; }

		static FResult MakeOk(const FString& InSummary);
		static FResult MakeRefused(const FString& InReason, const FString& InSummary, const FString& InNext = FString());
		static FResult MakeEngineError(const FString& InReason, const FString& InSummary, const FString& InNext = FString());

		TSharedRef<FJsonObject> ToJson() const;
	};

	/** The body serialized, condensed. */
	FString SerializeJson(const TSharedRef<FJsonObject>& Object);

	/** Parses a JSON object. Null when Text is not one. */
	TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text);
}
