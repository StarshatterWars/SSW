// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatDocument.h"

#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"

namespace NeoStackNativeChat
{
namespace
{
struct FSourceView
{
	FString Prefix;
	const FString* Text = nullptr;
	FString Suffix;
	EACPContentBlockType Type = EACPContentBlockType::Text;
};

FSourceView DescribePart(const FACPContentBlock* Block, int32 PartIndex)
{
	static const FString Empty;
	FSourceView View;
	View.Prefix = PartIndex > 0 ? TEXT("\n\n") : TEXT("");
	View.Text = Block ? &Block->Text : &Empty;
	if (!Block) return View;
	View.Type = Block->Type;
	switch (Block->Type)
	{
	case EACPContentBlockType::Thought: View.Prefix += TEXT("Thinking\n"); break;
	case EACPContentBlockType::ToolCall:
		View.Prefix += TEXT("Tool: ") + Block->ToolName + TEXT("\n");
		View.Text = &Block->ToolArguments;
		break;
	case EACPContentBlockType::ToolResult:
		View.Prefix += Block->bToolSuccess ? TEXT("Tool result\n") : TEXT("Tool failed\n");
		View.Text = &Block->ToolResultContent;
		if (!Block->ToolResultImages.IsEmpty()) View.Suffix = TEXT("\n[Tool-result images: use the Images menu]");
		break;
	case EACPContentBlockType::Image:
		View.Prefix += TEXT("[Recorded image: use Images to preview; missing data is unavailable]");
		View.Text = &Empty;
		break;
	case EACPContentBlockType::Error: View.Prefix += TEXT("Error: "); break;
	default: break;
	}
	return View;
}

int32 ScalarBoundaryBefore(const FString& Text, int32 Boundary)
{
	if (Boundary > 0 && Boundary < Text.Len())
	{
		if (sizeof(TCHAR) == 2)
		{
			const uint32 Before = static_cast<uint32>(Text[Boundary - 1]);
			const uint32 After = static_cast<uint32>(Text[Boundary]);
			if (Before >= 0xD800 && Before <= 0xDBFF && After >= 0xDC00 && After <= 0xDFFF) --Boundary;
		}
		if (Boundary > 0 && Text[Boundary - 1] == TEXT('\r') && Text[Boundary] == TEXT('\n')) --Boundary;
	}
	return Boundary;
}
}

FTranscriptWorkloadEstimate EstimateTranscriptWorkload(const FACPChatMessage& Message, int32 MaxPartsToInspect)
{
    FTranscriptWorkloadEstimate Estimate;
    Estimate.ContentParts = FMath::Max(1, Message.ContentBlocks.Num());
    if (Estimate.ContentParts > FMath::Max(0, MaxPartsToInspect)) { Estimate.bFullyCounted = false; return Estimate; }
    // Keep the envelope lengths aligned with DescribePart, without constructing
    // those strings (a hostile tool name can itself be megabytes long).
    for (int32 Index = 0; Index < Message.ContentBlocks.Num(); ++Index)
    {
        const auto& Part = Message.ContentBlocks[Index];
        Estimate.Characters += Part.ParentToolCallId.Len();
        if (Index > 0) Estimate.Characters += 2;
        switch (Part.Type)
        {
        case EACPContentBlockType::Thought:
            Estimate.Characters += Part.Text.Len() + int64(UE_ARRAY_COUNT(TEXT("Thinking\n")) - 1); break;
        case EACPContentBlockType::ToolCall:
            Estimate.Characters += Part.ToolArguments.Len() + int64(Part.ToolName.Len()) + UE_ARRAY_COUNT(TEXT("Tool: \n")) - 1; break;
        case EACPContentBlockType::ToolResult:
            Estimate.Characters += Part.ToolResultContent.Len() + int64(UE_ARRAY_COUNT(TEXT("Tool result\n")) - 1);
            if (!Part.ToolResultImages.IsEmpty()) Estimate.Characters += UE_ARRAY_COUNT(TEXT("\n[Images available in Agent Chat]")) - 1;
            break;
        case EACPContentBlockType::Image:
            Estimate.Characters += UE_ARRAY_COUNT(TEXT("[Recorded image: use Images to preview; missing data is unavailable]")) - 1; break;
        case EACPContentBlockType::Error:
            Estimate.Characters += Part.Text.Len() + int64(UE_ARRAY_COUNT(TEXT("Error: ")) - 1); break;
        default: Estimate.Characters += Part.Text.Len(); break;
        }
    }
    return Estimate;
}

const FText& FTranscriptBlock::GetText() const
{
	if (!CachedText.IsSet())
	{
		CachedText = FText::FromString(Text);
		if (Counters)
		{
			++Counters->TextMaterializations;
			Counters->MaterializedCharacters += Text.Len();
		}
	}
	return CachedText.GetValue();
}

FTranscriptDocument::FTranscriptDocument() : Counters(MakeShared<FTranscriptDocumentStats>()) {}

ETranscriptPreparationClass FTranscriptDocument::ClassifyPreparation(const FACPChatMessage& Message, int32 ThresholdCharacters)
{
    const int32 PartCount = FMath::Max(1, Message.ContentBlocks.Num());
    const FMessage* Existing = Messages.Find(Message.MessageId);
    // Metadata cardinality must not turn the classifier into another long UI
    // pass. Large tool histories go directly through worker preparation too.
    if (PartCount > 64 || (Existing && Existing->Parts.Num() > 64)) return ETranscriptPreparationClass::Background;
    TArray<FSourceView, TInlineAllocator<8>> Views;
    int64 Characters = 0;
    for (int32 Index = 0; Index < PartCount; ++Index)
    {
        if (Message.ContentBlocks.IsValidIndex(Index) && (Message.ContentBlocks[Index].ToolName.Len() > TranscriptBlockCharacters
            || Message.ContentBlocks[Index].ParentToolCallId.Len() > TranscriptBlockCharacters))
            return ETranscriptPreparationClass::Background;
        auto View = DescribePart(Message.ContentBlocks.IsValidIndex(Index) ? &Message.ContentBlocks[Index] : nullptr, Index);
        Characters += int64(View.Prefix.Len()) + View.Text->Len() + View.Suffix.Len();
        Views.Add(MoveTemp(View));
    }
    const bool LargeOldView = Existing && int64(Existing->Blocks.Num()) * TranscriptBlockCharacters >= ThresholdCharacters;
    if (Characters < ThresholdCharacters && !LargeOldView) return ETranscriptPreparationClass::Synchronous;
    if (!Existing || !Existing->bInitialized || Existing->Parts.Num() != PartCount || Existing->Role != Message.Role)
        return ETranscriptPreparationClass::Background;
    int64 AppendedCharacters = 0;
    for (int32 Index = 0; Index < PartCount; ++Index)
    {
        const auto& Old = Existing->Parts[Index]; const auto& View = Views[Index];
        if (Old.Type != View.Type || Old.Prefix != View.Prefix || Old.Suffix != View.Suffix)
            return ETranscriptPreparationClass::Background;
        if (Old.Source.Len() == View.Text->Len())
        {
            Counters->SourceComparisonCharacters += Old.Source.Len();
            if (!Old.Source.Equals(*View.Text, ESearchCase::CaseSensitive)) return ETranscriptPreparationClass::Background;
        }
        else
        {
            if (View.Text->Len() < Old.Source.Len() || !Old.Suffix.IsEmpty()) return ETranscriptPreparationClass::Background;
            AppendedCharacters += View.Text->Len() - Old.Source.Len();
            if (AppendedCharacters >= ThresholdCharacters) return ETranscriptPreparationClass::Background;
            Counters->SourceComparisonCharacters += Old.Source.Len();
            if (!View.Text->StartsWith(Old.Source, ESearchCase::CaseSensitive)) return ETranscriptPreparationClass::Background;
        }
    }
    return ETranscriptPreparationClass::Synchronous;
}

int32 FTranscriptDocument::RebuildTail(FPart& Part, const FGuid& MessageId, int32 PartIndex,
	const FString& AddedText, bool bReset, FTranscriptDocumentUpdate& Update)
{
	const int32 PreviousCount = Part.Blocks.Num();
	const int32 FirstChanged = bReset ? 0 : FMath::Max(0, PreviousCount - 1);
	TArray<FTranscriptBlockPtr> Previous;
	FTranscriptBlockPtr PreviousTail;
	if (bReset) Previous = MoveTemp(Part.Blocks);
	else if (PreviousCount > 0) PreviousTail = Part.Blocks.Last();
	const int32 BaseOffset = PreviousTail ? PreviousTail->Id.SourceOffset : 0;
	FString Tail = PreviousTail ? PreviousTail->Text : FString();
	Tail += AddedText;
	Counters->SegmentedCharacters += Tail.Len();
	// A true append retains the completed prefix in place. Only the unfinished
	// tail is removed/reinserted; a correction can reuse matching previous IDs.
	if (!bReset) Part.Blocks.SetNum(FirstChanged, EAllowShrinking::No);
	bool bStructureChanged = false;
	// The iterator references only the current unfinished tail plus new content.
	// Completed prefix blocks are never sent through Unicode segmentation again.
	TSharedRef<IBreakIterator> Boundaries = FBreakIterator::CreateCharacterBoundaryIterator();
	Boundaries->SetStringRef(Tail);
	int32 Offset = 0;
	bool bInCode = PreviousTail && PreviousTail->bStartsInCode;
	FString CodeLanguage = PreviousTail ? PreviousTail->CodeLanguage : FString();
	FNativeParagraphState ParagraphState = PreviousTail ? PreviousTail->ParagraphState : FNativeParagraphState();
	FTranscriptBlockPtr PreviousParagraph = Part.Blocks.IsEmpty() ? FTranscriptBlockPtr() : Part.Blocks.Last();
	bool bPreviousReported = false;
	auto FinishParagraph = [&](bool bContinues)
	{
		if (!PreviousParagraph || PreviousParagraph->bParagraphAfter == bContinues) return;
		PreviousParagraph->bParagraphAfter = bContinues;
		// Repair at most the immediate predecessor when the changing tail gains
		// structural syntax. Its source, ID/revision/FText and widget stay intact.
		if (!PreviousParagraph->ParsedRows.IsEmpty())
		{
			const auto& Last = PreviousParagraph->ParsedRows.Last();
			const auto View = Last->Presentation;
			Last->bParagraphAfter = bContinues && View && View->bMarkdown && !View->bCode && !View->bTable;
		}
		if (!bPreviousReported) { Update.ChangedBlocks.Add(PreviousParagraph); bPreviousReported = true; }
	};
	do
	{
		int32 End = Offset + FMath::Min(TranscriptBlockCharacters, Tail.Len() - Offset);
		bool bGraphemeSplit = false;
		if (End < Tail.Len())
		{
			const int32 Candidate = Boundaries->MoveToCandidateBefore(End + 1);
			if (Candidate > Offset && Candidate <= End) End = Candidate;
			else
			{
				// A single grapheme can contain arbitrarily many combining marks.
				// Keep the layout budget hard without breaking UTF-16 surrogate pairs.
				End = ScalarBoundaryBefore(Tail, End);
				bGraphemeSplit = true;
			}
			// Prefer a nearby complete line. Never trim or insert source characters.
			bool bFoundLineBreak = false;
			for (int32 Index = End - 1; Index >= Offset + TranscriptBlockCharacters / 2; --Index)
			{
				if (Tail[Index] == TEXT('\n')) { End = Index + 1; bGraphemeSplit = false; bFoundLineBreak = true; break; }
			}
			if (!bFoundLineBreak)
			{
				// Separate Slate rows must not introduce a visual break inside an
				// ordinary prose word. Keep the separating space/tab in the source;
				// a following combining mark can make it part of a larger grapheme.
				for (int32 Index = End - 1; Index >= Offset + TranscriptBlockCharacters / 2; --Index)
				{
					if ((Tail[Index] == TEXT(' ') || Tail[Index] == TEXT('\t'))
						&& Boundaries->MoveToCandidateBefore(Index + 2) == Index + 1)
					{
						End = Index + 1; bGraphemeSplit = false; break;
					}
				}
			}
			End = ScalarBoundaryBefore(Tail, End);
		}

		const FTranscriptBlockId Id{MessageId, PartIndex, BaseOffset + Offset};
		const int32 BlockIndex = Part.Blocks.Num();
		const FTranscriptBlockPtr OldBlock = bReset
			? (Previous.IsValidIndex(BlockIndex) ? Previous[BlockIndex] : FTranscriptBlockPtr())
			: (BlockIndex == FirstChanged ? PreviousTail : FTranscriptBlockPtr());
		FTranscriptBlockPtr Block = OldBlock && OldBlock->Id == Id ? OldBlock : MakeShared<FTranscriptBlock>();
		const bool bNew = Block != OldBlock;
		bStructureChanged |= bNew;
		++Counters->PreparedBlocks;
		FString NewText = Tail.Mid(Offset, End - Offset);
		FNativeParagraphSegment Paragraph;
		if (Part.Type == EACPContentBlockType::Text || Part.Type == EACPContentBlockType::Thought)
			Paragraph = InspectNativeParagraphSegment(NewText, ParagraphState);
		Counters->ParagraphSourceCharacters += Paragraph.InspectedCharacters;
		FinishParagraph(Paragraph.bContinuesBefore);
		const bool bParagraphChanged = !(Block->ParagraphState == ParagraphState)
			|| Block->bParagraphBefore != Paragraph.bContinuesBefore;
		Block->ParagraphState = ParagraphState; ParagraphState = Paragraph.End;
		Block->bParagraphBefore = Paragraph.bContinuesBefore;
		const bool bCodeContextChanged = Block->bStartsInCode != bInCode || Block->CodeLanguage != CodeLanguage;
		Block->bStartsInCode = bInCode;
		Block->CodeLanguage = CodeLanguage;
		// Most prose has no fences. Do not allocate one FString per source line.
		for (int32 Fence = NewText.Find(TEXT("```")); Fence != INDEX_NONE;
			Fence = NewText.Find(TEXT("```"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Fence + 3))
		{
			int32 Begin = Fence;
			while (Begin > 0 && NewText[Begin - 1] == TEXT(' ')) --Begin;
			if (Fence - Begin <= 3 && (Begin == 0 || NewText[Begin - 1] == TEXT('\n')))
			{
				bInCode = !bInCode;
				int32 FenceEnd = NewText.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Fence + 3);
				if (FenceEnd == INDEX_NONE) FenceEnd = NewText.Len();
				CodeLanguage = bInCode ? NewText.Mid(Fence + 3, FenceEnd - Fence - 3).TrimStartAndEnd() : FString();
			}
		}
		const bool bTextChanged = bNew || Block->Text != NewText;
		const bool bChanged = bTextChanged || bCodeContextChanged || bParagraphChanged || Block->Type != Part.Type;
		if (bTextChanged)
		{
			Block->Text = MoveTemp(NewText);
			Block->CachedText.Reset();
		}
		if (bChanged)
		{
			if (!bNew) ++Block->TextRevision;
			// Each prepared segment appears once; block IDs cannot repeat in this
			// loop, so plain Add is correct and linear.
			Update.ChangedBlocks.Add(Block);
		}
		Block->Id = Id;
		Block->Type = Part.Type;
		Block->bGraphemeSplit = bGraphemeSplit;
		Block->Counters = Counters;
		Part.Blocks.Add(Block);
		PreviousParagraph = Block; bPreviousReported = bChanged;
		Offset = End;
	} while (Offset < Tail.Len());
	FinishParagraph(false);
	Boundaries->ClearString();
	bStructureChanged |= PreviousCount != Part.Blocks.Num();
	return bStructureChanged ? FirstChanged : INDEX_NONE;
}

FTranscriptDocumentUpdate FTranscriptDocument::UpdateMessage(const FACPChatMessage& Message, uint64 Revision)
{
	FTranscriptDocumentUpdate Update;
	FMessage& Cached = Messages.FindOrAdd(Message.MessageId);
	if (Cached.bInitialized && Revision <= Cached.Revision)
	{
		++Counters->UnchangedRevisions;
		return Update;
	}
	++Counters->MessageUpdates;
	const int32 PartCount = FMath::Max(1, Message.ContentBlocks.Num());
	const FTranscriptBlockPtr PreviousTail = Cached.Blocks.IsEmpty() ? FTranscriptBlockPtr() : Cached.Blocks.Last();
	const int32 PreviousTailPart = PreviousTail ? PreviousTail->Id.PartIndex : INDEX_NONE;
	const int32 PreviousTailBlock = Cached.Parts.IsValidIndex(PreviousTailPart) ? Cached.Parts[PreviousTailPart].Blocks.Num() - 1 : INDEX_NONE;
	// Removing trailing parts only removes their flattened suffix. Existing
	// completed references stay in place for the usual last-part stream append.
	int32 FirstStructureBlock = PartCount < Cached.Parts.Num() ? Cached.Parts[PartCount].FirstBlockIndex : INDEX_NONE;
	Cached.Parts.SetNum(PartCount);
	int32 PartStart = 0;
	for (int32 Index = 0; Index < PartCount; ++Index)
	{
		FPart& Part = Cached.Parts[Index];
		Part.FirstBlockIndex = PartStart;
		if (Message.ContentBlocks.IsValidIndex(Index))
		{
			const auto& Source = Message.ContentBlocks[Index];
			if (Part.ToolId != Source.ToolCallId || Part.ToolName != Source.ToolName || Part.ToolKind != Source.ToolCallKind
				|| Part.ToolStatus != Source.ToolCallStatus || Part.ParentToolId != Source.ParentToolCallId || Part.bSuccess != Source.bToolSuccess || Part.Timestamp != Source.Timestamp || Part.ImageCount != Source.ToolResultImages.Num())
				Update.bChanged = true;
			Part.ToolId = Source.ToolCallId; Part.ToolName = Source.ToolName;
			Part.ToolKind = Source.ToolCallKind; Part.ToolStatus = Source.ToolCallStatus;
			Part.ParentToolId = Source.ParentToolCallId;
			Part.Timestamp = Source.Timestamp; Part.bSuccess = Source.bToolSuccess;
			Part.ImageCount = Source.ToolResultImages.Num();
		}
		const FSourceView View = DescribePart(Message.ContentBlocks.IsValidIndex(Index) ? &Message.ContentBlocks[Index] : nullptr, Index);
		const bool bEnvelopeUnchanged = Part.Type == View.Type && Part.Prefix == View.Prefix && Part.Suffix == View.Suffix;
		const bool bCanReuse = !Part.Blocks.IsEmpty() && bEnvelopeUnchanged;
		bool bUnchanged = false;
		if (bCanReuse && Part.Source.Len() == View.Text->Len())
		{
			Counters->SourceComparisonCharacters += Part.Source.Len();
			bUnchanged = Part.Source.Equals(*View.Text, ESearchCase::CaseSensitive);
		}
		if (!bUnchanged)
		{
			++Counters->FormattedParts;
			bool bAppend = bCanReuse && Part.Suffix.IsEmpty() && View.Text->Len() > Part.Source.Len();
			if (bAppend)
			{
				// A revision alone does not prove append semantics: a longer
				// replacement may modify the beginning. Snapshot fallbacks still
				// need this validation; proven service deltas use ApplyAppend.
				Counters->SourceComparisonCharacters += Part.Source.Len();
				bAppend = View.Text->StartsWith(Part.Source, ESearchCase::CaseSensitive);
			}
			int32 ChangedBlock = INDEX_NONE;
			if (bAppend)
			{
				const FString Delta = View.Text->Mid(Part.Source.Len());
				Part.Source.Append(Delta);
				Counters->AppendedCharacters += Delta.Len();
				ChangedBlock = RebuildTail(Part, Message.MessageId, Index, Delta, false, Update);
			}
			else
			{
				++Counters->RebuiltParts;
				Part.Type = View.Type;
				Part.Prefix = View.Prefix;
				Part.Source = *View.Text;
				Part.Suffix = View.Suffix;
				ChangedBlock = RebuildTail(Part, Message.MessageId, Index, Part.Prefix + Part.Source + Part.Suffix, true, Update);
			}
			if (ChangedBlock != INDEX_NONE)
				FirstStructureBlock = FirstStructureBlock == INDEX_NONE ? PartStart + ChangedBlock : FMath::Min(FirstStructureBlock, PartStart + ChangedBlock);
			Update.bChanged = true;
		}
		PartStart += Part.Blocks.Num();
	}
	if (FirstStructureBlock != INDEX_NONE)
	{
		Cached.Blocks.SetNum(FirstStructureBlock, EAllowShrinking::No);
		for (const FPart& Part : Cached.Parts)
		{
			const int32 First = FMath::Max(0, FirstStructureBlock - Part.FirstBlockIndex);
			if (First < Part.Blocks.Num())
			{
				Cached.Blocks.Append(Part.Blocks.GetData() + First, Part.Blocks.Num() - First);
				Counters->FlattenedBlockReferences += Part.Blocks.Num() - First;
			}
		}
		Update.bStructureChanged = true;
	}

	TSet<const FTranscriptBlock*> Changed;
	for (const auto& Block : Update.ChangedBlocks) Changed.Add(Block.Get());
	TSet<const FTranscriptBlock*> Visited;
	auto UpdateFlags = [&](const FTranscriptBlockPtr& Block)
	{
		if (!Block || Visited.Contains(Block.Get())) return;
		Visited.Add(Block.Get());
		++Counters->MetadataBlockVisits;
		const bool bFirst = !Cached.Blocks.IsEmpty() && Block == Cached.Blocks[0];
		const bool bStreaming = Message.bIsStreaming && !Cached.Blocks.IsEmpty() && Block == Cached.Blocks.Last();
		if (Block->Role != Message.Role || Block->bStreaming != bStreaming || Block->bFirstInMessage != bFirst)
		{
			Block->Role = Message.Role;
			Block->bStreaming = bStreaming;
			Block->bFirstInMessage = bFirst;
			if (!Changed.Contains(Block.Get())) { Changed.Add(Block.Get()); Update.ChangedBlocks.Add(Block); }
			Update.bChanged = true;
		}
	};
	if (Cached.bInitialized && Cached.Role != Message.Role)
	{
		// A genuine role correction affects every row. The common stream update
		// instead visits only changed segments and the old/new tail and first row.
		for (const auto& Block : Cached.Blocks) UpdateFlags(Block);
	}
	else
	{
		const int32 ChangedCount = Update.ChangedBlocks.Num();
		for (int32 Index = 0; Index < ChangedCount; ++Index) UpdateFlags(Update.ChangedBlocks[Index]);
		// Earlier parts can change row count in the same snapshot that appends
		// a new final part. The old flattened position then moves, while a reused
		// segment retains its part-local index. Check that identity in O(1).
		if (PreviousTail && Cached.Parts.IsValidIndex(PreviousTailPart)
			&& Cached.Parts[PreviousTailPart].Blocks.IsValidIndex(PreviousTailBlock)
			&& Cached.Parts[PreviousTailPart].Blocks[PreviousTailBlock] == PreviousTail)
			UpdateFlags(PreviousTail);
		if (!Cached.Blocks.IsEmpty()) { UpdateFlags(Cached.Blocks[0]); UpdateFlags(Cached.Blocks.Last()); }
	}
	Update.bChanged |= Update.bStructureChanged;
	Cached.bInitialized = true;
	Cached.Revision = Revision;
	Cached.Role = Message.Role;
	Cached.bStreaming = Message.bIsStreaming;
	Cached.Timestamp = Message.Timestamp;
	return Update;
}

bool FTranscriptDocument::GetAppendCursor(const FGuid& MessageId, FACPMessageAppendCursor& OutCursor) const
{
	OutCursor = FACPMessageAppendCursor();
	const auto* Message = Messages.Find(MessageId);
	if (!Message || !Message->bInitialized || Message->Parts.IsEmpty()) return false;
	const auto& Part = Message->Parts.Last();
	if ((Part.Type != EACPContentBlockType::Text && Part.Type != EACPContentBlockType::Thought)
		|| !Part.Suffix.IsEmpty() || Part.Blocks.IsEmpty()) return false;
	OutCursor = {MessageId, Message->Revision, Message->Parts.Num() - 1, Part.Source.Len()};
	return true;
}

bool FTranscriptDocument::ApplyAppend(const FACPMessageAppend& Append, FTranscriptDocumentUpdate& OutUpdate)
{
	OutUpdate = FTranscriptDocumentUpdate();
	auto* Message = Messages.Find(Append.Base.MessageId);
	if (!Message || !Message->bInitialized || Message->Revision != Append.Base.Revision
		|| Append.Revision <= Append.Base.Revision || Append.Text.IsEmpty() || Append.Text.Len() > FACPMessageAppend::MaxCharacters
		|| Message->Blocks.IsEmpty()
		|| Append.Base.PartIndex != Message->Parts.Num() - 1 || Message->Parts.IsEmpty()) return false;
	auto& Part = Message->Parts.Last();
	if (Part.Type != Append.Type || (Part.Type != EACPContentBlockType::Text && Part.Type != EACPContentBlockType::Thought)
		|| Part.Source.Len() != Append.Base.SourceCharacters || !Part.Suffix.IsEmpty() || Part.Blocks.IsEmpty()) return false;
	const auto PreviousTail = Message->Blocks.Last();
	Part.Source.Append(Append.Text);
	++Counters->MessageUpdates; ++Counters->FormattedParts; ++Counters->AcceptedAppendDeltas;
	Counters->AppendedCharacters += Append.Text.Len();
	const int32 FirstChanged = RebuildTail(Part, Append.Base.MessageId, Append.Base.PartIndex, Append.Text, false, OutUpdate);
	if (FirstChanged != INDEX_NONE)
	{
		Message->Blocks.SetNum(Part.FirstBlockIndex + FirstChanged, EAllowShrinking::No);
		Message->Blocks.Append(Part.Blocks.GetData() + FirstChanged, Part.Blocks.Num() - FirstChanged);
		Counters->FlattenedBlockReferences += Part.Blocks.Num() - FirstChanged;
		OutUpdate.bStructureChanged = true;
	}
	TSet<const FTranscriptBlock*> Visited;
	auto UpdateFlags = [&](const FTranscriptBlockPtr& Block)
	{
		if (!Block || Visited.Contains(Block.Get())) return;
		Visited.Add(Block.Get()); ++Counters->MetadataBlockVisits;
		const bool bStreaming = Message->bStreaming && Block == Message->Blocks.Last();
		const bool bFirst = Block == Message->Blocks[0];
		if (Block->Role != Message->Role || Block->bStreaming != bStreaming || Block->bFirstInMessage != bFirst)
		{
			Block->Role = Message->Role; Block->bStreaming = bStreaming; Block->bFirstInMessage = bFirst;
			OutUpdate.ChangedBlocks.AddUnique(Block);
		}
	};
	const int32 ChangedCount = OutUpdate.ChangedBlocks.Num();
	for (int32 Index = 0; Index < ChangedCount; ++Index) UpdateFlags(OutUpdate.ChangedBlocks[Index]);
	// Only an existing tail can cease streaming. Completed prefix rows stay put.
	UpdateFlags(PreviousTail); UpdateFlags(Message->Blocks[0]); UpdateFlags(Message->Blocks.Last());
	OutUpdate.bChanged = true;
	Message->Revision = Append.Revision;
	return true;
}

const TArray<FTranscriptDocument::FPart>& FTranscriptDocument::GetParts(const FGuid& MessageId) const
{
	static const TArray<FPart> Empty;
	const FMessage* Message = Messages.Find(MessageId);
	return Message ? Message->Parts : Empty;
}

bool FTranscriptDocument::IsStreaming(const FGuid& MessageId) const
{
	const FMessage* Message = Messages.Find(MessageId);
	return Message && Message->bStreaming;
}

FDateTime FTranscriptDocument::MessageTimestamp(const FGuid& MessageId) const
{
	const FMessage* Message = Messages.Find(MessageId);
	return Message ? Message->Timestamp : FDateTime();
}

uint64 FTranscriptDocument::MessageRevision(const FGuid& MessageId) const
{
	const FMessage* Message = Messages.Find(MessageId);
	return Message ? Message->Revision : 0;
}

const TArray<FTranscriptBlockPtr>& FTranscriptDocument::GetMessageBlocks(const FGuid& MessageId) const
{
	static const TArray<FTranscriptBlockPtr> Empty;
	const FMessage* Message = Messages.Find(MessageId);
	return Message ? Message->Blocks : Empty;
}

EACPMessageRole FTranscriptDocument::MessageRole(const FGuid& MessageId) const
{
	const FMessage* Message = Messages.Find(MessageId);
	return Message ? Message->Role : EACPMessageRole::Assistant;
}

FString FTranscriptDocument::CopyMessageText(const FGuid& MessageId) const
{
	FString Result;
	if (const FMessage* Message = Messages.Find(MessageId))
		for (const FPart& Part : Message->Parts) { Result += Part.Prefix; Result += Part.Source; Result += Part.Suffix; }
	return Result;
}

void FTranscriptDocument::RetainMessages(const TSet<FGuid>& MessageIds)
{
	for (auto It = Messages.CreateIterator(); It; ++It)
		if (!MessageIds.Contains(It.Key())) It.RemoveCurrent();
}

void FTranscriptDocument::Reset()
{
	Messages.Reset();
	Counters = MakeShared<FTranscriptDocumentStats>();
}

FTranscriptDocumentStats FTranscriptDocument::GetStats() const
{
	FTranscriptDocumentStats Stats = *Counters;
	Stats.RetainedMessages = Messages.Num();
	for (const auto& Entry : Messages)
	{
		Stats.RetainedBlocks += Entry.Value.Blocks.Num();
		for (const FPart& Part : Entry.Value.Parts)
			Stats.RetainedSourceCharacters += Part.Prefix.Len() + Part.Source.Len() + Part.Suffix.Len();
	}
	return Stats;
}

FTranscriptAnchor CaptureTranscriptAnchor(const TArray<FTranscriptBlockPtr>& Rows, double ScrollOffset)
{
	FTranscriptAnchor Anchor;
	if (!FMath::IsFinite(ScrollOffset) || Rows.IsEmpty()) return Anchor;
	const double Clamped = FMath::Clamp(ScrollOffset, 0.0, static_cast<double>(Rows.Num()) - 0.000001);
	const int32 Index = FMath::FloorToInt(Clamped);
	if (!Rows[Index]) return Anchor;
	Anchor.Id = Rows[Index]->Id;
	Anchor.IntraRowFraction = Clamped - Index;
	Anchor.bValid = true;
	return Anchor;
}

TOptional<double> ResolveTranscriptAnchor(const TArray<FTranscriptBlockPtr>& Rows, const FTranscriptAnchor& Anchor)
{
	if (Anchor.bValid)
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
			if (Rows[Index] && Rows[Index]->Id == Anchor.Id)
				return Index + FMath::Clamp(Anchor.IntraRowFraction, 0.0, 1.0);
	return {};
}
}
