// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "ACPMessageDelta.h"
#include "NativeChat/NativeChatParagraph.h"

namespace NeoStackNativeChat
{
enum class ETranscriptRowKind : uint8 { Text, Activity, Thought, Tool, Footer };
struct FNativeToolDetailRecord;
// One line of a collapsed running receipt: a same-verb step group ("Reading
// main.rs, read 3 files") or the muted preview of an interim message.
struct FTranscriptActivityRow
{
	bool bMessage = false;
	FString VerbKey, Title;
	FText Verb, Detail;
	int32 Count = 0, FirstStep = INDEX_NONE;
};
struct FTranscriptRowPresentation
{
	ETranscriptRowKind Kind = ETranscriptRowKind::Text;
	FText Title, Label, State, Preview;
	FDateTime Started, Finished;
	bool bExpanded = false, bRunning = false, bFailed = false;
	// Receipt body (Activity rows only). Empty once the turn settles.
	TArray<FTranscriptActivityRow> ActivityRows;
	int32 SkippedActivityRows = 0, StepCount = 0;
	FText LiveLine;
	FDateTime LiveStarted;
	bool bLiveTool = false;
	bool bDetail = false, bCode = false;
	bool bMarkdown = false, bCodeStart = false, bTable = false;
	FString Language;
	// Derived only from bounded tool-call arguments, never a result or display label.
	FString FilePath;
	FString ParentToolId;
	int32 ChildToolCount = 0;
	TSharedPtr<const FNativeToolDetailRecord> ToolInput, ToolOutput;
	int32 ImageCount = 0, ImagePartIndex = INDEX_NONE;
	int32 PrefixCharacters = 0, SuffixCharacters = 0;
};
// Bounds one Slate text layout, not the canonical message in the session store.
constexpr int32 TranscriptBlockCharacters = 2048;

struct FTranscriptBlockId
{
	FGuid MessageId;
	int32 PartIndex = 0;
	int32 SourceOffset = 0;
	bool operator==(const FTranscriptBlockId& Other) const
	{
		return MessageId == Other.MessageId && PartIndex == Other.PartIndex && SourceOffset == Other.SourceOffset;
	}
	friend uint32 GetTypeHash(const FTranscriptBlockId& Id)
	{
		return HashCombine(HashCombine(GetTypeHash(Id.MessageId), ::GetTypeHash(Id.PartIndex)), ::GetTypeHash(Id.SourceOffset));
	}
};

struct FTranscriptDocumentStats
{
	uint64 MessageUpdates = 0;
	uint64 UnchangedRevisions = 0;
	uint64 FormattedParts = 0;
	uint64 AppendedCharacters = 0;
	uint64 RebuiltParts = 0;
	uint64 TextMaterializations = 0;
	uint64 MaterializedCharacters = 0;
	// Requested comparison spans, not a claim about early-exit CPU instructions.
	// Snapshot-based updates must still validate the old prefix before appending.
	uint64 SourceComparisonCharacters = 0;
	uint64 AcceptedAppendDeltas = 0;
	// Explicit segmentation/reassembly visits; allocator relocation is not counted.
	uint64 SegmentedCharacters = 0;
	// Bounded source spans given to the spacing classifier; not CPU instructions.
	uint64 ParagraphSourceCharacters = 0;
	uint64 PreparedBlocks = 0;
	uint64 FlattenedBlockReferences = 0;
	uint64 MetadataBlockVisits = 0;
	int64 RetainedSourceCharacters = 0;
	int32 RetainedMessages = 0;
	int32 RetainedBlocks = 0;
};

struct FTranscriptBlock
{
	FTranscriptBlockId Id;
	EACPMessageRole Role = EACPMessageRole::Assistant;
	EACPContentBlockType Type = EACPContentBlockType::Text;
	bool bStreaming = false;
	bool bFirstInMessage = false;
	// A pathological grapheme larger than the layout budget must be split at a
	// Unicode scalar boundary. Ordinary emoji/combining clusters stay together.
	bool bGraphemeSplit = false;
	bool bStartsInCode = false;
	FNativeParagraphState ParagraphState;
	bool bParagraphBefore = false, bParagraphAfter = false;
	FString CodeLanguage;
	uint64 TextRevision = 1;
	TSharedPtr<FTranscriptRowPresentation> Presentation;

	const FText& GetText() const;
	const FString& CopyBlockText() const { return Text; }
	int32 NumCharacters() const { return Text.Len(); }
	bool HasParagraphContinuation(bool bBefore) const
	{
		return Role == EACPMessageRole::Assistant && Presentation && Presentation->Kind == ETranscriptRowKind::Text
			&& Presentation->bMarkdown && !Presentation->bCode && !Presentation->bTable
			&& (bBefore ? bParagraphBefore : bParagraphAfter);
	}

private:
	friend class FTranscriptDocument;
	friend class FTranscriptPresentation;
	friend class FTranscriptStaging;
	FString Text;
    // Bounded markdown cache belongs to its source block. This avoids a global
    // hash insertion/rehash for every block of a huge staged message.
    uint64 ParsedRevision = 0;
    TArray<TSharedPtr<FTranscriptBlock>> ParsedRows;
	mutable TOptional<FText> CachedText;
	TSharedPtr<FTranscriptDocumentStats> Counters;
};

using FTranscriptBlockPtr = TSharedPtr<FTranscriptBlock>;

struct FTranscriptDocumentUpdate
{
	bool bChanged = false;
	bool bStructureChanged = false;
	TArray<FTranscriptBlockPtr> ChangedBlocks;
};

// This model formats only messages explicitly requested by a bounded UI window.
// It creates FText only when a visible row calls GetText. RetainMessages releases
// old windows. Source text is retained without truncation: a single huge message
// still has proportional source memory, but never one huge Slate text layout.
struct FTranscriptWorkloadEstimate
{
    int64 Characters = 0;
    int32 ContentParts = 0;
    bool bFullyCounted = true;
};
// Allocation-free source/envelope length estimate. A metadata count above the
// caller's cap returns immediately with bFullyCounted=false; route that window
// to preparation without scanning every part. Sum ContentParts across a window.
FTranscriptWorkloadEstimate EstimateTranscriptWorkload(const FACPChatMessage& Message, int32 MaxPartsToInspect = 64);

enum class ETranscriptPreparationClass : uint8 { Synchronous, Background };

class FTranscriptDocument
{
public:
	FTranscriptDocument();
    // Large initial/replacement snapshots need worker preparation. Proving a true
    // append still compares its old source prefix; counted explicitly in stats.
    // This classifier and UpdateMessage each validate the prefix, so callers must
    // account for both when a revisioned delta is unavailable.
    ETranscriptPreparationClass ClassifyPreparation(const FACPChatMessage& Message,
        int32 ThresholdCharacters = 64 * 1024);
	FTranscriptDocumentUpdate UpdateMessage(const FACPChatMessage& Message, uint64 Revision);
	bool GetAppendCursor(const FGuid& MessageId, FACPMessageAppendCursor& OutCursor) const;
	// Rejects stale/mismatched bases without changing the document. Only the
	// session service's proven append path may bypass full-prefix validation.
	bool ApplyAppend(const FACPMessageAppend& Append, FTranscriptDocumentUpdate& OutUpdate);
	const TArray<FTranscriptBlockPtr>& GetMessageBlocks(const FGuid& MessageId) const;
	// Exact full textual presentation, including all tool input/output. Image
	// bytes are not text; placeholders disclose them. Never uses the display cap.
	FString CopyMessageText(const FGuid& MessageId) const;
	void RetainMessages(const TSet<FGuid>& MessageIds);
	void Reset();
	FTranscriptDocumentStats GetStats() const;
	// Counter-only diagnostic sampling. Retained cardinalities/source totals are
	// calculated by GetStats and are deliberately excluded from timed samples.
	FTranscriptDocumentStats GetWorkCounters() const { return *Counters; }
	struct FPart
	{
		EACPContentBlockType Type = EACPContentBlockType::Text;
		FString Prefix, Source, Suffix;
		FString ToolId, ToolName, ToolKind, ToolStatus, ParentToolId;
		FDateTime Timestamp;
		bool bSuccess = true;
		int32 ImageCount = 0;
		TArray<FTranscriptBlockPtr> Blocks;
		int32 FirstBlockIndex = 0;
	};
	const TArray<FPart>& GetParts(const FGuid& MessageId) const;
	bool IsStreaming(const FGuid& MessageId) const;
	FDateTime MessageTimestamp(const FGuid& MessageId) const;
	EACPMessageRole MessageRole(const FGuid& MessageId) const;
	uint64 MessageRevision(const FGuid& MessageId) const;

private:
	friend class FTranscriptStaging;
	struct FMessage
	{
		uint64 Revision = 0;
		bool bInitialized = false;
		EACPMessageRole Role = EACPMessageRole::Assistant;
		bool bStreaming = false;
		FDateTime Timestamp;
		TArray<FPart> Parts;
		TArray<FTranscriptBlockPtr> Blocks;
	};
	TMap<FGuid, FMessage> Messages;
	TSharedPtr<FTranscriptDocumentStats> Counters;
	// Returns the first changed block index when the block structure changed.
	int32 RebuildTail(FPart& Part, const FGuid& MessageId, int32 PartIndex, const FString& AddedText,
		bool bReset, FTranscriptDocumentUpdate& Update);
};

struct FTranscriptAnchor
{
	FTranscriptBlockId Id;
	double IntraRowFraction = 0;
	bool bValid = false;
};

FTranscriptAnchor CaptureTranscriptAnchor(const TArray<FTranscriptBlockPtr>& Rows, double ScrollOffset);
TOptional<double> ResolveTranscriptAnchor(const TArray<FTranscriptBlockPtr>& Rows, const FTranscriptAnchor& Anchor);
}
