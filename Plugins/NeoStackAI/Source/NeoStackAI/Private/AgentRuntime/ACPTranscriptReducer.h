// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "ACPTranscriptOrigin.h"

class FJsonObject;
namespace NeoStackReplayPresentation { struct FJournalOrigin; struct FDecodedPrompt; }

namespace NeoStackTranscript
{
/** Recognized non-transcript events stay with the existing config/plan parser.
 * Unknown/unsupported content is distinct from known non-transcript metadata:
 * a replay candidate must not call an unknown content record fully represented. */
enum class ETranscriptParseResult : uint8
{
	Transcript,
	KnownNonTranscript,
	Unsupported,
	Invalid
};

struct FParsedTranscriptUpdate
{
	// Preserves existing live UI side fields (locations, diff, terminal id,
	// image content) even where canonical FACPContentBlock has no matching field.
	FACPSessionUpdate Update;
	bool bHasNonTextUserContent = false;
	bool bHasUnrepresentedContent = false;
};

/** Extract only the current recognized text/thought/user/tool/error branches.
 * No Settings/CDO, SessionManager, disk, image hydration, delegates or logging of
 * message content. Caller exclusively owns/read-borrows the bounded DOM for this
 * call; the output owns values and retains no DOM pointers.
 * Malformed recognized fields => Invalid, never default AgentMessageChunk.
 * Known metadata types => KnownNonTranscript, never allocate an assistant row. */
ETranscriptParseResult ParseTranscriptUpdate(const TSharedPtr<FJsonObject>& Params,
	FParsedTranscriptUpdate& Out, FString& Error);

enum class EEventKind : uint8
{
	Invalid,
	UserBoundary,
	Text,
	Thought,
	System,
	ToolCall,
	ToolResult,
	Error,
	EndAssistant
};

enum class EAssistantEnd : uint8
{
	ObservedTerminal,
	ObservedError,
	NextUserBoundary
};

struct FUserBoundary
{
	FString DisplayText;
	// Optional enrichment supplied by the original local send path only. The
	// decoder need not re-create provider content to present a captured prompt.
	FString ProviderText;
	TArray<FACPMessageContext> Contexts;
	FACPUserPromptPresentationPtr Presentation;
	FString CommandId;
	bool bStandaloneTextPrompt = false;
	bool bHasNonTextContent = false;
	bool bDisplayTextIsProviderProjection = false;
};

struct FEvent
{
	// Failed/default adapter output cannot act as a compatibility terminal.
	EEventKind Kind = EEventKind::Invalid;
	// Required for journal content events; may be absent for idempotent ready/
	// error finalization and compatibility-only local calls.
	TOptional<FRecordOrigin> Record;
	FRecordFingerprint RecordFingerprint;
	// Required on content which can create a row. For an existing assistant only
	// its first seed is retained; later chunks cannot change birth ID/time.
	FMessageSeed Birth;
	FDateTime BlockTime = FDateTime(0);
	FUserBoundary User;
	// Text/Thought/System/Error use Content.Text. Tools use existing tool fields.
	// Builder sets type/time explicitly; do not keep FACPContentBlock's Now().
	FACPContentBlock Content{FDateTime(0)};
	EAssistantEnd End = EAssistantEnd::ObservedTerminal;
};

/** Adapters own only decoded data. The caller supplies the original wire digest;
 * they do not read referenced files or manufacture journal acceptance.
 * MakeJournalEvent refuses explicitly unrepresented content before consuming
 * Parsed. The parser's gap/media flags remain available to the caller; partial
 * content must not silently become a complete reducer event. */
bool MakeJournalEvent(FParsedTranscriptUpdate&& Parsed,
    const NeoStackReplayPresentation::FJournalOrigin& Journal, const FRecordFingerprint& Fingerprint,
    FEvent& Out, FString& Error);
/** Presentation adapter only. Caller must inspect and retain the enclosing
 * FDecodedRecord Kind/Availability and prompt media/provider-projection flags
 * outside reduction. A bare prompt cannot distinguish an omitted empty record
 * from a valid empty prompt; never infer completeness from adapter/reducer/link
 * success. */
bool MakePromptEvent(const NeoStackReplayPresentation::FDecodedPrompt& Prompt,
    const NeoStackReplayPresentation::FJournalOrigin& Journal, const FRecordFingerprint& Fingerprint,
    FEvent& Out, FString& Error);

/** Explicit case-sensitive identity. FString operator== is unsuitable here.
 * Hashing is process-local only; never persist this hash as a journal digest. */
struct FExactStringKey
{
	FString Value;
	bool operator==(const FExactStringKey& Other) const
	{
		return Value.Equals(Other.Value, ESearchCase::CaseSensitive);
	}
	friend uint32 GetTypeHash(const FExactStringKey& Key);
};

struct FToolBlockIndices
{
	int32 Call = INDEX_NONE;
	int32 Result = INDEX_NONE;
};

/** Caller-owned, non-shared mutable state. Candidate: worker only. Canonical:
 * SessionManager under SessionLock. Build indexes once, never scan the entire
 * transcript on append. Tool indices belong only to the current assistant. */
struct FReducerState
{
	int32 AssistantMessageIndex = INDEX_NONE;
	// Binds this owned transcript to one case-sensitive journal. A late captured
	// user echo may be older, but never changes the observed sequence maximum.
	FString ExpectedJournalSession;
	TOptional<uint64> LastAcceptedJournalSequence;
	// These are transient admission guards, NOT a durable coverage checkpoint.
	// Indexing recovers only linked content maxima; terminals/non-transcript
	// records may be newer. Safe restart still requires the candidate/store proof.
	// Logical owned field bytes, not allocator capacity or total process memory.
	uint64 OwnedContentBytes = 0;
	TMap<FGuid, int32> MessageById;
	TMap<FExactStringKey, int32> UserByCommand;
	TMap<FExactStringKey, FToolBlockIndices> CurrentToolBlocks;
};

enum class EApplyResult : uint8 { Applied, Unchanged, Conflict, Invalid, LimitExceeded };

struct FRowChange
{
	int32 MessageIndex = INDEX_NONE;
	bool bAdded = false;
	bool bFinalized = false;
	bool bMetadataOnly = false;
	// Existing append-delivery proof: valid only for a real in-place text append.
	int32 AppendedPart = INDEX_NONE;
	int32 PreviousCharacters = 0;
};

struct FChanges
{
	// A user boundary can finish one assistant and add one user. Other current
	// event types touch only one row. Multiple block edits stay one row change.
	FRowChange Rows[2];
	int32 Count = 0;
	bool bAddedUser = false;
};

struct FReducerLimits
{
	// Explicit caller policy, not new ACP protocol limits. Zero refuses work.
	int32 MaxMessages = 0;
	int32 MaxBlocksPerMessage = 0;
	uint64 MaxOwnedContentBytes = 0;
};

/** Narrow shared mutation seam. Validate identity/limits before mutation; failure
 * leaves Messages and State unchanged. No persistence, notification, provider,
 * singleton, UI, clock, or GUID generation. Appends/moves owned input payloads.
 * Duplicate user ID/command is Unchanged only after exact admitted presentation/
 * origin equality; a conflicting ID or command is Conflict, not another row.
 * Check duplicate admission BEFORE finalizing the current assistant, so a late
 * echo of an already-admitted local prompt cannot split a streaming answer.
 * Empty user boundaries are retained. Empty text/thought does not start a row.
 * A supplied terminal record is validated before finalization, including its
 * journal session and sequence. Recordless terminal calls retain the explicit
 * compatibility/idempotent path. EndAssistant with no current assistant is
 * Unchanged; a new validated supplied record still advances the transient guard. */
EApplyResult ApplyEvent(TArray<FACPChatMessage>& Messages, FReducerState& State,
	FEvent&& Event, const FReducerLimits& Limits, FChanges& OutChanges, FString& Error);

/** Build indexes for already-authorized existing rows, in bounded slices.
 * One-time index adoption, not a call to make for each chunk. The current
 * assistant's tool index is included. */
struct FIndexCursor { int32 Message = 0; int32 Block = 0; };
enum class EIndexResult : uint8 { Pending, Complete, Conflict, Invalid };
EIndexResult IndexExistingSlice(const TArray<FACPChatMessage>& Messages,
	int32 ExistingAssistantIndex, FIndexCursor& Cursor, FReducerState& State,
	int32 MaxItems, FString& Error);
}
