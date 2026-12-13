// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatPromptRecall.h"
#include "NativeChat/NativeChatPreparation.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptRecallBoundsTest, "NeoStack.NativeChat.Composer.PromptRecallBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptRecallBoundsTest::RunTest(const FString&)
{
	FNativePromptRecallSeed Seed;
	TArray<FGuid> Ids;
	for (int32 Index = 0; Index < 40; ++Index)
	{
		Ids.Add(FGuid::NewGuid());
		Seed.Add(Ids.Last(), FString::ChrN(NativePromptRecallCharacters, TCHAR('a' + Index % 26)));
	}
	TestEqual(TEXT("Newest 32 entries retained"), Seed.Entries.Num(), 32);
	TestEqual(TEXT("Retained text exactly meets total ceiling"), Seed.Characters, NativePromptRecallTotalCharacters);
	TestEqual(TEXT("Omitted older turns reported"), Seed.OmittedOlder, 8);
	TestTrue(TEXT("Oldest retained identity preserves order"), Seed.Entries[0].MessageId == Ids[8]);
	TestFalse(TEXT("Oversized text is excluded rather than truncated"), Seed.Add(FGuid::NewGuid(), FString::ChrN(16385, TEXT('x'))));
	TestEqual(TEXT("Oversize count is inspectable"), Seed.SkippedOversized, 1);
	TestFalse(TEXT("Whitespace-only prompt excluded"), Seed.Add(FGuid::NewGuid(), TEXT(" \r\n\t")));
	FString EmbeddedNull(TEXT("ab")); EmbeddedNull[0] = 0;
	TestFalse(TEXT("Embedded null cannot become a partially sent prompt"), Seed.Add(FGuid::NewGuid(), EmbeddedNull));
	TestEqual(TEXT("Unsafe text is reported separately"), Seed.SkippedUnsupported, 1);
	Seed = {};
	const FGuid A = FGuid::NewGuid(), B = FGuid::NewGuid();
	const FString Exact(TEXT("  Keep Case\r\nAnd trailing whitespace \t"));
	Seed.Add(A, Exact); Seed.Add(B, Exact);
	TestEqual(TEXT("Identical text from distinct turns stays distinct"), Seed.Entries.Num(), 2);
	TestTrue(TEXT("Text is not trimmed or normalized"), Seed.Entries[0].Text.Equals(Exact, ESearchCase::CaseSensitive));
	Seed.Add(A, TEXT("updated"));
	TestTrue(TEXT("Updated identity is not duplicated"), Seed.Entries.Num() == 2 && Seed.Entries.Last().MessageId == A);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptRecallStateTest, "NeoStack.NativeChat.Composer.PromptRecallState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptRecallStateTest::RunTest(const FString&)
{
	FNativePromptRecall State;
	State.Reset(TEXT("chat"), 7);
	FNativePromptRecallSeed Seed;
	const FGuid Old = FGuid::NewGuid(), New = FGuid::NewGuid();
	Seed.Add(Old, TEXT("older")); Seed.Add(New, TEXT("newer\nsecond line"));
	TestTrue(TEXT("Current seed accepted"), State.ReplaceSeed(TEXT("chat"), 7, MoveTemp(Seed)));
	FString Visible(TEXT("  original unsent\nsecond line \t")), Out;
	const FString Original = Visible;
	FNativePromptRecallCaret Cursor{1, 4}, Next;
	TestFalse(TEXT("Down outside recall is ordinary caret navigation"), State.Navigate(ENativePromptRecallDirection::Newer, Visible, Cursor, Out, Next));
	TestTrue(TEXT("Up recalls newest"), State.Navigate(ENativePromptRecallDirection::Older, Visible, Cursor, Out, Next));
	TestTrue(TEXT("Selected identity is newest actual message"), State.SelectedMessageId() == New);
	Visible = TEXT("edited recalled text");
	TestTrue(TEXT("Editing does not destroy original parked text"), State.PersistedText(Visible).Equals(Original, ESearchCase::CaseSensitive));
	const uint64 Before = State.Revision();
	FNativePromptRecallSeed Replacement; Replacement.Add(FGuid::NewGuid(), TEXT("background update"));
	TestFalse(TEXT("Background preparation cannot renumber an active recall walk"), State.ReplaceSeed(TEXT("chat"), 7, MoveTemp(Replacement)));
	TestTrue(TEXT("Refused update leaves identity and revision stable"), State.SelectedMessageId() == New && State.Revision() == Before);
	TestTrue(TEXT("Older moves to preceding identity"), State.Navigate(ENativePromptRecallDirection::Older, Visible, {}, Out, Next));
	TestTrue(TEXT("Oldest identity retained"), State.SelectedMessageId() == Old);
	TestFalse(TEXT("Oldest edge does not wrap"), State.Navigate(ENativePromptRecallDirection::Older, Out, {}, Visible, Next));
	TestTrue(TEXT("Newer returns to last prompt"), State.Navigate(ENativePromptRecallDirection::Newer, Out, {}, Visible, Next));
	TestTrue(TEXT("Past newest restores original"), State.Navigate(ENativePromptRecallDirection::Newer, Visible, {}, Out, Next));
	TestTrue(TEXT("Draft and caret restored exactly"), Out.Equals(Original, ESearchCase::CaseSensitive) && Next.Line == 1 && Next.Offset == 4);
	TestFalse(TEXT("Recall exits after restoration"), State.HasParkedDraft());
	State.Navigate(ENativePromptRecallDirection::Older, Original, Cursor, Out, Next);
	const FGuid BeforeResume = State.SelectedMessageId();
	TestFalse(TEXT("Resume cannot carry recall into another chat"), State.RebindAfterResume(TEXT("other"), 7, 8));
	TestFalse(TEXT("Resume cannot reuse a stale prior generation"), State.RebindAfterResume(TEXT("chat"), 6, 8));
	TestFalse(TEXT("Resume cannot rewind the owner generation"), State.RebindAfterResume(TEXT("chat"), 7, 6));
	// Failed Resume does not invoke rebind; validate the retained state first.
	TestTrue(TEXT("Failed or refused resume keeps recoverable draft and selected identity"),
		State.HasParkedDraft() && State.SelectedMessageId() == BeforeResume && State.PersistedText(Out).Equals(Original, ESearchCase::CaseSensitive));
	TestTrue(TEXT("Accepted same-chat resume can advance ownership"), State.RebindAfterResume(TEXT("chat"), 7, 8));
	TestTrue(TEXT("Resume carries exact parked draft without reseeding navigation"),
		State.SelectedMessageId() == BeforeResume && State.Revision() == Before);
	State.Restore(Out, Next);
	TestTrue(TEXT("Escape after resume can restore original text and caret"),
		Out.Equals(Original, ESearchCase::CaseSensitive) && Next.Line == Cursor.Line && Next.Offset == Cursor.Offset);
	TestFalse(TEXT("A late acknowledgement cannot rebind the old generation again"), State.RebindAfterResume(TEXT("chat"), 7, 9));
	const FString LargeDraft = FString::ChrN(65536, TEXT('d'));
	State.Navigate(ENativePromptRecallDirection::Older, LargeDraft, {0, 65536}, Out, Next);
	State.Restore(Out, Next);
	TestTrue(TEXT("Recall history limit never truncates the user's original large draft"),
		Out.Equals(LargeDraft, ESearchCase::CaseSensitive) && Next.Offset == 65536);
	State.Navigate(ENativePromptRecallDirection::Older, Original, Cursor, Out, Next);
	// A rejected send performs no state mutation; the original stays available.
	TestTrue(TEXT("Rejected-send caller retains parked draft"), State.HasParkedDraft());
	State.RecordAccepted(TEXT("edited and accepted"));
	TestFalse(TEXT("Only accepted send commits parked draft"), State.HasParkedDraft());
	TestTrue(TEXT("Accepted prompt becomes newest recall"), State.Navigate(ENativePromptRecallDirection::Older, TEXT("next draft"), {}, Out, Next)
		&& Out.Equals(TEXT("edited and accepted"), ESearchCase::CaseSensitive));
	State.Restore(Out, Next);
	State.Reset(TEXT("chat"), 8);
	TestFalse(TEXT("Same ID with stale generation cannot seed"), State.ReplaceSeed(TEXT("chat"), 7, MoveTemp(Replacement)));
	TestFalse(TEXT("Other session cannot seed"), State.ReplaceSeed(TEXT("other"), 8, MoveTemp(Replacement)));
	TestEqual(TEXT("Reset releases old cache"), State.RetainedCharacters(), 0);
	FNativePromptRecallSeed Invalid;
	Invalid.Entries.Add({FGuid::NewGuid(), TEXT("text")});
	TestFalse(TEXT("Malformed aggregate cannot bypass retained-byte accounting"), State.ReplaceSeed(TEXT("chat"), 8, MoveTemp(Invalid)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePromptRecallPreparationTest, "NeoStack.NativeChat.Composer.PromptRecallPreparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativePromptRecallPreparationTest::RunTest(const FString&)
{
	FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Start isolated transcript worker"), Jobs.Start(1, 2))) return false;
	ON_SCOPE_EXIT { Jobs.Shutdown(); };
	FBackgroundJobScope Scope;
	auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope, [](const FBackgroundJobCancellation& Cancellation)
	{
		TArray<FTranscriptSourceMessage> Sources;
		for (int32 Index = 0; Index < 40; ++Index)
		{
			FTranscriptSourceMessage Source;
			Source.Message.Role = EACPMessageRole::User;
			Source.Message.bStandaloneTextPrompt = Index != 36;
			FACPContentBlock Block; Block.Type = EACPContentBlockType::Text;
			Block.Text = FString::Printf(TEXT("  exact user %d \n"), Index);
			if (Index == 32) Source.Message.Role = EACPMessageRole::Assistant;
			if (Index == 33) Block.Text = FString::ChrN(16385, TEXT('x'));
			if (Index == 34) Source.Message.bIsStreaming = true;
			if (Index == 37) Source.Message.Contexts.AddDefaulted();
			if (Index == 38) Source.Message.ProviderText = TEXT("hidden provider context" );
			if (Index == 39) Block.Type = EACPContentBlockType::Image;
			Source.Message.ContentBlocks.Add(Block);
			if (Index == 35) Source.Message.ContentBlocks.Add(Block);
			Sources.Add(MoveTemp(Source));
		}
		return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation);
	});
	if (!TestTrue(TEXT("Actual owned preparation finishes"), Future.WaitFor(FTimespan::FromSeconds(5)))) return false;
	auto Result = Future.Consume();
	if (!TestTrue(TEXT("Worker result available"), Result.IsSet() && !Result->bCancelled)) return false;
	TestEqual(TEXT("Existing worker visits recorded without a second GT scan"), Result->PromptRecall.VisitedMessages, 40);
	TestEqual(TEXT("Only eligible completed user text is retained"), Result->PromptRecall.Entries.Num(), 32);
	TestEqual(TEXT("Oversize worker text is reported"), Result->PromptRecall.SkippedOversized, 1);
	TestEqual(TEXT("Multipart, unknown legacy, contexts, provider text and media prompts are excluded"), Result->PromptRecall.SkippedUnsupported, 5);
	TestTrue(TEXT("Recall is exact display text without hidden context or prefix"),
		Result->PromptRecall.Entries[0].Text.Equals(TEXT("  exact user 0 \n"), ESearchCase::CaseSensitive));
	auto DisplayFuture = Jobs.Submit<FPreparedTranscriptWindow>(Scope, [](const FBackgroundJobCancellation& Cancellation)
	{
		FACPTranscriptDisplayMessage Source;
		Source.MessageId = FGuid::NewGuid();
		Source.Role = EACPMessageRole::User;
		Source.bStandaloneTextPrompt = true;
		FACPTranscriptDisplayPart Part;
		Part.Source = TEXT(" DTO display\r\nexact ");
		Source.ContentBlocks.Add(MoveTemp(Part));
		TArray<FACPTranscriptDisplayMessage> Sources;
		Sources.Add(MoveTemp(Source));
		return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation);
	});
	if (!TestTrue(TEXT("Sliced display DTO preparation finishes"), DisplayFuture.WaitFor(FTimespan::FromSeconds(5)))) return false;
	auto Display = DisplayFuture.Consume();
	TestTrue(TEXT("Live sliced DTO path also seeds exact owned text"), Display.IsSet() && Display->PromptRecall.Entries.Num() == 1
		&& Display->PromptRecall.Entries[0].Text.Equals(TEXT(" DTO display\r\nexact "), ESearchCase::CaseSensitive));
	return true;
}
}
#endif
