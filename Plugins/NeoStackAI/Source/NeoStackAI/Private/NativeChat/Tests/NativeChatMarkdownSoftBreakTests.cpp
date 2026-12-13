// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatMarkdown.h"
#include "NativeChat/NativeChatPreparation.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SBox.h"

namespace
{
FString Display(const FString& Source, bool Code = false)
{
	using namespace NeoStackNativeChat;
	const auto Owner = SNew(SBox);
	const auto Layout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
	FNativeMarkdownMarshaller Marshaller(Code); Marshaller.SetText(Source, *Layout);
	FString Text; Layout->GetAsText(Text); return Text.Replace(TEXT("\r\n"), TEXT("\n"));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMarkdownSoftBreakTest,
	"NeoStack.NativeChat.Presentation.MarkdownSoftBreaks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMarkdownSoftBreakTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const auto Owner = SNew(SBox);
	auto Check = [&](const TCHAR* Name, const FString& Source, const FString& Expected)
	{
		const auto Layout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
		FNativeMarkdownMarshaller Marshaller(false); Marshaller.SetText(Source, *Layout);
		FString Actual, Original; Layout->GetAsText(Actual); Marshaller.GetText(Original, *Layout);
		TestEqual(Name, Actual.Replace(TEXT("\r\n"), TEXT("\n")), Expected);
		TestEqual(TEXT("Marshaller retains the exact original copy/update source"), Original, Source);
	};
	Check(TEXT("A soft LF is one prose space"), TEXT("alpha\nbeta"), TEXT("alpha beta"));
	Check(TEXT("CRLF and one-to-three leading spaces are soft prose breaks"), TEXT("alpha \r\n   beta\r\ngamma"), TEXT("alpha beta gamma"));
	Check(TEXT("Two trailing spaces request a hard break"), TEXT("alpha  \nbeta\ngamma"), TEXT("alpha\nbeta gamma"));
	Check(TEXT("An unescaped trailing backslash requests a hard break"), TEXT("alpha\\\nbeta\ngamma"), TEXT("alpha\nbeta gamma"));
	Check(TEXT("An escaped backslash stays literal before a soft break"), TEXT("alpha\\\\\nbeta"), TEXT("alpha\\ beta"));
	Check(TEXT("A terminal backslash without a newline stays literal"), TEXT("alpha\\"), TEXT("alpha\\"));
	Check(TEXT("A terminal backslash before a final newline stays literal"), TEXT("alpha\\\n"), TEXT("alpha\\\n"));
	Check(TEXT("A paragraph-final backslash stays literal"), TEXT("alpha\\\n\nbeta"), TEXT("alpha\\\n\nbeta"));
	Check(TEXT("A backslash before a heading stays literal"), TEXT("alpha\\\n# Heading"), TEXT("alpha\\\nHeading"));
	Check(TEXT("Blank lines retain paragraph separation"), TEXT("one\nline\n\nnext\nline"), TEXT("one line\n\nnext line"));
	Check(TEXT("Non-breaking Unicode spaces are preserved as visible content"), TEXT("\u00a0alpha\nbeta\u00a0"), TEXT("\u00a0alpha beta\u00a0"));
	Check(TEXT("Bare brackets are visible text, including the matched corpus labels"), TEXT(" [01] café e\u0301 中 Ω\n [02] café e\u0301 中 Ω"), TEXT("[01] café e\u0301 中 Ω [02] café e\u0301 中 Ω"));
	Check(TEXT("Emphasis and code spans can cross a soft prose break"), TEXT("**one\ntwo** and `three\nfour`"), TEXT("one two and three four"));
	Check(TEXT("A backslash before a code-span newline remains code content"), TEXT("`code\\\nspan`"), TEXT("code\\ span"));
	Check(TEXT("Code-span spaces are not hard-break markers"), TEXT("`code  \nspan`"), TEXT("code   span"));
	Check(TEXT("A heading cannot close an inline span from the preceding paragraph"), TEXT("`open\n# Heading`"), TEXT("`open\nHeading`"));
	Check(TEXT("A blank line ends inline-code matching"), TEXT("`open\n\nclose`"), TEXT("`open\n\nclose`"));
	Check(TEXT("A list item cannot close an earlier paragraph span"), TEXT("`open\n- item`"), TEXT("`open\n•  item`"));
	Check(TEXT("A quote cannot close an earlier paragraph span"), TEXT("`open\n> quote`"), TEXT("`open\n│  quote`"));
	Check(TEXT("An indented line cannot close an earlier paragraph span"), TEXT("`open\n    code`"), TEXT("`open\n    code`"));
	Check(TEXT("A table boundary cannot close an earlier paragraph span"), TEXT("`open\n| value` |"), TEXT("`open\n| value` |"));
	Check(TEXT("A heading span cannot continue into the following paragraph"), TEXT("# `Heading\nfollowing`"), TEXT("`Heading\nfollowing`"));
	Check(TEXT("CRLF keeps the same independent block boundary"), TEXT("`open\r\n## Heading`"), TEXT("`open\nHeading`"));
	Check(TEXT("Independent multiline spans stay within each paragraph"), TEXT("`one\ntwo`\n\n`three\nfour`"), TEXT("one two\n\nthree four"));
	Check(TEXT("Heading boundaries do not swallow following prose"), TEXT("# Heading\nfirst\nsecond\n## Next\nthird"), TEXT("Heading\nfirst second\nNext\nthird"));
	Check(TEXT("Existing list and lazy continuation boundaries are retained"), TEXT("- first\n  continuation\n- second\n\nordinary\nprose"), TEXT("•  first\n  continuation\n•  second\n\nordinary prose"));
	Check(TEXT("Ordered list and quoted containers stay separate"), TEXT("1. first\n2. second\n\n> quote\n> continuation"), TEXT("1. first\n2. second\n\n│  quote\n│  continuation"));
	Check(TEXT("Indented content is not flattened"), TEXT("    one\n    two"), TEXT("    one\n    two"));
	Check(TEXT("Literal table/setext boundaries are retained"), TEXT("heading\n===\n\n| a | b |\n| --- | --- |\n| 1 | 2 |"), TEXT("heading\n===\n\n| a | b |\n| --- | --- |\n| 1 | 2 |"));
	const FString Code = TEXT("one  \n  two\\\n[03]\n\nlast");
	TestEqual(TEXT("Code mode preserves whitespace, line breaks and literal markers"), Display(Code, true), Code);
	TestEqual(TEXT("Soft multiline display equals the independent single-line prose form"),
		Display(TEXT("First **line**\nsecond `value`\n[04] last")), Display(TEXT("First **line** second `value` [04] last")));
	const auto HeadingBoundary = PrepareTranscriptMarkdown(TEXT("`open\n# Heading`"), false, {});
	TestEqual(TEXT("The existing preparation path supplies the unsplit heading source"), HeadingBoundary.Num(), 1);
	if (HeadingBoundary.Num() == 1)
		TestEqual(TEXT("Production-prepared prose retains independent paragraph and heading text"), Display(HeadingBoundary[0].Text), FString(TEXT("`open\nHeading`")));
	const auto Prepared = PrepareTranscriptMarkdown(TEXT("before\ncontinues\n\n```cpp\nline one\n  line two\n```\n\n| A | B |\n| --- | --- |\n| one | two |\n\nafter\ncontinues"), false, {});
	TestTrue(TEXT("Preparation preserves prose source instead of normalizing canonical offsets"), Prepared.ContainsByPredicate([](const auto& Row) { return Row.Text == TEXT("before\ncontinues") && Row.bMarkdown && !Row.bCode; }));
	TestTrue(TEXT("Fenced code remains an isolated code row"), Prepared.ContainsByPredicate([](const auto& Row) { return Row.bCode && Row.Text.Contains(TEXT("line one\n  line two")); }));
	TestTrue(TEXT("A rich table remains on the existing table path"), Prepared.ContainsByPredicate([](const auto& Row) { return Row.bTable; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeMarkdownSoftBreakAppendTest,
	"NeoStack.NativeChat.Presentation.MarkdownSoftBreakAppend", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeMarkdownSoftBreakAppendTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.bIsStreaming = true;
	for (int32 Index = 0; Index < 500; ++Index) Part.Text += TEXT("A completed bounded prose segment with stable source.\n");
	Part.Text += TEXT("\nTail starts"); Message.ContentBlocks.Add(Part);
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
	if (!TestTrue(TEXT("The fixture has a completed virtualized prefix"), Rows.Num() > 4)) return false;
	const auto Prefix = Rows[0]; const uint64 PrefixRevision = Prefix->TextRevision;
	const FText PrefixText = Prefix->GetText(); uint64 Revision = 1;
	for (const FString& Chunk : {FString(TEXT("\nnext")), FString(TEXT("  \nhard")), FString(TEXT("\\")), FString(TEXT("\nlast [80]"))})
	{
		const auto BeforeDocument = Document.GetStats(); const auto BeforeView = View.GetStats(); const uint64 BeforeParsed = View.GetParsedCharacters();
		FACPMessageAppend Append; TestTrue(TEXT("Exact source cursor is available"), Document.GetAppendCursor(Message.MessageId, Append.Base));
		Append.Revision = ++Revision; Append.Type = EACPContentBlockType::Text; Append.Text = Chunk;
		Message.ContentBlocks[0].Text += Chunk;
		FTranscriptDocumentUpdate Update; TestTrue(TEXT("The document accepts the exact append"), Document.ApplyAppend(Append, Update));
		bool Changed = false; TestTrue(TEXT("Soft/hard break input keeps the bounded presentation append path"), View.TryApplyAppend(Document, Append, Rows, Changed));
		TestEqual(TEXT("No complete presentation rebuild during append"), View.GetStats().Rebuilds, BeforeView.Rebuilds);
		TestTrue(TEXT("Segmentation visits only the old bounded tail and added input"), Document.GetStats().SegmentedCharacters - BeforeDocument.SegmentedCharacters <= uint64(TranscriptBlockCharacters + Chunk.Len()));
		TestTrue(TEXT("Markdown parsing remains bounded by that same suffix"), View.GetParsedCharacters() - BeforeParsed <= uint64(TranscriptBlockCharacters + Chunk.Len()));
		TestEqual(TEXT("Proven append does not compare the full source"), Document.GetStats().SourceComparisonCharacters, BeforeDocument.SourceComparisonCharacters);
		TestTrue(TEXT("Completed prefix identity, revision and cached FText survive"), Rows[0] == Prefix && Prefix->TextRevision == PrefixRevision && Prefix->GetText().IdenticalTo(PrefixText));
		TestEqual(TEXT("Message copy preserves all original raw newlines and markers"), Document.CopyMessageText(Message.MessageId), Message.ContentBlocks[0].Text);
		FTranscriptDocument OracleDocument; FTranscriptPresentation OracleView; TArray<FTranscriptBlockPtr> OracleRows;
		OracleDocument.UpdateMessage(Message, Revision); OracleView.Rebuild(OracleDocument, {Message.MessageId}, OracleRows);
		TestEqual(TEXT("Fresh preparation and incremental projection agree on row count"), Rows.Num(), OracleRows.Num());
		for (int32 Index = 0; Index < FMath::Min(Rows.Num(), OracleRows.Num()); ++Index)
		{
			TestTrue(TEXT("Every projected row retains the bounded layout quota"), Rows[Index]->NumCharacters() <= TranscriptBlockCharacters);
			TestTrue(TEXT("Cold and append row source identities agree"), Rows[Index]->Id == OracleRows[Index]->Id);
			TestEqual(TEXT("Cold and append display layouts agree"), Display(FTranscriptPresentation::ContentText(*Rows[Index])), Display(FTranscriptPresentation::ContentText(*OracleRows[Index])));
		}
	}
	TestEqual(TEXT("The actual tail uses soft and explicit hard breaks while streaming"), Display(FTranscriptPresentation::ContentText(*Rows.Last())), FString(TEXT("Tail starts next\nhard\nlast [80]")));
	const FTranscriptBlockId TailId = Rows.Last()->Id;
	const FString TailSource = FTranscriptPresentation::ContentText(*Rows.Last());
	Message.bIsStreaming = false; Message.ContentBlocks[0].bIsStreaming = false;
	Document.UpdateMessage(Message, ++Revision); View.Rebuild(Document, {Message.MessageId}, Rows);
	// Finalization adds an action/footer row. Find the same paragraph by its
	// canonical source identity instead of mistaking the final control for text.
	const FTranscriptBlockPtr* FinalTail = Rows.FindByPredicate([&](const FTranscriptBlockPtr& Row)
	{
		return Row->Id == TailId && Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Text;
	});
	if (TestNotNull(TEXT("Finalization retains the exact tail paragraph identity"), FinalTail))
	{
		TestEqual(TEXT("Finalization preserves the exact paragraph source"), FTranscriptPresentation::ContentText(**FinalTail), TailSource);
		TestEqual(TEXT("Finalization preserves the same paragraph layout"), Display(FTranscriptPresentation::ContentText(**FinalTail)), FString(TEXT("Tail starts next\nhard\nlast [80]")));
	}
	TestEqual(TEXT("Finalized message copy still retains the complete original source"), Document.CopyMessageText(Message.MessageId), Message.ContentBlocks[0].Text);
	return true;
}
#endif
