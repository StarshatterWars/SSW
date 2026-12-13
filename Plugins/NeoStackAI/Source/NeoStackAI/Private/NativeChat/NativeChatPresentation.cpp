// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatPreparation.h"
#include "NativeChat/NativeChatFold.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatJson.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatPresentation"

namespace NeoStackNativeChat
{
namespace
{
FString FirstLine(const FString& Text)
{
	FString Line = Text.Left(512).TrimStartAndEnd();
	int32 End;
	if (Line.FindChar(TEXT('\n'), End)) Line.LeftInline(End);
	return Line.Replace(TEXT("**"), TEXT("")).Replace(TEXT("`"), TEXT("")).TrimStartAndEnd();
}

}

FText TranscriptToolLabel(const FString& Source, const FString& ToolName)
{
	// Parse only bounded arguments, never a multi-megabyte tool output on the UI thread.
	TSharedPtr<FJsonObject> Object;
	if (IsNativeJsonArgumentSafe(Source) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Object) && Object)
	{
		for (const TCHAR* Key : {TEXT("command"), TEXT("file_path"), TEXT("path"), TEXT("query"), TEXT("url"), TEXT("description")})
		{
			FString Value;
			if (Object->TryGetStringField(Key, Value) && !Value.IsEmpty()) return FText::FromString(FirstLine(Value));
		}
	}
	return ToolName.IsEmpty() ? LOCTEXT("GenericToolCall", "Tool call") : FText::FromString(FirstLine(ToolName));
}

FText TranscriptToolLabel(const FTranscriptDocument::FPart& Part)
{
    return TranscriptToolLabel(Part.Source, Part.ToolName);
}

FText TranscriptToolVerb(const FString& Kind, bool Running)
{
	if (Kind == TEXT("read")) return Running ? LOCTEXT("ToolVerbcffa2af0a3", "Reading") : LOCTEXT("ToolVerb852b438f91", "Read");
	if (Kind == TEXT("edit")) return Running ? LOCTEXT("ToolVerb3b9ba1a251", "Editing") : LOCTEXT("ToolVerb978e8c3322", "Edited");
	if (Kind == TEXT("search")) return Running ? LOCTEXT("ToolVerb98cc363c01", "Searching") : LOCTEXT("ToolVerbba050ff7a3", "Searched");
	if (Kind == TEXT("fetch")) return Running ? LOCTEXT("ToolVerb8794810c9e", "Fetching") : LOCTEXT("ToolVerb4416907974", "Fetched");
	if (Kind == TEXT("delete")) return Running ? LOCTEXT("ToolVerb2cda36c95c", "Deleting") : LOCTEXT("ToolVerb441bda6cd8", "Deleted");
	if (Kind == TEXT("move")) return Running ? LOCTEXT("ToolVerb65cd4dd811", "Moving") : LOCTEXT("ToolVerb0fc28db091", "Moved");
	return Running ? LOCTEXT("ToolVerb73989d9c59", "Running") : LOCTEXT("ToolVerbf40a7c7107", "Ran");
}

EMarkdownTableParseResult ParseMarkdownTable(const FString& Source, FMarkdownTableData& OutTable)
{
	OutTable = {};
	if (Source.Len() > TranscriptBlockCharacters) return EMarkdownTableParseResult::PlainText;
	TArray<FString> Lines; Source.ParseIntoArrayLines(Lines, true);
	if (Lines.Num() < 2) return EMarkdownTableParseResult::NotTable;
	FMarkdownTableData Candidate;
	int32 CellCount = 0;
	bool HasSeparator = false;
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		const FString Line = Lines[LineIndex].TrimStartAndEnd();
		TArray<FString> Columns;
		FString Cell;
		bool Escaped = false, InlineCode = false;
		for (int32 Index = Line.StartsWith(TEXT("|")) ? 1 : 0; Index < Line.Len(); ++Index)
		{
			const TCHAR Character = Line[Index];
			if (Character == TEXT('|') && !Escaped && !InlineCode)
			{
				Columns.Add(Cell.TrimStartAndEnd()); Cell.Reset();
				if (Columns.Num() > MaxRichTableColumns) return EMarkdownTableParseResult::PlainText;
			}
			else Cell.AppendChar(Character);
			if (Character == TEXT('`') && !Escaped) InlineCode = !InlineCode;
			Escaped = Character == TEXT('\\') && !Escaped;
		}
		if (!Cell.IsEmpty() || !Line.EndsWith(TEXT("|"))) Columns.Add(Cell.TrimStartAndEnd());
		if (Columns.IsEmpty()) return EMarkdownTableParseResult::NotTable;
		if (Columns.Num() > MaxRichTableColumns) return EMarkdownTableParseResult::PlainText;
		if (LineIndex == 1)
		{
			if (Candidate.Cells.IsEmpty() || Columns.Num() != Candidate.Cells[0].Num()) return EMarkdownTableParseResult::NotTable;
			for (FString Column : Columns)
			{
				Column.RemoveFromStart(TEXT(":")); Column.RemoveFromEnd(TEXT(":"));
				if (Column.Len() < 3) return EMarkdownTableParseResult::NotTable;
				for (TCHAR Character : Column) if (Character != TEXT('-')) return EMarkdownTableParseResult::NotTable;
			}
			HasSeparator = true; continue;
		}
		CellCount += Columns.Num();
		if (CellCount > MaxRichTableCells) return EMarkdownTableParseResult::PlainText;
		if (Candidate.Widths.Num() < Columns.Num()) Candidate.Widths.SetNumZeroed(Columns.Num());
		for (int32 Index = 0; Index < Columns.Num(); ++Index)
			Candidate.Widths[Index] = FMath::Max(Candidate.Widths[Index], FMath::Clamp(Columns[Index].Len() * 8.0f + 32.0f, 96.0f, 280.0f));
		Candidate.Cells.Add(MoveTemp(Columns));
	}
	if (!HasSeparator) return EMarkdownTableParseResult::NotTable;
	OutTable = MoveTemp(Candidate);
	return EMarkdownTableParseResult::RichTable;
}

FTranscriptBlockPtr FTranscriptPresentation::Header(const FTranscriptBlockId& Id, ETranscriptRowKind Kind)
{
	auto& Row = Headers.FindOrAdd(Id);
	if (!Row)
	{
		Row = MakeShared<FTranscriptBlock>();
		Row->Id = Id;
		Row->Presentation = MakeShared<FTranscriptRowPresentation>();
	}
	Row->Presentation->Kind = Kind;
	Row->Presentation->bExpanded = Expanded.Contains(Id);
	return Row;
}

void FTranscriptPresentation::Toggle(const FTranscriptBlockId& Id)
{
	++GeometryRevision;
	++ExpansionRevision;
	if (Expanded.Contains(Id)) Expanded.Remove(Id);
	else
	{
		Expanded.Add(Id);
		// Opening a child is an explicit request to inspect this activity. Keep it
		// visible when the response finishes instead of removing its focused rows.
		if (Id.PartIndex >= 0) Expanded.Add({Id.MessageId, -1, -1});
	}
	Projected.Remove(Id.MessageId);
}

void FTranscriptPresentation::Reset()
{
	++GeometryRevision;
	++ExpansionRevision; Expanded.Reset(); Headers.Reset(); Projected.Reset();
	LastProjectedMessage.Invalidate(); ParsedCharacters = 0; Stats = {};
}

void FTranscriptPresentation::SeedAppendCache(FTranscriptDocument& Document, const FGuid& Id, FProjectedMessage& Cached)
{
	Cached.bAppendReady = Cached.bCollapsedThought = false;
	const auto& Parts = Document.GetParts(Id);
	const auto& Blocks = Document.GetMessageBlocks(Id);
	if (Parts.IsEmpty() || Blocks.IsEmpty() || Blocks[0]->Role != EACPMessageRole::Assistant || !Document.IsStreaming(Id)) return;
	const auto& Part = Parts.Last();
	if (Part.Blocks.IsEmpty() || !Part.Suffix.IsEmpty()) return;
	if (Part.Type == EACPContentBlockType::Thought)
	{
		// Expanded thought bodies can precede the answer. Keep their middle
		// insertion and activity topology on the existing general path.
		if (!Cached.Rows.IsValidIndex(Cached.ThoughtRow)) return;
		const auto& HeaderRow = Cached.Rows[Cached.ThoughtRow];
		if (!HeaderRow->Presentation || HeaderRow->Presentation->bExpanded) return;
		const bool bCollapsedReceipt = HeaderRow->Presentation->Kind == ETranscriptRowKind::Activity
			&& !HeaderRow->Presentation->ActivityRows.IsEmpty() && HeaderRow->Presentation->ActivityRows.Last().VerbKey == TEXT("Thinking");
		const bool bOwnRow = HeaderRow->Presentation->Kind == ETranscriptRowKind::Thought;
		if (!bCollapsedReceipt && !bOwnRow) return;
		Cached.bCollapsedThought = true;
	}
	else if (Part.Type == EACPContentBlockType::Text)
	{
		if (Cached.TailRow < 0 || Cached.TailRow > Cached.Rows.Num()
			|| Part.Blocks.Last()->ParsedRevision != Part.Blocks.Last()->TextRevision
			|| Cached.Rows.Num() - Cached.TailRow != Part.Blocks.Last()->ParsedRows.Num()) return;
	}
	else return;
	Cached.TailPart = Parts.Num() - 1; Cached.TailBlock = Part.Blocks.Num() - 1;
	Cached.TailBlockId = Part.Blocks.Last()->Id; Cached.SourceCharacters = Part.Source.Len();
	Cached.Expansion = ExpansionRevision; Cached.bAppendReady = true;
}

bool FTranscriptPresentation::TryApplyAppend(FTranscriptDocument& Document, const FACPMessageAppend& Append,
	TArray<FTranscriptBlockPtr>& Rows, bool& bRowsChanged, const TOptional<FGuid>& SelectedMessage, bool bDeferredStructure)
{
	bRowsChanged = false;
	const FGuid& Id = Append.Base.MessageId;
	auto* Cached = Projected.Find(Id);
	if (bDeferredStructure || (SelectedMessage.IsSet() && SelectedMessage.GetValue() == Id)
		|| Id != LastProjectedMessage || !Cached || !Cached->bAppendReady
		|| Cached->Revision != Append.Base.Revision || Document.MessageRevision(Id) != Append.Revision
		|| Append.Revision <= Append.Base.Revision || Append.Text.IsEmpty() || Append.Text.Len() > FACPMessageAppend::MaxCharacters
		|| Cached->Expansion != ExpansionRevision || Cached->TailPart != Append.Base.PartIndex
		|| Cached->SourceCharacters != Append.Base.SourceCharacters || Cached->FirstRow < 0
		|| Cached->FirstRow > Rows.Num() || Rows.Num() - Cached->FirstRow != Cached->Rows.Num()) return false;
	const auto& Parts = Document.GetParts(Id);
	const auto& Blocks = Document.GetMessageBlocks(Id);
	if (Parts.IsEmpty() || Append.Base.PartIndex != Parts.Num() - 1 || Blocks.IsEmpty()
		|| Blocks[0]->Role != EACPMessageRole::Assistant || !Document.IsStreaming(Id)) return false;
	const auto& Part = Parts.Last();
	if (Part.Type != Append.Type || !Part.Suffix.IsEmpty() || !Part.Blocks.IsValidIndex(Cached->TailBlock)
		|| !(Part.Blocks[Cached->TailBlock]->Id == Cached->TailBlockId)
		|| int64(Part.Source.Len()) != int64(Cached->SourceCharacters) + Append.Text.Len()) return false;
	if (Cached->bCollapsedThought)
	{
		if (Part.Type != EACPContentBlockType::Thought || !Cached->Rows.IsValidIndex(Cached->ThoughtRow)) return false;
		const auto& Row = Cached->Rows[Cached->ThoughtRow];
		if (Rows[Cached->FirstRow + Cached->ThoughtRow] != Row || !Row->Presentation || Row->Presentation->bExpanded) return false;
		const FString First = TranscriptFirstLine(Part.Source);
		if (Row->Presentation->Kind == ETranscriptRowKind::Activity)
		{
			// Collapsed receipt: its newest body row speaks for the streaming
			// thought. Refresh that row's first line without re-projecting.
			if (!(Row->Id == FTranscriptBlockId{Id, -1, -1}) || Row->Presentation->ActivityRows.IsEmpty()
				|| Row->Presentation->ActivityRows.Last().VerbKey != TEXT("Thinking")) return false;
			const FString Title = First.IsEmpty() ? FString(TEXT("Thinking")) : First;
			auto& Live = Row->Presentation->ActivityRows.Last();
			if (Live.Title != Title) { Live.Title = Title; Live.Detail = TranscriptActivityGroupDetail(Live.VerbKey, Title, Live.Count); }
		}
		else
		{
			// Open receipt: the thought is its own collapsed row.
			if (Row->Presentation->Kind != ETranscriptRowKind::Thought || !(Row->Id == FTranscriptBlockId{Id, Append.Base.PartIndex, -1})) return false;
			const FText Title = First.IsEmpty() ? LOCTEXT("Thinkingd08d8d", "Thinking") : FText::FromString(First);
			if (!Row->Presentation->Title.EqualTo(Title)) Row->Presentation->Title = Title;
		}
		Cached->Revision = Append.Revision;
		SeedAppendCache(Document, Id, *Cached);
		++GeometryRevision; ++Stats.AcceptedAppends; ++Stats.HeaderOnlyAppends;
		return true;
	}
	if (Part.Type != EACPContentBlockType::Text || Cached->TailRow < 0 || Cached->TailRow > Cached->Rows.Num()) return false;
	// The old final canonical block is at most 2048 characters. Validate only
	// its projected suffix; no earlier message rows are traversed or copied.
	const int32 OldCount = Cached->Rows.Num() - Cached->TailRow;
	const int32 First = Cached->FirstRow + Cached->TailRow;
	if (OldCount != Part.Blocks[Cached->TailBlock]->ParsedRows.Num()) return false;
	for (int32 Index = 0; Index < OldCount; ++Index)
		if (Rows[First + Index] != Cached->Rows[Cached->TailRow + Index]) return false;
	TArray<FTranscriptBlockPtr> Replacement;
	int32 NewTailRow = Cached->TailRow;
	for (int32 Index = Cached->TailBlock; Index < Part.Blocks.Num(); ++Index)
	{
		const auto& Block = Part.Blocks[Index];
		if (Index == Part.Blocks.Num() - 1) NewTailRow = Cached->TailRow + Replacement.Num();
		++Stats.BodyBlockVisits;
		if (!Block->Presentation) Block->Presentation = MakeShared<FTranscriptRowPresentation>();
		auto& View = *Block->Presentation;
		View.Kind = ETranscriptRowKind::Text; View.bDetail = View.bCode = View.bCodeStart = false; View.Language.Reset();
		View.PrefixCharacters = FMath::Clamp(Part.Prefix.Len() - Block->Id.SourceOffset, 0, Block->NumCharacters());
		View.SuffixCharacters = 0;
		AddMarkdown(Block, Replacement);
	}
	bRowsChanged = Replacement.Num() != OldCount;
	for (int32 Index = 0; !bRowsChanged && Index < OldCount; ++Index)
		bRowsChanged = Replacement[Index] != Rows[First + Index];
	// Shrink/reappend only the bounded suffix. Keep the TArray object supplied
	// to SListView and all completed row identities; never call RebuildList.
	Cached->Rows.SetNum(Cached->TailRow, EAllowShrinking::No);
	Cached->Rows.Append(Replacement);
	Rows.SetNum(First, EAllowShrinking::No); Rows.Append(Replacement);
	Stats.RowReferences += uint64(Replacement.Num()) * 3; // temporary + both arrays
	Cached->TailRow = NewTailRow; Cached->Revision = Append.Revision;
	SeedAppendCache(Document, Id, *Cached);
	++GeometryRevision; ++Stats.AcceptedAppends;
	return true;
}

void FTranscriptPresentation::AddMarkdown(const FTranscriptBlockPtr& Block, TArray<FTranscriptBlockPtr>& Rows)
{
	if (Block->ParsedRevision != Block->TextRevision)
	{
		const auto Previous = MoveTemp(Block->ParsedRows);
		const FString Source = ContentText(*Block);
		ParsedCharacters += Source.Len();
        auto Prepared = PrepareTranscriptMarkdown(Source, Block->bStartsInCode, Block->CodeLanguage, Block->bParagraphBefore, Block->bParagraphAfter);
        for (auto& Part : Prepared)
        {
            const FTranscriptBlockId Id{Block->Id.MessageId, Block->Id.PartIndex,
                Block->Id.SourceOffset + Block->Presentation->PrefixCharacters + Part.Offset};
            const auto* Existing = Previous.FindByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id == Id; });
            auto Row = Existing ? *Existing : MakeShared<FTranscriptBlock>();
            if (Row->Presentation && (Row->Presentation->bCode != Part.bCode || Row->Presentation->bCodeStart != Part.bCodeStart
                || Row->Presentation->bTable != Part.bTable || Row->Presentation->bMarkdown != Part.bMarkdown))
                Row = MakeShared<FTranscriptBlock>();
            Row->Id = Id; Row->Role = Block->Role; Row->Type = Block->Type;
            Row->bParagraphBefore = Part.bParagraphBefore; Row->bParagraphAfter = Part.bParagraphAfter;
            Row->bStreaming = Block->bStreaming; Row->bFirstInMessage = Block->bFirstInMessage && Block->ParsedRows.IsEmpty();
            if (Row->Text != Part.Text) { Row->Text = MoveTemp(Part.Text); Row->CachedText.Reset(); ++Row->TextRevision; }
            Row->Presentation = MakeShared<FTranscriptRowPresentation>(*Block->Presentation);
            auto& View = *Row->Presentation;
            View.PrefixCharacters = View.SuffixCharacters = 0;
            View.bMarkdown = Part.bMarkdown; View.bCode = Part.bCode; View.bCodeStart = Part.bCodeStart;
            View.bTable = Part.bTable; View.Language = MoveTemp(Part.Language);
            Block->ParsedRows.Add(Row);
        }
        Block->ParsedRevision = Block->TextRevision;
	}
	for (const auto& Row : Block->ParsedRows) { Row->bStreaming = Block->bStreaming; Row->Presentation->bDetail = Block->Presentation->bDetail; }
	Rows.Append(Block->ParsedRows);
}

FText FTranscriptPresentation::ContentDisplayText(const FTranscriptBlock& Block)
{
    if (Block.Type == EACPContentBlockType::Image)
        return LOCTEXT("RecordedImageInstructions", "[Recorded image: use Images to preview; missing data is unavailable]");
    return FText::FromString(ContentText(Block));
}

FString FTranscriptPresentation::ContentText(const FTranscriptBlock& Block)
{
	if (!Block.Presentation) return Block.CopyBlockText();
	const auto& View = *Block.Presentation;
	return Block.CopyBlockText().Mid(View.PrefixCharacters,
		FMath::Max(0, Block.NumCharacters() - View.PrefixCharacters - View.SuffixCharacters));
}

FString FTranscriptPresentation::CopyCode(const FTranscriptDocument& Document, const FTranscriptBlockId& Id)
{
	const auto& Parts = Document.GetParts(Id.MessageId);
	if (!Parts.IsValidIndex(Id.PartIndex)) return FString();
	const auto& Part = Parts[Id.PartIndex];
	TArray<FTextRange> Lines; FTextRange::CalculateLineRangesFromString(Part.Source, Lines);
	int32 CodeStart = INDEX_NONE;
	const int32 Offset = FMath::Max(0, Id.SourceOffset - Part.Prefix.Len());
	for (const auto& Line : Lines)
	{
		if (!Part.Source.Mid(Line.BeginIndex, Line.Len()).TrimStart().StartsWith(TEXT("```"))) continue;
		if (CodeStart == INDEX_NONE)
		{
			CodeStart = Line.EndIndex;
			if (Part.Source.IsValidIndex(CodeStart) && Part.Source[CodeStart] == TEXT('\r')) ++CodeStart;
			if (Part.Source.IsValidIndex(CodeStart) && Part.Source[CodeStart] == TEXT('\n')) ++CodeStart;
		}
		else
		{
			if (Offset >= CodeStart && Offset <= Line.BeginIndex) return Part.Source.Mid(CodeStart, Line.BeginIndex - CodeStart);
			CodeStart = INDEX_NONE;
		}
	}
	return CodeStart != INDEX_NONE && Offset >= CodeStart ? Part.Source.Mid(CodeStart) : Part.Source;
}

namespace
{
TArray<FTranscriptFoldPart> MakeFoldParts(const TArray<FTranscriptDocument::FPart>& Parts)
{
	TArray<FTranscriptFoldPart> Out; Out.Reserve(Parts.Num());
	for (const auto& Part : Parts)
	{
		FTranscriptFoldPart Fold;
		Fold.Type = Part.Type; Fold.ToolId = Part.ToolId; Fold.ToolKind = Part.ToolKind; Fold.ToolStatus = Part.ToolStatus;
		Fold.Timestamp = Part.Timestamp; Fold.bSuccess = Part.bSuccess;
		switch (Part.Type)
		{
		case EACPContentBlockType::ToolCall:
			Fold.Label = TranscriptToolLabel(Part).ToString(); Fold.FilePath = ExtractNativeToolFilePath(Part.ToolKind, Part.Source);
			Fold.bAwaitsUser = IsTranscriptUserQuestionTool(Part.ToolName); break;
		case EACPContentBlockType::ToolResult: Fold.ResultTail = Part.Source.Right(512); break;
		case EACPContentBlockType::Thought: Fold.TitleLine = TranscriptFirstLine(Part.Source); break;
		case EACPContentBlockType::Text: Fold.TitleLine = Part.Source.Left(TranscriptInterimPreviewCharacters); break;
		default: break;
		}
		Out.Add(MoveTemp(Fold));
	}
	return Out;
}
}

bool FTranscriptPresentation::Rebuild(FTranscriptDocument& Document, const TArray<FGuid>& Messages, TArray<FTranscriptBlockPtr>& Rows)
{
	++GeometryRevision; ++Stats.Rebuilds;
	LastProjectedMessage = Messages.IsEmpty() ? FGuid() : Messages.Last();
	TArray<FTranscriptBlockPtr> Next;
	TSet<FGuid> Retained;
	for (const FGuid& Id : Messages) Retained.Add(Id);
	for (const FGuid& Id : Messages)
	{
		const uint64 Revision = Document.MessageRevision(Id);
		if (auto* Cached = Projected.Find(Id); Cached && Cached->Revision == Revision)
		{
			Cached->FirstRow = Next.Num();
			Cached->Expansion = ExpansionRevision;
			Next.Append(Cached->Rows);
			continue;
		}
		const int32 FirstRow = Next.Num();
		// Toggle evicts Projected while keeping stable disclosure headers. Release
		// their old record references too, including children now hidden or removed.
		for (const auto& Pair : Headers) if (Pair.Key.MessageId == Id)
		{ Pair.Value->Presentation->ToolInput.Reset(); Pair.Value->Presentation->ToolOutput.Reset(); }
		const auto& Parts = Document.GetParts(Id);
		const auto& Blocks = Document.GetMessageBlocks(Id);
		if (Blocks.IsEmpty()) continue;
		const bool Assistant = Blocks[0]->Role == EACPMessageRole::Assistant;
		const bool Running = Document.IsStreaming(Id);
		int32 TailRow = INDEX_NONE, ThoughtRow = INDEX_NONE;
		TMap<FString, int32> Results;
		TMap<FString, int32> ChildCounts;
		TMap<int32, TSharedPtr<const FNativeToolDetailRecord>> ToolRecords;
		FNativeToolRecordBudget RecordBudget;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			const auto& Part = Parts[Index];
			if (Part.Type == EACPContentBlockType::ToolResult && !Part.ToolId.IsEmpty()) Results.Add(Part.ToolId, Index);
			if (Part.Type == EACPContentBlockType::ToolCall && !Part.ParentToolId.IsEmpty()) ++ChildCounts.FindOrAdd(Part.ParentToolId);
			if (auto Record = MakeNativeToolRecord(Part, RecordBudget)) ToolRecords.Add(Index, MoveTemp(Record));
		}
		// One fold rule: see NativeChatFold.h. The worker
		// preparation computes the identical plan for staged windows.
		const FTranscriptFoldPlan Fold = Assistant ? ComputeTranscriptFold(MakeFoldParts(Parts), Running) : FTranscriptFoldPlan();
		auto AddBody = [&](int32 Index, bool Detail, bool Code)
		{
			const auto& Part = Parts[Index];
			for (int32 BlockIndex = 0; BlockIndex < Part.Blocks.Num(); ++BlockIndex)
			{
				++Stats.BodyBlockVisits;
				if (Index == Parts.Num() - 1 && BlockIndex == Part.Blocks.Num() - 1) TailRow = Next.Num() - FirstRow;
				const auto& Block = Part.Blocks[BlockIndex];
				if (!Block->Presentation) Block->Presentation = MakeShared<FTranscriptRowPresentation>();
				auto& View = *Block->Presentation;
				View.Kind = ETranscriptRowKind::Text; View.bDetail = Detail; View.bCode = Code;
				View.ImageCount = BlockIndex == 0 && !Detail && (Part.Type == EACPContentBlockType::Image || (!Assistant && Part.Type == EACPContentBlockType::Text)) ? FMath::Max(Part.Type == EACPContentBlockType::Image ? 1 : 0, Part.ImageCount) : 0;
				View.ImagePartIndex = View.ImageCount > 0 ? Index : INDEX_NONE;
				View.bCodeStart = Code && BlockIndex == 0;
				View.Language = Code ? (Part.Type == EACPContentBlockType::ToolCall ? TEXT("Input") : TEXT("Output")) : FString();
				const int32 Start = Block->Id.SourceOffset, End = Start + Block->NumCharacters();
				View.PrefixCharacters = FMath::Clamp(Part.Prefix.Len() - Start, 0, Block->NumCharacters());
				View.SuffixCharacters = FMath::Clamp(End - Part.Prefix.Len() - Part.Source.Len(), 0, Block->NumCharacters() - View.PrefixCharacters);
				if (Block->Type == EACPContentBlockType::Image) { View.PrefixCharacters = 0; View.SuffixCharacters = 0; }
				if (Assistant && (Part.Type == EACPContentBlockType::Text || Part.Type == EACPContentBlockType::Thought) && !Code) AddMarkdown(Block, Next);
				else Next.Add(Block);
			}
		};
		if (!Assistant || !TranscriptHasReceipt(Fold, Running))
		{
			for (int32 Index = 0; Index < Parts.Num(); ++Index) AddBody(Index, false, false);
		}
		else
		{
			auto Activity = Header({Id, -1, -1}, ETranscriptRowKind::Activity);
			auto& ActivityView = *Activity->Presentation;
			ApplyTranscriptActivity(ActivityView, Fold, Running,
				Fold.Steps.IsEmpty() ? Document.MessageTimestamp(Id) : Parts[Fold.Steps[0]].Timestamp, Parts.Last().Timestamp);
			// A collapsed streaming thought updates the receipt's newest row in
			// place through the header-only append path.
			if (Running && !ActivityView.bExpanded && !Parts.IsEmpty() && Parts.Last().Type == EACPContentBlockType::Thought)
				ThoughtRow = Next.Num() - FirstRow;
			Next.Add(Activity);
			if (ActivityView.bExpanded)
			{
				for (int32 Position = 0; Position < Fold.Steps.Num(); ++Position)
				{
					const int32 Index = Fold.Steps[Position];
					const auto& Part = Parts[Index];
					if (Part.Type == EACPContentBlockType::Text) { AddBody(Index, true, false); continue; }
					const bool Thought = Part.Type == EACPContentBlockType::Thought;
					auto Step = Header({Id, Index, -1}, Thought ? ETranscriptRowKind::Thought : ETranscriptRowKind::Tool);
					auto& View = *Step->Presentation;
					const int32* ResultIndex = Results.Find(Part.ToolId);
					const auto* Result = ResultIndex ? &Parts[*ResultIndex] : Part.Type == EACPContentBlockType::ToolResult ? &Part : nullptr;
					const FString Status = Result && !Result->ToolStatus.IsEmpty() ? Result->ToolStatus : Part.ToolStatus;
					View.bFailed = Status == TEXT("failed") || (Result && !Result->bSuccess);
					View.bRunning = Running && !View.bFailed && (Status == TEXT("pending") || Status == TEXT("in_progress") || (Status.IsEmpty() && !Result));
					if (Thought) View.bRunning = Running && Position == Fold.Steps.Num() - 1;
					View.Started = Part.Timestamp;
					View.Title = Thought ? FText::FromString(FirstLine(Part.Source)) : TranscriptToolVerb(Result && !Result->ToolKind.IsEmpty() ? Result->ToolKind : Part.ToolKind, View.bRunning);
					if (View.Title.IsEmpty()) View.Title = LOCTEXT("Thinkingd08d8d", "Thinking");
					// An open receipt shows the streaming thought as its own collapsed
					// row; header-only appends refresh that row's title in place.
					if (Thought && Index == Parts.Num() - 1) ThoughtRow = Next.Num() - FirstRow;
					View.Label = Thought ? FText() : TranscriptToolLabel(Part);
					View.FilePath = Part.Type == EACPContentBlockType::ToolCall ? ExtractNativeToolFilePath(Part.ToolKind, Part.Source) : FString();
					View.ParentToolId = Part.ParentToolId.Left(512);
					View.ChildToolCount = ChildCounts.FindRef(Part.ToolId);
					View.ToolInput = Part.Type == EACPContentBlockType::ToolCall ? ToolRecords.FindRef(Index) : nullptr;
					View.ToolOutput = Result ? ToolRecords.FindRef(ResultIndex ? *ResultIndex : Index) : nullptr;
					View.ImageCount = !Thought && Result ? Result->ImageCount : 0;
					View.ImagePartIndex = View.ImageCount > 0 ? (ResultIndex ? *ResultIndex : Index) : INDEX_NONE;
					View.State = (View.bFailed ? LOCTEXT("Failed09fef5", "Failed") : (!Running && (Status == TEXT("pending") || Status == TEXT("in_progress")) ? LOCTEXT("Interrupted50be3a", "Interrupted") : FText::FromString(TEXT(""))));
					View.Preview = FText();
					if (View.bRunning && Result && !View.bExpanded)
					{
						FString Tail = Result->Source.Right(512).TrimStartAndEnd();
						int32 Newline; if (Tail.FindLastChar(TEXT('\n'), Newline)) Tail.RightChopInline(Newline + 1);
						View.Preview = FText::FromString(Tail);
					}
					Next.Add(Step);
					if (View.bExpanded)
					{
						AddBody(Index, true, !Thought);
						if (ResultIndex && *ResultIndex != Index) AddBody(*ResultIndex, true, true);
					}
				}
			}
			for (int32 Index : Fold.StandingBodies) AddBody(Index, false, false);
		}
		if (Assistant && !Running && Fold.AnswerText != INDEX_NONE)
		{
			auto Footer = Header({Id, -2, -1}, ETranscriptRowKind::Footer);
			Footer->Presentation->Started = Document.MessageTimestamp(Id);
			Next.Add(Footer);
		}
		auto& Cached = Projected.FindOrAdd(Id);
		Cached.Revision = Revision;
		Cached.FirstRow = FirstRow; Cached.TailRow = TailRow; Cached.ThoughtRow = ThoughtRow;
		Cached.Rows.Reset();
		for (int32 Index = FirstRow; Index < Next.Num(); ++Index) Cached.Rows.Add(Next[Index]);
		Stats.RowReferences += Cached.Rows.Num();
		SeedAppendCache(Document, Id, Cached);
	}
	for (auto It = Headers.CreateIterator(); It; ++It) if (!Retained.Contains(It.Key().MessageId)) It.RemoveCurrent();
	for (auto It = Expanded.CreateIterator(); It; ++It) if (!Retained.Contains(It->MessageId)) It.RemoveCurrent();
	for (auto It = Projected.CreateIterator(); It; ++It) if (!Retained.Contains(It.Key())) It.RemoveCurrent();
	const bool Changed = Next != Rows;
	Stats.RowReferences += Next.Num();
	Rows = MoveTemp(Next);
	return Changed;
}
}

#undef LOCTEXT_NAMESPACE
