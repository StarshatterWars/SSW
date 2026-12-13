// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "ACPTypes.h"
#include "ACPTranscriptOrigin.h"

class FJsonObject;

namespace NeoStackReplayPresentation
{
constexpr int32 MaxPayloadBytes = 512 * 1024;
constexpr int32 MaxRecordBytes = MaxPayloadBytes + 1024;
constexpr int32 MaxNodes = 65536;
constexpr int32 MaxDepth = 16;
constexpr uint64 MaxExactInteger = 9007199254740991ULL;

enum class ERecordKind : uint8
{
	Prompt, Update, Meta, TurnEnd, TurnError, PermissionRequest, PermissionResolved
};

using ETimestampConvention = NeoStackTranscript::ETimestampConvention;

using EIdentitySource = NeoStackTranscript::EIdentitySource;

enum class EAvailability : uint8
{
	/** The wire record was not omitted. This does not certify replayed media
	 * bytes or a complete transcript. */
	Complete,
	ProviderContentOmitted,
	RecordOmitted
};

struct FJournalOrigin
{
	FString SessionId;
	uint64 Sequence = 0;
	uint64 UnixMilliseconds = 0;
	/** UTC event time, never replay wall time. */
	FDateTime EventTime;
};

using FMessageOrigin = NeoStackTranscript::FMessageSeed;

struct FDecodedPrompt
{
	FMessageOrigin Origin;
	FString CommandId;
	FString TurnId;
	FString DisplayText;
	/** Owns exact context and attachment descriptors. References remain informational. */
	FACPUserPromptPresentationPtr Presentation;
	bool bStandaloneTextPrompt = false;
	bool bHasNonTextContent = false;
	/** Legacy text is the provider projection, not reconstructed composer text. */
	bool bDisplayTextIsProviderProjection = false;
};

/** A candidate record only. Nothing here admits, mutates, or replaces a canonical
 * transcript. No DOM, UObject, widget, store or callback pointers survive decoding. */
struct FDecodedRecord
{
	FJournalOrigin Journal;
	ERecordKind Kind = ERecordKind::Meta;
	EAvailability Availability = EAvailability::Complete;
	TOptional<ERecordKind> OmittedKind;
	/** Set for every prompt boundary, even media-only/empty/omitted legacy prompts. */
	TOptional<FDecodedPrompt> Prompt;
	/** Bounded owned payload for non-prompt reducers; never provider content copied
	 * into a prompt's user-facing text when captured presentation exists. */
	FString OtherPayloadJson;
};

/** Stable only for the same retained session journal. The protocol supplies no
 * journal epoch; these derived IDs do not claim equivalence to old live GUIDs.
 * Hash input uses fixed UTF8 bytes and explicit lengths, independent of TCHAR. */
bool MakeLegacyMessageOrigin(const FJournalOrigin& Journal, EACPMessageRole Role,
	FMessageOrigin& Out, FString& Error);

/** Pure bounded DOM preflight reused by the transcript-only parser. */
bool IsBoundedPayload(const FJsonObject& Payload);

/** The caller must exclusively/read-only own Record for this synchronous call.
 * Depth, node, string and encoded-size budgets are checked before serialization.
 * A supplied DOM has already lost numeric lexical precision; this checks only
 * its exact nonnegative integral values. Use DecodeJson on raw wire text. */
bool DecodeRecord(const FString& SessionId, const TSharedPtr<FJsonObject>& Record,
	FDecodedRecord& Out, FString& Error);
/** Also requires unsigned decimal seq/ts spelling and unique envelope keys,
 * before UE's JSON DOM conversion can round an invalid numeric token. */
bool DecodeJson(const FString& SessionId, const FString& RecordJson,
	FDecodedRecord& Out, FString& Error);
}
