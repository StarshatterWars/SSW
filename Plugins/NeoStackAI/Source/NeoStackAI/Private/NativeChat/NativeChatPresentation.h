// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatDocument.h"

namespace NeoStackNativeChat
{
// A character budget alone does not bound the number of Slate widgets in a table.
constexpr int32 MaxRichTableColumns = 8;
constexpr int32 MaxRichTableCells = 64;
enum class EMarkdownTableParseResult : uint8 { NotTable, RichTable, PlainText };
struct FMarkdownTableData
{
	TArray<TArray<FString>> Cells;
	TArray<float> Widths;
};
// Unsupported/oversized input remains available verbatim as selectable text.
EMarkdownTableParseResult ParseMarkdownTable(const FString& Source, FMarkdownTableData& OutTable);

FText TranscriptToolLabel(const FString& Source, const FString& ToolName);
FText TranscriptToolLabel(const FTranscriptDocument::FPart& Part);
FText TranscriptToolVerb(const FString& Kind, bool bRunning);

struct FTranscriptPresentationStats
{
	uint64 Rebuilds = 0;
	uint64 AcceptedAppends = 0;
	uint64 HeaderOnlyAppends = 0;
	uint64 BodyBlockVisits = 0;
	// Output/cache array writes, excluding per-block parsed caches, allocation
	// and buffer relocation. This is not a measurement of all memory traffic.
	uint64 RowReferences = 0;
};

// UI projection only. Folding never edits the canonical message or its copy text.
// Expanded content stays in the outer virtualized list, not inside a giant row.
class FTranscriptPresentation
{
public:
	bool Rebuild(FTranscriptDocument& Document, const TArray<FGuid>& Messages, TArray<FTranscriptBlockPtr>& Rows);
	// Document must already contain this exact proven append. Only the final
	// displayed message's text suffix or collapsed thought header is supported.
	// False leaves Rows/cache untouched and requires the ordinary rebuild path.
	bool TryApplyAppend(FTranscriptDocument& Document, const FACPMessageAppend& Append,
		TArray<FTranscriptBlockPtr>& Rows, bool& bRowsChanged,
		const TOptional<FGuid>& SelectedMessage = {}, bool bDeferredStructure = false);
	void Toggle(const FTranscriptBlockId& Id);
	void Reset();
	static FString ContentText(const FTranscriptBlock& Block);
	// Localized presentation does not alter canonical transcript offsets or data.
	static FText ContentDisplayText(const FTranscriptBlock& Block);
	static FString CopyCode(const FTranscriptDocument& Document, const FTranscriptBlockId& Id);
	uint64 GetParsedCharacters() const { return ParsedCharacters; }
	FTranscriptPresentationStats GetStats() const { return Stats; }
	uint64 GetGeometryRevision() const { return GeometryRevision; }
private:
	friend class FTranscriptStaging;
	uint64 ExpansionRevision = 0;
	uint64 GeometryRevision = 0;
	TSet<FTranscriptBlockId> Expanded;
	TMap<FTranscriptBlockId, FTranscriptBlockPtr> Headers;
	struct FProjectedMessage
	{
		uint64 Revision = 0;
		TArray<FTranscriptBlockPtr> Rows;
		int32 FirstRow = 0;
		// Recorded during projection; never rediscovered by scanning old rows.
		int32 TailRow = INDEX_NONE, ThoughtRow = INDEX_NONE, TailPart = INDEX_NONE, TailBlock = INDEX_NONE;
		FTranscriptBlockId TailBlockId;
		int32 SourceCharacters = 0;
		uint64 Expansion = 0;
		bool bAppendReady = false, bCollapsedThought = false;
	};
	TMap<FGuid, FProjectedMessage> Projected;
	FGuid LastProjectedMessage;
	FTranscriptPresentationStats Stats;
	uint64 ParsedCharacters = 0;
	void SeedAppendCache(FTranscriptDocument& Document, const FGuid& Id, FProjectedMessage& Cached);
	void AddMarkdown(const FTranscriptBlockPtr& Block, TArray<FTranscriptBlockPtr>& Rows);
	FTranscriptBlockPtr Header(const FTranscriptBlockId& Id, ETranscriptRowKind Kind);
};
}
