// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatDocument.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Internationalization/BreakIterator.h"
#include "Internationalization/IBreakIterator.h"

namespace NeoStackNativeChat
{
namespace
{
FACPChatMessage MakeMessage(const FString& Text, bool bStreaming = false)
{
	FACPChatMessage Message;
	Message.Role = EACPMessageRole::Assistant;
	Message.bIsStreaming = bStreaming;
	FACPContentBlock Part;
	Part.Text = Text;
	Part.bIsStreaming = bStreaming;
	Message.ContentBlocks.Add(MoveTemp(Part));
	return Message;
}

FString JoinBlocks(const TArray<FTranscriptBlockPtr>& Blocks)
{
	FString Joined;
	for (const auto& Block : Blocks) Joined += Block->CopyBlockText();
	return Joined;
}

// Reference whole-history formatter used only as the benchmark baseline; keeps
// its 16K truncation and whole-message string operations. Both benchmark cases
// use one fixture but perform different work: eager whole history versus a lazy
// visible window. Not an equal-work algorithm comparison.
FString BaselineFormatMessage(const FACPChatMessage& Message)
{
	constexpr int32 Limit = 16000;
	FString Result;
	bool bTruncated = false;
	auto Append = [&](const FString& Value)
	{
		const int32 Remaining = Limit - Result.Len();
		Result.Append(Value.Left(FMath::Max(0, Remaining)));
		bTruncated |= Value.Len() > Remaining;
	};
	for (const FACPContentBlock& Block : Message.ContentBlocks)
	{
		if (Result.Len() >= Limit) { bTruncated = true; break; }
		if (!Result.IsEmpty()) Append(TEXT("\n\n"));
		switch (Block.Type)
		{
		case EACPContentBlockType::Thought: Append(TEXT("Thinking\n")); Append(Block.Text); break;
		case EACPContentBlockType::ToolCall:
			Append(TEXT("Tool: ")); Append(Block.ToolName); Append(TEXT("\n")); Append(Block.ToolArguments); break;
		case EACPContentBlockType::ToolResult:
			Append(Block.bToolSuccess ? TEXT("Tool result\n") : TEXT("Tool failed\n")); Append(Block.ToolResultContent);
			if (!Block.ToolResultImages.IsEmpty()) Append(TEXT("\n[Images available in Agent Chat]"));
			break;
		case EACPContentBlockType::Image: Append(TEXT("[Recorded image: use Images to preview; missing data is unavailable]")); break;
		case EACPContentBlockType::Error: Append(TEXT("Error: ")); Append(Block.Text); break;
		default: Append(Block.Text); break;
		}
	}
	if (bTruncated) Result += TEXT("\n\n[Preview truncated. Open Agent Chat for the full content.]");
	return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentBoundedTest, "NeoStack.NativeChat.Document.BoundedUnicodeCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentBoundedTest::RunTest(const FString&)
{
	FTranscriptDocument Document;
	// Place surrogate pairs, a combining sequence, a ZWJ family and CRLF close
	// to candidate block boundaries. Repetition also exceeds the baseline formatter's 16K cap.
	FString Source;
	const FString Unicode = TEXT("\U0001F600 e\u0301 \U0001F469\u200D\U0001F469\u200D\U0001F467\u200D\U0001F466 \u0928\u092E\u0938\u094D\u0924\u0947\r\n");
	for (int32 Index = 0; Index < 40; ++Index)
		Source += FString::ChrN(TranscriptBlockCharacters - 3, TEXT('x')) + Unicode;
	FACPChatMessage Message = MakeMessage(Source);
	Document.UpdateMessage(Message, 1);
	const auto& Blocks = Document.GetMessageBlocks(Message.MessageId);
	TestTrue(TEXT("Long source is split into many bounded blocks"), Blocks.Num() > 20);
	TestEqual(TEXT("Full copy retains exact Unicode, whitespace and all content"), Document.CopyMessageText(Message.MessageId), Source);
	TestEqual(TEXT("Concatenating render blocks loses or inserts no source text"), JoinBlocks(Blocks), Source);
	TestEqual(TEXT("Source presentation creates no FText before rows are visible"), Document.GetStats().TextMaterializations, uint64(0));
	TSharedRef<IBreakIterator> Boundaries = FBreakIterator::CreateCharacterBoundaryIterator();
	Boundaries->SetStringRef(Source);
	for (const auto& Block : Blocks)
	{
		TestTrue(TEXT("Every ordinary Unicode block is within the layout cap"), Block->NumCharacters() <= TranscriptBlockCharacters);
		TestFalse(TEXT("Ordinary graphemes are not split"), Block->bGraphemeSplit);
		if (Block->Id.SourceOffset > 0)
			TestEqual(TEXT("Block starts at a complete grapheme boundary"), Boundaries->MoveToCandidateBefore(Block->Id.SourceOffset + 1), Block->Id.SourceOffset);
	}
	Boundaries->ClearString();
	for (int32 Index = 0; Index < FMath::Min(3, Blocks.Num()); ++Index) { Blocks[Index]->GetText(); Blocks[Index]->GetText(); }
	TestEqual(TEXT("Only three visible texts materialize once"), Document.GetStats().TextMaterializations, uint64(3));
	TestTrue(TEXT("Visible text allocation is bounded independently of source length"), Document.GetStats().MaterializedCharacters <= uint64(3 * TranscriptBlockCharacters));

	FString Prose;
	for (int32 Index = 0; Index < 160; ++Index)
		Prose += TEXT("Native streaming stays inside Slate.\tKeep ordinary words and Unicode e\u0301 \U0001F600 together. ");
	FTranscriptDocument ProseDocument;
	FACPChatMessage ProseMessage = MakeMessage(Prose, true);
	for (uint64 Revision = 1; Revision <= 2; ++Revision)
	{
		if (Revision == 2) ProseMessage.ContentBlocks[0].Text += Prose;
		ProseDocument.UpdateMessage(ProseMessage, Revision);
		const auto& ProseBlocks = ProseDocument.GetMessageBlocks(ProseMessage.MessageId);
		TestTrue(TEXT("Prose fixture crosses several visual row boundaries"), ProseBlocks.Num() > 3);
		TestEqual(TEXT("Readable row breaks retain every source character, including spaces and tabs"), JoinBlocks(ProseBlocks), ProseMessage.ContentBlocks[0].Text);
		TestEqual(TEXT("Full prose copy remains exact after initial layout and streaming append"), ProseDocument.CopyMessageText(ProseMessage.MessageId), ProseMessage.ContentBlocks[0].Text);
		Boundaries->SetStringRef(ProseMessage.ContentBlocks[0].Text);
		for (int32 Index = 0; Index < ProseBlocks.Num(); ++Index)
		{
			const auto& Block = ProseBlocks[Index];
			TestTrue(TEXT("Whitespace preference retains the hard layout cap"), Block->NumCharacters() <= TranscriptBlockCharacters);
			if (Index + 1 < ProseBlocks.Num())
			{
				const FString& Text = Block->CopyBlockText();
				TestTrue(TEXT("Prose row boundaries never split ordinary words when nearby whitespace is available"),
					!Text.IsEmpty() && (Text[Text.Len() - 1] == TEXT(' ') || Text[Text.Len() - 1] == TEXT('\t')));
				const int32 Boundary = Block->Id.SourceOffset + Block->NumCharacters();
				TestEqual(TEXT("Preferred prose breaks still end at complete Unicode graphemes"), Boundaries->MoveToCandidateBefore(Boundary + 1), Boundary);
			}
		}
		Boundaries->ClearString();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentAppendTest, "NeoStack.NativeChat.Document.StreamingTail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentAppendTest::RunTest(const FString&)
{
	FTranscriptDocument Document;
	FACPChatMessage Message = MakeMessage(FString::ChrN(20000, TEXT('a')), true);
	Document.UpdateMessage(Message, 1);
	TArray<FTranscriptBlockPtr> Before = Document.GetMessageBlocks(Message.MessageId);
	const FText CompletedText = Before[0]->GetText();
	const uint64 CompletedRevision = Before[0]->TextRevision;
	const uint64 TailRevision = Before.Last()->TextRevision;
	const auto StatsBefore = Document.GetStats();
	Message.ContentBlocks[0].Text += TEXT(" new tail");
	const auto Change = Document.UpdateMessage(Message, 2);
	const auto& After = Document.GetMessageBlocks(Message.MessageId);
	TestFalse(TEXT("Small tail append does not rebuild row structure"), Change.bStructureChanged);
	TestEqual(TEXT("Only mutable tail reports changed text"), Change.ChangedBlocks.Num(), 1);
	for (int32 Index = 0; Index < Before.Num() - 1; ++Index)
		TestTrue(TEXT("Completed prefix keeps stable block objects"), Before[Index] == After[Index]);
	TestEqual(TEXT("Completed prefix text revision stays unchanged"), After[0]->TextRevision, CompletedRevision);
	TestTrue(TEXT("Completed FText retains identity"), After[0]->GetText().IdenticalTo(CompletedText));
	TestTrue(TEXT("Mutable tail retains identity but increments revision"), Before.Last() == After.Last() && After.Last()->TextRevision > TailRevision);
	TestEqual(TEXT("Appending does not reconstruct earlier source parts"), Document.GetStats().RebuiltParts, StatsBefore.RebuiltParts);
	TestEqual(TEXT("Append instrumentation counts only incoming characters"), Document.GetStats().AppendedCharacters, uint64(9));
	const uint64 Formatted = Document.GetStats().FormattedParts;
	Document.UpdateMessage(Message, 2);
	Document.UpdateMessage(Message, 1);
	TestEqual(TEXT("Duplicate and stale revisions do not format content"), Document.GetStats().FormattedParts, Formatted);
	Message.bIsStreaming = false;
	Document.UpdateMessage(Message, 3);
	TestFalse(TEXT("Finalization clears the live-tail status"), Document.GetMessageBlocks(Message.MessageId).Last()->bStreaming);
	TestEqual(TEXT("Finalization does not format unchanged text"), Document.GetStats().FormattedParts, Formatted);
	TestEqual(TEXT("Copy after streaming is exact"), Document.CopyMessageText(Message.MessageId), Message.ContentBlocks[0].Text);

	Message.ContentBlocks[0].Text = TEXT("Replacement content");
	Document.UpdateMessage(Message, 4);
	TestEqual(TEXT("Nonappend revisions replace all obsolete content"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Message.ContentBlocks[0].Text);
	TestTrue(TEXT("Correction may reuse the stable first block"), Document.GetMessageBlocks(Message.MessageId)[0] == Before[0]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentWindowTest, "NeoStack.NativeChat.Document.WindowAndAnchor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentWindowTest::RunTest(const FString&)
{
	FTranscriptDocument Document;
	TArray<FTranscriptBlockPtr> Rows;
	TSet<FGuid> CurrentWindow;
	// Simulate a 10k-message provider: only the requested newest 100 messages
	// enter presentation. No Slate renderer, RHI, or network connection is needed.
	for (int32 Index = 9900; Index < 10000; ++Index)
	{
		FACPChatMessage Message = MakeMessage(FString::Printf(TEXT("Message %d"), Index));
		Document.UpdateMessage(Message, 1);
		CurrentWindow.Add(Message.MessageId);
		Rows.Append(Document.GetMessageBlocks(Message.MessageId));
	}
	TestEqual(TEXT("Formatting work follows the requested window, not total history"), Document.GetStats().FormattedParts, uint64(100));
	TestEqual(TEXT("Offscreen rows do not materialize text"), Document.GetStats().TextMaterializations, uint64(0));
	const auto Anchor = CaptureTranscriptAnchor(Rows, 25.375);
	const auto LastRowAnchor = CaptureTranscriptAnchor(Rows, 99.75);
	TestTrue(TEXT("Last row's fractional position is retained"), FMath::IsNearlyEqual(LastRowAnchor.IntraRowFraction, 0.75));
	TArray<FTranscriptBlockPtr> Prepended;
	for (int32 Index = 9850; Index < 9900; ++Index)
	{
		FACPChatMessage Message = MakeMessage(FString::Printf(TEXT("Message %d"), Index));
		Document.UpdateMessage(Message, 1);
		CurrentWindow.Add(Message.MessageId);
		Prepended.Append(Document.GetMessageBlocks(Message.MessageId));
	}
	Prepended.Append(Rows);
	const auto Restored = ResolveTranscriptAnchor(Prepended, Anchor);
	TestTrue(TEXT("Prepending preserves item identity and intra-row scroll fraction"), Restored.IsSet() && FMath::IsNearlyEqual(Restored.GetValue(), 75.375));
	Document.RetainMessages(CurrentWindow);
	TestEqual(TEXT("Only explicitly retained windows remain"), Document.GetStats().RetainedMessages, 150);
	CurrentWindow.Reset();
	CurrentWindow.Add(Prepended[0]->Id.MessageId);
	Rows.Reset();
	Prepended.Reset();
	Document.RetainMessages(CurrentWindow);
	TestEqual(TEXT("Evicting prior windows releases source models"), Document.GetStats().RetainedMessages, 1);
	TestEqual(TEXT("Missing anchor never jumps to a different message"), ResolveTranscriptAnchor(Rows, Anchor).IsSet(), false);
	UE_LOG(LogTemp, Display, TEXT("NativeChatDocumentPerf: 10000 total records, 150 requested, %llu formatted parts, %llu text materializations, %d retained messages"),
		Document.GetStats().FormattedParts, Document.GetStats().TextMaterializations, Document.GetStats().RetainedMessages);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentToolTest, "NeoStack.NativeChat.Document.ToolsAndPathologicalUnicode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentToolTest::RunTest(const FString&)
{
	FTranscriptDocument Document;
	FACPChatMessage Message = MakeMessage(TEXT("\t Keep exact whitespace \r\n"));
	FACPContentBlock Tool;
	Tool.Type = EACPContentBlockType::ToolResult;
	Tool.bToolSuccess = false;
	Tool.ToolResultContent = FString::ChrN(100000, TEXT('z'));
	FACPToolResultImage Image;
	Image.Base64Data = TEXT("PRIVATE_IMAGE_BYTES_MUST_NOT_FORMAT");
	Tool.ToolResultImages.Add(Image);
	Message.ContentBlocks.Add(Tool);
	Document.UpdateMessage(Message, 1);
	const FString Copy = Document.CopyMessageText(Message.MessageId);
	TestTrue(TEXT("Copy retains the entire long tool result"), Copy.Contains(Tool.ToolResultContent));
	TestTrue(TEXT("Tool failure state remains explicit"), Copy.Contains(TEXT("Tool failed")));
	TestTrue(TEXT("Nontext images are disclosed with their explicit preview action"), Copy.Contains(TEXT("Tool-result images: use the Images menu")));
	TestFalse(TEXT("Image payload never enters presentation"), Copy.Contains(Image.Base64Data));
	TestEqual(TEXT("Block source matches full copy"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Copy);
	const auto First = Document.GetMessageBlocks(Message.MessageId)[0];
	const uint64 FirstRevision = First->TextRevision;
	Message.ContentBlocks[1].bToolSuccess = true;
	Document.UpdateMessage(Message, 2);
	TestEqual(TEXT("Changing a tool never rewrites a completed text part"), First->TextRevision, FirstRevision);

	// An unbounded combining sequence is one grapheme. Bound the rendering
	// work at scalar boundaries and preserve every source code unit for copying.
	FACPChatMessage Pathological = MakeMessage(TEXT("e") + FString::ChrN(12000, TCHAR(0x0301)));
	Document.UpdateMessage(Pathological, 1);
	bool bReportedSplit = false;
	for (const auto& Block : Document.GetMessageBlocks(Pathological.MessageId))
	{
		TestTrue(TEXT("Even a pathological grapheme has bounded layout size"), Block->NumCharacters() <= TranscriptBlockCharacters);
		bReportedSplit |= Block->bGraphemeSplit;
	}
	TestTrue(TEXT("Exceptional grapheme split is represented explicitly"), bReportedSplit);
	TestEqual(TEXT("Exceptional input is never truncated"), JoinBlocks(Document.GetMessageBlocks(Pathological.MessageId)), Pathological.ContentBlocks[0].Text);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentHugeAppendTest, "NeoStack.NativeChat.Document.HugeAppendWork",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentHugeAppendTest::RunTest(const FString&)
{
	// 8 MiB of UTF-16 source in one part. Message-count/FText limits alone do
	// not catch prefix block copies or metadata walks on every tiny append.
	constexpr int32 SourceCharacters = 4 * 1024 * 1024;
	constexpr int32 AppendCount = 256;
	const FString Chunk = TEXT(" small live delta");
	FACPChatMessage Message = MakeMessage(FString::ChrN(SourceCharacters, TEXT('x')), true);
	FTranscriptDocument Document;
	const double InitialStart = FPlatformTime::Seconds();
	const auto InitialUpdate = Document.UpdateMessage(Message, 1);
	const double InitialMs = (FPlatformTime::Seconds() - InitialStart) * 1000;
	const auto& InitialBlocks = Document.GetMessageBlocks(Message.MessageId);
	if (!TestTrue(TEXT("Huge single message actually prepares over a thousand bounded rows"), InitialBlocks.Num() > 1000)) return false;
	const auto First = InitialBlocks[0];
	const auto Middle = InitialBlocks[InitialBlocks.Num() / 2];
	const uint64 FirstRevision = First->TextRevision;
	const uint64 MiddleRevision = Middle->TextRevision;
	const FText FirstText = First->GetText();
	TestEqual(TEXT("Initial changed segments are unique"), InitialUpdate.ChangedBlocks.Num(), InitialBlocks.Num());
	uint64 MaxSegmented = 0, MaxPrepared = 0, MaxFlattened = 0, MaxMetadata = 0;
	bool bComparisonAccounted = true;
	const double AppendStart = FPlatformTime::Seconds();
	for (int32 Index = 0; Index < AppendCount; ++Index)
	{
		const auto Before = Document.GetStats();
		const int32 PreviousCharacters = Message.ContentBlocks[0].Text.Len();
		Message.ContentBlocks[0].Text += Chunk;
		Document.UpdateMessage(Message, static_cast<uint64>(Index) + 2);
		const auto After = Document.GetStats();
		MaxSegmented = FMath::Max(MaxSegmented, After.SegmentedCharacters - Before.SegmentedCharacters);
		MaxPrepared = FMath::Max(MaxPrepared, After.PreparedBlocks - Before.PreparedBlocks);
		MaxFlattened = FMath::Max(MaxFlattened, After.FlattenedBlockReferences - Before.FlattenedBlockReferences);
		MaxMetadata = FMath::Max(MaxMetadata, After.MetadataBlockVisits - Before.MetadataBlockVisits);
		bComparisonAccounted &= After.SourceComparisonCharacters - Before.SourceComparisonCharacters == static_cast<uint64>(PreviousCharacters);
	}
	const double AppendMs = (FPlatformTime::Seconds() - AppendStart) * 1000;
	TestTrue(TEXT("Only unfinished tail plus delta passes through Unicode segmentation"), MaxSegmented <= static_cast<uint64>(TranscriptBlockCharacters + Chunk.Len()));
	TestTrue(TEXT("Tiny append prepares at most two segments"), MaxPrepared <= 2);
	TestTrue(TEXT("Tiny append never copies the flattened completed prefix"), MaxFlattened <= 2);
	TestTrue(TEXT("Tiny append touches only changed rows, first row and old/new tail metadata"), MaxMetadata <= 4);
	TestTrue(TEXT("Snapshot prefix verification remains visible in the work counters"), bComparisonAccounted);
	TestEqual(TEXT("Completed first row revision remains unchanged"), First->TextRevision, FirstRevision);
	TestEqual(TEXT("Completed middle row revision remains unchanged"), Middle->TextRevision, MiddleRevision);
	TestTrue(TEXT("Completed visible FText retains identity"), First->GetText().IdenticalTo(FirstText));
	TestEqual(TEXT("Huge streamed message remains exact in full copy"), Document.CopyMessageText(Message.MessageId), Message.ContentBlocks[0].Text);
	TestEqual(TEXT("Huge streamed display segments join without loss"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Message.ContentBlocks[0].Text);
	const auto Final = Document.GetStats();
	TestEqual(TEXT("Offscreen huge source never materializes extra FText"), Final.TextMaterializations, uint64(1));
	UE_LOG(LogTemp, Display, TEXT("NativeChatHugeAppendBenchmark: source_characters=%d appends=%d initial_ms=%.3f append_total_ms=%.3f max_segmented=%llu max_prepared_blocks=%llu max_flattened_refs=%llu max_metadata_visits=%llu compared_source_characters=%llu"),
		SourceCharacters, AppendCount, InitialMs, AppendMs, MaxSegmented, MaxPrepared, MaxFlattened, MaxMetadata, Final.SourceComparisonCharacters);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentCorrectionsTest, "NeoStack.NativeChat.Document.StructuralCorrections",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentCorrectionsTest::RunTest(const FString&)
{
	FTranscriptDocument Document;
	FACPChatMessage Message = MakeMessage(FString::ChrN(4000, TEXT('a')), true);
	FACPContentBlock Thought; Thought.Type = EACPContentBlockType::Thought; Thought.Text = FString::ChrN(5000, TEXT('b'));
	FACPContentBlock Tool; Tool.Type = EACPContentBlockType::ToolResult; Tool.ToolResultContent = FString::ChrN(5000, TEXT('c'));
	Message.ContentBlocks.Add(Thought); Message.ContentBlocks.Add(Tool);
	Document.UpdateMessage(Message, 1);
	const auto Prefix = Document.GetMessageBlocks(Message.MessageId)[0];
	Message.ContentBlocks[2].ToolResultContent += FString::ChrN(5000, TEXT('d'));
	Document.UpdateMessage(Message, 2);
	TestTrue(TEXT("Appending the final part preserves earlier part objects"), Prefix == Document.GetMessageBlocks(Message.MessageId)[0]);
	FString Expected = Message.ContentBlocks[0].Text + TEXT("\n\nThinking\n") + Thought.Text + TEXT("\n\nTool result\n") + Message.ContentBlocks[2].ToolResultContent;
	TestEqual(TEXT("Flattened multipart append remains in source order"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Expected);

	// A longer snapshot is not necessarily an append. Alter its first byte.
	Message.ContentBlocks[0].Text = TEXT("replacement ") + Message.ContentBlocks[0].Text;
	Document.UpdateMessage(Message, 3);
	Expected = Message.ContentBlocks[0].Text + TEXT("\n\nThinking\n") + Thought.Text + TEXT("\n\nTool result\n") + Message.ContentBlocks[2].ToolResultContent;
	TestEqual(TEXT("Longer prefix correction replaces content and repositions subsequent parts"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Expected);
	Message.ContentBlocks.RemoveAt(1);
	Document.UpdateMessage(Message, 4);
	Expected = Message.ContentBlocks[0].Text + TEXT("\n\nTool result\n") + Message.ContentBlocks[1].ToolResultContent;
	TestEqual(TEXT("Removing a middle part leaves no stale flattened rows"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Expected);
	Message.ContentBlocks.SetNum(1);
	Document.UpdateMessage(Message, 5);
	TestEqual(TEXT("Removing a trailing part releases its complete flattened suffix"), JoinBlocks(Document.GetMessageBlocks(Message.MessageId)), Message.ContentBlocks[0].Text);
	Message.Role = EACPMessageRole::User;
	Message.bIsStreaming = false;
	Document.UpdateMessage(Message, 6);
	const auto& Blocks = Document.GetMessageBlocks(Message.MessageId);
	for (int32 Index = 0; Index < Blocks.Num(); ++Index)
	{
		TestTrue(TEXT("Role correction updates every retained row"), Blocks[Index]->Role == EACPMessageRole::User);
		TestFalse(TEXT("Finalization clears streaming from every retained row"), Blocks[Index]->bStreaming);
		TestEqual(TEXT("Exactly the first row owns the message heading"), Blocks[Index]->bFirstInMessage, Index == 0);
	}

	FACPChatMessage Compound = MakeMessage(FString::ChrN(3000, TEXT('a')), true);
	FACPContentBlock OriginalLast;
	// The two-character inter-part prefix makes this an exact full segment.
	OriginalLast.Text = FString::ChrN(TranscriptBlockCharacters - 2, TEXT('z'));
	Compound.ContentBlocks.Add(OriginalLast);
	Document.UpdateMessage(Compound, 1);
	const auto FormerTail = Document.GetMessageBlocks(Compound.MessageId).Last();
	TestTrue(TEXT("Compound fixture begins with one streaming tail"), FormerTail->bStreaming);
	Compound.ContentBlocks[0].Text += FString::ChrN(5000, TEXT('a'));
	Compound.ContentBlocks[1].Text += TEXT(" appended to the old final part");
	FACPContentBlock NewLast; NewLast.Text = TEXT("A new final part in the same coalesced update");
	Compound.ContentBlocks.Add(NewLast);
	Document.UpdateMessage(Compound, 2);
	TestTrue(TEXT("Former full tail is retained even when its flattened position moves"), Document.GetParts(Compound.MessageId)[1].Blocks[0] == FormerTail);
	TestFalse(TEXT("Moved former tail no longer claims to stream"), FormerTail->bStreaming);
	int32 StreamingRows = 0;
	for (const auto& Block : Document.GetMessageBlocks(Compound.MessageId)) StreamingRows += Block->bStreaming ? 1 : 0;
	TestEqual(TEXT("Compound update leaves exactly one current streaming row"), StreamingRows, 1);
	TestTrue(TEXT("Only the new final row streams"), Document.GetMessageBlocks(Compound.MessageId).Last()->bStreaming);
	TestEqual(TEXT("Compound update preserves every part in display order"), JoinBlocks(Document.GetMessageBlocks(Compound.MessageId)),
		Compound.ContentBlocks[0].Text + TEXT("\n\n") + Compound.ContentBlocks[1].Text + TEXT("\n\n") + NewLast.Text);
	Compound.bIsStreaming = false;
	Document.UpdateMessage(Compound, 3);
	StreamingRows = 0;
	for (const auto& Block : Document.GetMessageBlocks(Compound.MessageId)) StreamingRows += Block->bStreaming ? 1 : 0;
	TestEqual(TEXT("Finalization leaves no stale streaming row after a compound update"), StreamingRows, 0);

	FACPChatMessage Code = MakeMessage(TEXT("```cpp\n") + FString::ChrN(TranscriptBlockCharacters * 3, TEXT('x')), true);
	Document.UpdateMessage(Code, 1);
	const auto Continuation = Document.GetMessageBlocks(Code.MessageId)[1];
	const uint64 ContinuationRevision = Continuation->TextRevision;
	const FText ContinuationText = Continuation->GetText();
	Code.ContentBlocks[0].Text = TEXT("```txt\n") + FString::ChrN(TranscriptBlockCharacters * 3, TEXT('x'));
	Document.UpdateMessage(Code, 2);
	TestTrue(TEXT("Fence correction retains stable continuation block identity"), Document.GetMessageBlocks(Code.MessageId)[1] == Continuation);
	TestEqual(TEXT("Fence language reaches unchanged continuation text"), Continuation->CodeLanguage, FString(TEXT("txt")));
	TestTrue(TEXT("Changed code context invalidates Markdown projection revision"), Continuation->TextRevision > ContinuationRevision);
	TestTrue(TEXT("Unchanged continuation content retains its FText identity"), Continuation->GetText().IdenticalTo(ContinuationText));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDocumentBenchmark, "NeoStack.NativeChat.Document.MaterializationBenchmark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDocumentBenchmark::RunTest(const FString&)
{
	constexpr int32 TotalMessages = 10000;
	constexpr int32 WindowMessages = 100;
	constexpr int32 VisibleBlocks = 6;
	TArray<FACPChatMessage> Fixture;
	Fixture.Reserve(TotalMessages);
	const FString ShortText = TEXT("Review the selected actor and preserve its existing components.\n\n") + FString::ChrN(400, TEXT('s'));
	FString LongProse;
	for (int32 Line = 0; Line < 1500; ++Line)
		LongProse += TEXT("Paragraph with Unicode e\u0301 \U0001F600 and a concrete implementation detail.\n");
	for (int32 Index = 0; Index < TotalMessages; ++Index)
	{
		FACPChatMessage Message = MakeMessage(Index % 499 == 0 ? LongProse : ShortText);
		Message.Role = Index % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
		if (Index % 331 == 0)
		{
			FACPContentBlock Tool;
			Tool.Type = EACPContentBlockType::ToolResult;
			Tool.ToolResultContent = TEXT("{\"asset\":\"/Game/Test\",\"details\":\"") + FString::ChrN(96000, TEXT('t')) + TEXT("\"}");
			Message.ContentBlocks.Add(MoveTemp(Tool));
		}
		Fixture.Add(MoveTemp(Message));
	}
	// Warm process-global Unicode initialization independently of the measured
	// runs. The benchmark covers model/FText work, not cold ICU startup or Slate.
	FTranscriptDocument Warmup;
	Warmup.UpdateMessage(Fixture[0], 1);
	Warmup.GetMessageBlocks(Fixture[0].MessageId)[0]->GetText();
	BaselineFormatMessage(Fixture[0]);

	double BaselineSeconds = 0;
	double WindowSeconds = 0;
	uint64 BaselineFormatted = 0;
	FTranscriptDocumentStats FinalStats;
	for (int32 Run = 0; Run < 3; ++Run)
	{
		TArray<FText> BaselineTexts;
		BaselineTexts.Reserve(TotalMessages);
		double Started = FPlatformTime::Seconds();
		for (const auto& Message : Fixture)
		{
			BaselineTexts.Add(FText::FromString(BaselineFormatMessage(Message)));
			++BaselineFormatted;
		}
		BaselineSeconds += FPlatformTime::Seconds() - Started;
		TestEqual(TEXT("Baseline reference actually formats every historical message"), BaselineTexts.Num(), TotalMessages);

		FTranscriptDocument Document;
		TArray<FTranscriptBlockPtr> Rows;
		Started = FPlatformTime::Seconds();
		for (int32 Index = TotalMessages - WindowMessages; Index < TotalMessages; ++Index)
		{
			Document.UpdateMessage(Fixture[Index], 1);
			Rows.Append(Document.GetMessageBlocks(Fixture[Index].MessageId));
		}
		for (int32 Index = FMath::Max(0, Rows.Num() - VisibleBlocks); Index < Rows.Num(); ++Index) Rows[Index]->GetText();
		WindowSeconds += FPlatformTime::Seconds() - Started;
		FinalStats = Document.GetStats();
		TestEqual(TEXT("Document consumes exactly the requested tail window"), FinalStats.RetainedMessages, WindowMessages);
		TestEqual(TEXT("FText is materialized only for visible blocks"), FinalStats.TextMaterializations, uint64(VisibleBlocks));
		TestTrue(TEXT("Visible layout work stays bounded with long tools/prose in history"), FinalStats.MaterializedCharacters <= uint64(VisibleBlocks * TranscriptBlockCharacters));
		TestEqual(TEXT("Tail copy preserves its source exactly"), Document.CopyMessageText(Fixture.Last().MessageId), Fixture.Last().ContentBlocks[0].Text);
	}
	// Timing is reported, not asserted: machine load must not make a correctness
	// test flaky. Compare repeated runs on the same editor/build/configuration.
	UE_LOG(LogTemp, Display, TEXT("NativeChatDocumentBenchmark: comparison=eager_whole_history_vs_lazy_visible_window runs=3 total_messages=%d requested_messages=%d visible_blocks=%d baseline_whole_history_ftext_mean_ms=%.3f document_visible_window_ftext_mean_ms=%.3f baseline_formatted_per_run=%llu document_formatted_parts=%llu document_materialized_texts=%llu retained_source_characters=%lld"),
		TotalMessages, WindowMessages, VisibleBlocks, BaselineSeconds * 1000 / 3, WindowSeconds * 1000 / 3,
		BaselineFormatted / 3, FinalStats.FormattedParts, FinalStats.TextMaterializations, FinalStats.RetainedSourceCharacters);
	return true;
}
}
#endif
