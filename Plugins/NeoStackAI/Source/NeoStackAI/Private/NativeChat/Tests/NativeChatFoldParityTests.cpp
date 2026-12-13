// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatPreparation.h"
#include "NativeChat/NativeChatStaging.h"
#include "NativeChat/NativeChatFold.h"
#include "NativeChat/NativeChatWindowPlan.h"
#include "NativeChat/NativeChatStreamDrip.h"
#include "NativeChat/NativeChatBackgroundJobs.h"

// Fold rules replayed against both native projection paths. Every scenario must
// produce the same rows through the game-thread rebuild and through worker
// preparation plus staging: steps fold under a receipt, a later step demotes
// the message before it, same-verb steps group, older rows are counted not
// dropped, and only a standing answer carries the action footer.
namespace NeoStackNativeChat
{
namespace
{
FACPContentBlock TextPart(const TCHAR* Text, bool bStreaming = false)
{
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = Text; Part.bIsStreaming = bStreaming; return Part;
}
FACPContentBlock ThoughtPart(const TCHAR* Text, bool bStreaming = false)
{
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Thought; Part.Text = Text; Part.bIsStreaming = bStreaming; return Part;
}
FACPContentBlock ToolPart(const TCHAR* Id, const TCHAR* Kind, const TCHAR* Path, const TCHAR* Status = TEXT("completed"))
{
	FACPContentBlock Part; Part.Type = EACPContentBlockType::ToolCall; Part.ToolCallId = Id; Part.ToolName = Kind; Part.ToolCallKind = Kind;
	Part.ToolArguments = FString::Printf(TEXT("{\"file_path\":\"%s\"}"), Path); Part.ToolCallStatus = Status; return Part;
}
FACPContentBlock QuestionPart(const TCHAR* Id, const TCHAR* Status = TEXT("in_progress"))
{
	FACPContentBlock Part; Part.Type = EACPContentBlockType::ToolCall; Part.ToolCallId = Id; Part.ToolName = TEXT("AskUserQuestion"); Part.ToolCallKind = TEXT("other");
	Part.ToolArguments = TEXT("{\"questions\":[]}"); Part.ToolCallStatus = Status; return Part;
}
FACPContentBlock ResultPart(const TCHAR* Id, const TCHAR* Content, const TCHAR* Status = TEXT("completed"), bool bSuccess = true)
{
	FACPContentBlock Part; Part.Type = EACPContentBlockType::ToolResult; Part.ToolCallId = Id; Part.ToolResultContent = Content;
	Part.ToolCallStatus = Status; Part.bToolSuccess = bSuccess; return Part;
}
FACPChatMessage Assistant(std::initializer_list<FACPContentBlock> Parts, bool bStreaming)
{
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = bStreaming;
	for (const auto& Part : Parts) Message.ContentBlocks.Add(Part);
	return Message;
}

FString Describe(const FTranscriptBlockPtr& Row)
{
	FString Out = FString::Printf(TEXT("%d/%d/%d"), Row->Id.PartIndex, Row->Id.SourceOffset, static_cast<int32>(Row->Type));
	if (!Row->Presentation) return Out + TEXT("|") + Row->CopyBlockText();
	const auto& View = *Row->Presentation;
	Out += FString::Printf(TEXT("|kind=%d detail=%d code=%d running=%d expanded=%d steps=%d skipped=%d live=%s title=%s|"),
		static_cast<int32>(View.Kind), View.bDetail, View.bCode, View.bRunning, View.bExpanded, View.StepCount, View.SkippedActivityRows,
		*View.LiveLine.ToString(), *View.Title.ToString());
	for (const auto& Live : View.ActivityRows)
		Out += FString::Printf(TEXT("[%d %s %s %s]"), Live.bMessage, *Live.VerbKey, *Live.Title, *Live.Detail.ToString());
	return Out + TEXT("|") + Row->CopyBlockText();
}

TArray<FString> Signatures(const TArray<FTranscriptBlockPtr>& Rows)
{
	TArray<FString> Out; for (const auto& Row : Rows) Out.Add(Describe(Row)); return Out;
}

struct FProjection
{
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	TArray<FGuid> Ids;
	void Build(const TArray<FACPChatMessage>& Messages, const TArray<FTranscriptBlockId>& Expanded, uint64 Revision = 1)
	{
		for (const auto& Id : Expanded) View.Toggle(Id);
		Ids.Reset();
		for (const auto& Message : Messages) { Document.UpdateMessage(Message, Revision); Ids.Add(Message.MessageId); }
		View.Rebuild(Document, Ids, Rows);
	}
};

TOptional<FPreparedTranscriptWindow> Prepare(FAutomationTestBase& Test, const TArray<FACPChatMessage>& Messages, uint64 Revision = 1)
{
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	if (!Test.TestTrue(TEXT("Isolated preparation worker starts"), Jobs.Start(1, 4))) return {};
	TArray<FTranscriptSourceMessage> Sources;
	for (const auto& Message : Messages) Sources.Add({Message, Revision});
	auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope,
		[Sources = MoveTemp(Sources)](const FBackgroundJobCancellation& Cancellation) mutable
		{ return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation); });
	const bool Ready = Future.WaitFor(FTimespan::FromSeconds(30));
	TOptional<FPreparedTranscriptWindow> Result;
	if (Ready) Result = Future.Consume();
	Jobs.Shutdown();
	Test.TestTrue(TEXT("Preparation completes"), Result.IsSet() && !Result->bCancelled);
	return Result;
}

bool Stage(FAutomationTestBase& Test, const TArray<FACPChatMessage>& Messages, const TArray<FTranscriptBlockId>& Expanded, FProjection& Out, uint64 Revision = 1)
{
	auto Prepared = Prepare(Test, Messages, Revision);
	if (!Prepared.IsSet()) return false;
	for (const auto& Id : Expanded) Out.View.Toggle(Id);
	FTranscriptStaging Staging(MoveTemp(Prepared.GetValue()), Out.View);
	ETranscriptStageResult State = ETranscriptStageResult::Pending;
	for (int32 Slice = 0; State == ETranscriptStageResult::Pending && Slice < 100000; ++Slice) State = Staging.Drain(FTranscriptWorkBudget());
	if (!Test.TestTrue(TEXT("Staging reaches publication"), State == ETranscriptStageResult::Ready)) return false;
	return Test.TestTrue(TEXT("Staging publishes"), Staging.Publish(Out.Document, Out.View, Out.Rows));
}

struct FScenario { FString Name; TArray<FACPChatMessage> Messages; TArray<FTranscriptBlockId> Expanded; };

TArray<FScenario> Scenarios()
{
	TArray<FScenario> Out;
	auto Add = [&](const TCHAR* Name, FACPChatMessage Message, bool bExpand = false)
	{
		FScenario Scenario; Scenario.Name = Name;
		if (bExpand) Scenario.Expanded.Add({Message.MessageId, -1, -1});
		Scenario.Messages.Add(MoveTemp(Message)); Out.Add(MoveTemp(Scenario));
	};
	Add(TEXT("running steps"), Assistant({ThoughtPart(TEXT("**Plan the fix**\nlonger reasoning")), ToolPart(TEXT("a"), TEXT("read"), TEXT("C:/p/a.cpp")), ResultPart(TEXT("a"), TEXT("alpha\nbeta")),
		ToolPart(TEXT("b"), TEXT("read"), TEXT("C:/p/b.cpp"), TEXT("in_progress")), ResultPart(TEXT("b"), TEXT("line one\ncurrent progress"), TEXT("in_progress"))}, true));
	Add(TEXT("running steps, open"), Assistant({ThoughtPart(TEXT("Plan")), ToolPart(TEXT("a"), TEXT("read"), TEXT("C:/p/a.cpp")), ResultPart(TEXT("a"), TEXT("alpha")),
		ToolPart(TEXT("b"), TEXT("read"), TEXT("C:/p/b.cpp"), TEXT("in_progress"))}, true), true);
	Add(TEXT("settled steps with answer"), Assistant({ThoughtPart(TEXT("Plan")), ToolPart(TEXT("a"), TEXT("read"), TEXT("C:/p/a.cpp")), ResultPart(TEXT("a"), TEXT("alpha")),
		TextPart(TEXT("## Result\nDone. **Retry** when ready.\n\n```cpp\nreturn false;\n```"))}, false));
	Add(TEXT("interim then tool, streaming"), Assistant({TextPart(TEXT("Let me check the config.")), ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini"), TEXT("in_progress"))}, true));
	Add(TEXT("interim, tool, answer, streaming"), Assistant({TextPart(TEXT("Let me check the config.")), ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini")), ResultPart(TEXT("t1"), TEXT("ok")), TextPart(TEXT("Found it."), true)}, true));
	Add(TEXT("interim, tool, answer, settled"), Assistant({TextPart(TEXT("Let me check the config.")), ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini")), ResultPart(TEXT("t1"), TEXT("ok")), TextPart(TEXT("Found it."))}, false));
	Add(TEXT("context then waiting question, streaming"), Assistant({TextPart(TEXT("Two things to settle before I start.")), QuestionPart(TEXT("q1"))}, true));
	Add(TEXT("context, answered question, next tool, streaming"), Assistant({TextPart(TEXT("Two things to settle before I start.")), QuestionPart(TEXT("q1"), TEXT("completed")), ResultPart(TEXT("q1"), TEXT("answered")),
		ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini"), TEXT("in_progress"))}, true));
	Add(TEXT("five verbs"), Assistant({ToolPart(TEXT("1"), TEXT("read"), TEXT("C:/p/a.cpp")), ToolPart(TEXT("2"), TEXT("edit"), TEXT("C:/p/a.cpp")), ToolPart(TEXT("3"), TEXT("execute"), TEXT("build")),
		ToolPart(TEXT("4"), TEXT("search"), TEXT("needle")), ThoughtPart(TEXT("Consider the result"), true)}, true));
	Add(TEXT("tool only, settled"), Assistant({ToolPart(TEXT("1"), TEXT("execute"), TEXT("build")), ResultPart(TEXT("1"), TEXT("ok"))}, false));
	Add(TEXT("plain answer, settled"), Assistant({TextPart(TEXT("Just an answer with *emphasis*."))}, false));
	Add(TEXT("plain answer, streaming"), Assistant({TextPart(TEXT("Streaming an answer"), true)}, true));
	Add(TEXT("failed tool, settled"), Assistant({ToolPart(TEXT("1"), TEXT("edit"), TEXT("C:/p/a.cpp"), TEXT("failed")), ResultPart(TEXT("1"), TEXT("mismatch"), TEXT("failed"), false), TextPart(TEXT("The edit failed."))}, false));
	Add(TEXT("orphan result"), Assistant({ResultPart(TEXT("ghost"), TEXT("stray output")), TextPart(TEXT("Answer"))}, false));
	FACPChatMessage User; User.Role = EACPMessageRole::User; User.ContentBlocks.Add(TextPart(TEXT("What are you working on?")));
	Add(TEXT("user prompt"), User);
	return Out;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldStagingParityTest, "NeoStack.NativeChat.Fold.StagingMatchesRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldStagingParityTest::RunTest(const FString&)
{
	for (const auto& Scenario : Scenarios())
	{
		FProjection Rebuilt; Rebuilt.Build(Scenario.Messages, Scenario.Expanded);
		FProjection Staged;
		if (!Stage(*this, Scenario.Messages, Scenario.Expanded, Staged)) return false;
		const auto Expected = Signatures(Rebuilt.Rows), Actual = Signatures(Staged.Rows);
		TestEqual(FString::Printf(TEXT("%s: staged row count matches rebuild"), *Scenario.Name), Actual.Num(), Expected.Num());
		for (int32 Index = 0; Index < FMath::Min(Actual.Num(), Expected.Num()); ++Index)
			TestEqual(FString::Printf(TEXT("%s: row %d"), *Scenario.Name, Index), Actual[Index], Expected[Index]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldDemotionTest, "NeoStack.NativeChat.Fold.LaterStepDemotesAnswer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldDemotionTest::RunTest(const FString&)
{
	auto Message = Assistant({TextPart(TEXT("Let me check the config."), true)}, true);
	FProjection Live; Live.Build({Message}, {});
	TestEqual(TEXT("A streaming answer sits under its receipt"), Live.Rows.Num(), 2);
	TestEqual(TEXT("The receipt opens with the answer, stepless so far"), Live.Rows[0]->Presentation->Kind, ETranscriptRowKind::Activity);
	TestEqual(TEXT("The receipt reads Writing"), Live.Rows[0]->Presentation->Title.ToString(), FString(TEXT("Writing")));
	TestEqual(TEXT("A stepless receipt has nothing to open"), Live.Rows[0]->Presentation->StepCount, 0);
	TestFalse(TEXT("The standing answer is not a detail row"), Live.Rows[1]->Presentation->bDetail);

	Message.ContentBlocks[0].bIsStreaming = false;
	Message.ContentBlocks.Add(ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini"), TEXT("in_progress")));
	Live.Document.UpdateMessage(Message, 2); Live.View.Rebuild(Live.Document, Live.Ids, Live.Rows);
	TestEqual(TEXT("A later step folds the message before it into the receipt"), Live.Rows.Num(), 1);
	const auto& Receipt = *Live.Rows[0]->Presentation;
	TestEqual(TEXT("The receipt now shows the interim message and the read"), Receipt.ActivityRows.Num(), 2);
	if (Receipt.ActivityRows.Num() == 2)
	{
		TestTrue(TEXT("The interim message keeps its own row"), Receipt.ActivityRows[0].bMessage && Receipt.ActivityRows[0].Title == TEXT("Let me check the config."));
		TestEqual(TEXT("The read names its file"), Receipt.ActivityRows[1].Detail.ToString(), FString(TEXT("config.ini")));
	}
	TestEqual(TEXT("The header names the running read"), Receipt.Title.ToString(), FString(TEXT("Reading")));

	Message.ContentBlocks.Add(ResultPart(TEXT("t1"), TEXT("ok")));
	Message.ContentBlocks.Add(TextPart(TEXT("Found it."), true));
	Live.Document.UpdateMessage(Message, 3); Live.View.Rebuild(Live.Document, Live.Ids, Live.Rows);
	TestEqual(TEXT("Text after the newest step is the standing answer"), Live.Rows.Num(), 2);
	TestEqual(TEXT("The standing answer is the last row"), Live.Rows.Last()->GetText().ToString(), FString(TEXT("Found it.")));

	Message.bIsStreaming = false; Message.ContentBlocks.Last().bIsStreaming = false;
	Live.Document.UpdateMessage(Message, 4); Live.View.Rebuild(Live.Document, Live.Ids, Live.Rows);
	TestEqual(TEXT("A settled turn keeps receipt, answer and footer"), Live.Rows.Num(), 3);
	TestEqual(TEXT("The footer belongs to the answer"), Live.Rows.Last()->Presentation->Kind, ETranscriptRowKind::Footer);
	TestTrue(TEXT("The settled receipt closes its body"), Live.Rows[0]->Presentation->ActivityRows.IsEmpty());
	TestTrue(TEXT("The settled receipt relabels in place"), Live.Rows[0]->Presentation->Title.ToString().StartsWith(TEXT("Worked")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldWaitingQuestionTest, "NeoStack.NativeChat.Fold.WaitingQuestionKeepsItsContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldWaitingQuestionTest::RunTest(const FString&)
{
	// Tester report 2026-09-17: the response flashed and vanished as the question form appeared.
	auto Message = Assistant({TextPart(TEXT("Two things to settle before I start.")), QuestionPart(TEXT("q1"))}, true);
	FProjection Live; Live.Build({Message}, {});
	TestEqual(TEXT("A waiting question leaves its context standing under the receipt"), Live.Rows.Num(), 2);
	if (Live.Rows.Num() == 2)
	{
		TestEqual(TEXT("The context is still readable while the form is open"), Live.Rows[1]->GetText().ToString(), FString(TEXT("Two things to settle before I start.")));
		TestFalse(TEXT("The context is a standing body, not a receipt detail"), Live.Rows[1]->Presentation->bDetail);
		TestEqual(TEXT("The question itself is the receipt's only step"), Live.Rows[0]->Presentation->ActivityRows.Num(), 1);
	}

	Message.ContentBlocks[1].ToolCallStatus = TEXT("completed");
	Message.ContentBlocks.Add(ResultPart(TEXT("q1"), TEXT("answered")));
	Message.ContentBlocks.Add(ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini"), TEXT("in_progress")));
	Live.Document.UpdateMessage(Message, 2); Live.View.Rebuild(Live.Document, Live.Ids, Live.Rows);
	TestEqual(TEXT("Once answered the turn moved on, so the context folds like any interim message"), Live.Rows.Num(), 1);

	auto Read = Assistant({TextPart(TEXT("Let me check the config.")), ToolPart(TEXT("t1"), TEXT("read"), TEXT("C:/p/config.ini"), TEXT("in_progress"))}, true);
	FProjection Ordinary; Ordinary.Build({Read}, {});
	TestEqual(TEXT("An ordinary running tool still demotes the text before it"), Ordinary.Rows.Num(), 1);

	auto Abandoned = Assistant({TextPart(TEXT("Two things to settle before I start.")), QuestionPart(TEXT("q1"))}, false);
	FProjection Settled; Settled.Build({Abandoned}, {});
	TestEqual(TEXT("A settled turn is not waiting on anyone"), Settled.Rows.Num(), 1);

	TestTrue(TEXT("Both agents' question tools are recognised by reported name"), IsTranscriptUserQuestionTool(TEXT("AskUserQuestion")) && IsTranscriptUserQuestionTool(TEXT("request_user_input")));
	TestFalse(TEXT("No other tool pins the text before it"), IsTranscriptUserQuestionTool(TEXT("Read")) || IsTranscriptUserQuestionTool(TEXT("")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldReceiptTest, "NeoStack.NativeChat.Fold.StepsFoldUnderReceipt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldReceiptTest::RunTest(const FString&)
{
	auto Message = Assistant({ToolPart(TEXT("1"), TEXT("read"), TEXT("C:/p/a.cpp")), ToolPart(TEXT("2"), TEXT("read"), TEXT("C:/p/b.cpp")), ToolPart(TEXT("3"), TEXT("read"), TEXT("C:/p/c.cpp"), TEXT("in_progress"))}, true);
	FProjection Live; Live.Build({Message}, {});
	TestEqual(TEXT("Running: the receipt alone; its steps live in its body"), Live.Rows.Num(), 1);
	const auto& Receipt = *Live.Rows[0]->Presentation;
	TestEqual(TEXT("Three reads merge into one row"), Receipt.ActivityRows.Num(), 1);
	if (Receipt.ActivityRows.Num() == 1)
	{
		TestEqual(TEXT("The row reads verb-then-detail"), Receipt.ActivityRows[0].Verb.ToString(), FString(TEXT("Reading")));
		TestEqual(TEXT("Reading narrates distinct files"), Receipt.ActivityRows[0].Detail.ToString(), FString(TEXT("c.cpp, read 3 files")));
	}
	TestEqual(TEXT("Nothing is closed over"), Receipt.SkippedActivityRows, 0);
	TestEqual(TEXT("The receipt counts its steps"), Receipt.StepCount, 3);

	Message.bIsStreaming = false; Message.ContentBlocks.Last().ToolCallStatus = TEXT("completed");
	Live.Document.UpdateMessage(Message, 2); Live.View.Rebuild(Live.Document, Live.Ids, Live.Rows);
	TestEqual(TEXT("Finished: the same single row, relabelled in place"), Live.Rows.Num(), 1);
	TestTrue(TEXT("The finished receipt closes its body"), Live.Rows[0]->Presentation->ActivityRows.IsEmpty());
	TestFalse(TEXT("A tool-only turn has no footer"), Live.Rows.ContainsByPredicate([](const FTranscriptBlockPtr& Row) { return Row->Presentation->Kind == ETranscriptRowKind::Footer; }));

	Live.View.Toggle({Message.MessageId, -1, -1}); Live.View.Rebuild(Live.Document, Live.Ids, Live.Rows);
	TestEqual(TEXT("Expanded: every step under the receipt"), Live.Rows.Num(), 4);
	for (int32 Index = 1; Index < Live.Rows.Num(); ++Index)
		TestEqual(TEXT("Expanded steps are tool rows"), Live.Rows[Index]->Presentation->Kind, ETranscriptRowKind::Tool);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldEarlierRowsTest, "NeoStack.NativeChat.Fold.EarlierRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldEarlierRowsTest::RunTest(const FString&)
{
	auto Message = Assistant({ToolPart(TEXT("1"), TEXT("read"), TEXT("C:/p/a.cpp")), ToolPart(TEXT("2"), TEXT("edit"), TEXT("C:/p/a.cpp")), ToolPart(TEXT("3"), TEXT("execute"), TEXT("build")),
		ToolPart(TEXT("4"), TEXT("search"), TEXT("needle")), ThoughtPart(TEXT("Consider the result"), true)}, true);
	FProjection Live; Live.Build({Message}, {});
	const auto& Receipt = *Live.Rows[0]->Presentation;
	TestEqual(TEXT("Only the newest rows show"), Receipt.ActivityRows.Num(), TranscriptLiveActivityRows);
	TestEqual(TEXT("Older rows are counted, not dropped"), Receipt.SkippedActivityRows, 2);
	if (Receipt.ActivityRows.Num() == 3)
	{
		TestEqual(TEXT("Newest rows keep their order"), Receipt.ActivityRows[0].VerbKey, FString(TEXT("Running")));
		TestEqual(TEXT("Newest rows keep their order"), Receipt.ActivityRows[1].VerbKey, FString(TEXT("Searching")));
		TestEqual(TEXT("Newest rows keep their order"), Receipt.ActivityRows[2].VerbKey, FString(TEXT("Thinking")));
		TestEqual(TEXT("A thought row shows its first line"), Receipt.ActivityRows[2].Detail.ToString(), FString(TEXT("Consider the result")));
	}
	TestEqual(TEXT("An open thought reads Thinking in the header"), Receipt.Title.ToString(), FString(TEXT("Thinking")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldFooterTest, "NeoStack.NativeChat.Fold.FooterOnlyForAnswer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldFooterTest::RunTest(const FString&)
{
	FProjection ToolOnly; ToolOnly.Build({Assistant({ToolPart(TEXT("1"), TEXT("execute"), TEXT("build")), ResultPart(TEXT("1"), TEXT("ok"))}, false)}, {});
	TestEqual(TEXT("A tool-only turn is one settled receipt line"), ToolOnly.Rows.Num(), 1);
	TestEqual(TEXT("The settled receipt reads Worked"), ToolOnly.Rows[0]->Presentation->Title.ToString(), FString(TEXT("Worked")));
	FProjection Answer; Answer.Build({Assistant({TextPart(TEXT("Just an answer."))}, false)}, {});
	TestEqual(TEXT("An answer carries receipt, body and footer"), Answer.Rows.Num(), 3);
	TestEqual(TEXT("A stepless settled receipt is a plain line"), Answer.Rows[0]->Presentation->StepCount, 0);
	TestEqual(TEXT("The footer closes the answer"), Answer.Rows.Last()->Presentation->Kind, ETranscriptRowKind::Footer);
	FProjection ImageOnly;
	FACPChatMessage Image; Image.Role = EACPMessageRole::Assistant; FACPContentBlock Part; Part.Type = EACPContentBlockType::Image; Image.ContentBlocks.Add(Part);
	ImageOnly.Build({Image}, {});
	TestFalse(TEXT("A message without text or steps has no receipt"), ImageOnly.Rows.ContainsByPredicate([](const FTranscriptBlockPtr& Row) { return Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Activity; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeFoldElapsedTest, "NeoStack.NativeChat.Fold.ElapsedReadsInMinutes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeFoldElapsedTest::RunTest(const FString&)
{
	TestEqual(TEXT("Under a minute stays in seconds"), FormatTranscriptElapsed(42).ToString(), FString(TEXT("42s")));
	TestEqual(TEXT("A negative clock reads zero, not garbage"), FormatTranscriptElapsed(-5).ToString(), FString(TEXT("0s")));
	TestEqual(TEXT("A minute boundary switches units"), FormatTranscriptElapsed(60).ToString(), FString(TEXT("1m 00s")));
	TestEqual(TEXT("Half an hour reads as minutes, never 1800s"), FormatTranscriptElapsed(1800).ToString(), FString(TEXT("30m 00s")));
	TestEqual(TEXT("Seconds pad so the clock keeps its width"), FormatTranscriptElapsed(65).ToString(), FString(TEXT("1m 05s")));
	TestEqual(TEXT("An hour drops seconds"), FormatTranscriptElapsed(3600).ToString(), FString(TEXT("1h 00m")));
	TestEqual(TEXT("Hours and minutes read together"), FormatTranscriptElapsed(2 * 3600 + 5 * 60 + 59).ToString(), FString(TEXT("2h 05m")));
	FTranscriptRowPresentation Receipt; FTranscriptFoldPlan Plan;
	const FDateTime Started(2026, 9, 14, 8, 0, 0);
	ApplyTranscriptActivity(Receipt, Plan, false, Started, Started + FTimespan::FromSeconds(1800));
	TestEqual(TEXT("A settled receipt title uses the readable elapsed form"), Receipt.Title.ToString(), FString(TEXT("Worked for 30m 00s")));
	ApplyTranscriptActivity(Receipt, Plan, false, Started, Started);
	TestEqual(TEXT("A zero-length receipt still reads Worked"), Receipt.Title.ToString(), FString(TEXT("Worked")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStreamDripTest, "NeoStack.NativeChat.StreamDrip.Take",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStreamDripTest::RunTest(const FString&)
{
	FString Full;
	for (int32 Index = 0; Index < 200; ++Index) Full += TEXT("ab\U0001F600");
	FTranscriptStreamDrip Drip; int32 Revealed = 0, Ticks = 0;
	while (Revealed < Full.Len() && Ticks++ < 200)
	{
		const int32 Take = DripTranscriptText(Full, Revealed, 1.0 / 30.0, Drip);
		TestTrue(TEXT("Never reveals past the buffer"), Revealed + Take <= Full.Len());
		Revealed += Take;
		const bool SplitsSurrogate = Revealed < Full.Len() && uint32(Full[Revealed - 1]) >= 0xD800 && uint32(Full[Revealed - 1]) <= 0xDBFF;
		TestFalse(TEXT("Never splits a surrogate pair"), SplitsSurrogate);
	}
	TestTrue(TEXT("Eight hundred characters drain within a second at the capped rate"), Ticks <= 40);
	TestTrue(TEXT("The drip takes more than one tick"), Ticks > 3);
	TestEqual(TEXT("An empty backlog resets and takes nothing"), DripTranscriptText(Full, Full.Len(), 1.0, Drip), 0);
	TestEqual(TEXT("A stalled timer never dumps the whole backlog"), DripTranscriptText(Full, 0, 10.0, Drip) < Full.Len(), true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeWindowPlanTest, "NeoStack.NativeChat.Window.Plan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeWindowPlanTest::RunTest(const FString&)
{
	using EAction = FTranscriptWindowChange::EAction;
	auto Plan = [](int32 OldTotal, int32 NewTotal, int32 Start, int32 Count, bool bFollow, bool bForce = false)
	{
		FTranscriptWindowState State; State.OldTotal = OldTotal; State.NewTotal = NewTotal; State.WindowStart = Start; State.WindowCount = Count;
		State.bFollowLatest = bFollow; State.bForceReload = bForce; return PlanTranscriptWindowChange(State);
	};
	auto First = Plan(0, 250, 0, 0, true);
	TestTrue(TEXT("An empty window loads the newest page"), First.Action == EAction::Reload && First.WindowStart == 150 && First.WindowCount == TranscriptWindowPage);
	auto Grow = Plan(250, 253, 150, 100, true);
	TestTrue(TEXT("Following at the tail appends in place"), Grow.Action == EAction::Grow && Grow.GrowFrom == 250);
	auto Reader = Plan(250, 253, 150, 100, false);
	TestTrue(TEXT("A reader who scrolled up inside the tail window still receives new rows"), Reader.Action == EAction::Grow && Reader.GrowFrom == 250);
	TestTrue(TEXT("A full historical window stops growing"), Plan(250, 253, 50, 200, false).Action == EAction::Keep);
	TestTrue(TEXT("A following reader on an old page reloads the tail"), Plan(250, 253, 0, 100, true).Action == EAction::Reload);
	TestTrue(TEXT("A historical page keeps its rows"), Plan(250, 253, 0, 100, false).Action == EAction::Keep);
	TestTrue(TEXT("A shrunken collection reloads for a follower"), Plan(250, 10, 150, 100, true).Action == EAction::Reload);
	TestTrue(TEXT("A shrunken collection keeps a historical page"), Plan(250, 10, 0, 100, false).Action == EAction::Keep);
	TestTrue(TEXT("A forced reload honors the requested page when not following"), Plan(250, 251, 0, 100, false, true).Action == EAction::Keep);
	TestTrue(TEXT("A forced reload while following lands on the tail"), Plan(250, 251, 0, 100, true, true).Action == EAction::Reload);
	TestTrue(TEXT("No change keeps everything"), Plan(250, 250, 150, 100, true).Action == EAction::Keep);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeStagingReuseTest, "NeoStack.NativeChat.Staging.PublishReusesUnchangedRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeStagingReuseTest::RunTest(const FString&)
{
	auto A = Assistant({ThoughtPart(TEXT("Plan")), ToolPart(TEXT("a"), TEXT("read"), TEXT("C:/p/a.cpp")), ResultPart(TEXT("a"), TEXT("alpha")), TextPart(TEXT("First answer with **bold**."))}, false);
	auto B = Assistant({TextPart(TEXT("Second answer"), true)}, true);
	FProjection Visible; Visible.Build({A, B}, {});
	const auto BeforeA = Visible.Rows.FilterByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == A.MessageId; });
	const auto BeforeB = Visible.Rows.FilterByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == B.MessageId; });
	const auto BlockA = Visible.Document.GetParts(A.MessageId)[3].Blocks[0];
	if (!TestTrue(TEXT("Fixture projects both messages"), !BeforeA.IsEmpty() && !BeforeB.IsEmpty())) return false;

	// B changed (revision 2) and C arrived; A is untouched at revision 1.
	B.ContentBlocks[0].Text += TEXT(" grew");
	auto C = Assistant({TextPart(TEXT("Third"))}, false);
	TArray<FTranscriptSourceMessage> Sources; Sources.Add({A, 1}); Sources.Add({B, 2}); Sources.Add({C, 1});
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	if (!TestTrue(TEXT("Isolated preparation worker starts"), Jobs.Start(1, 4))) return false;
	auto Future = Jobs.Submit<FPreparedTranscriptWindow>(Scope,
		[Sources = MoveTemp(Sources)](const FBackgroundJobCancellation& Cancellation) mutable
		{ return PrepareTranscriptWindow(MoveTemp(Sources), Cancellation); });
	const bool Ready = Future.WaitFor(FTimespan::FromSeconds(30));
	TOptional<FPreparedTranscriptWindow> Prepared; if (Ready) Prepared = Future.Consume();
	Jobs.Shutdown();
	if (!TestTrue(TEXT("Preparation completes"), Prepared.IsSet())) return false;
	FTranscriptStaging Staging(MoveTemp(Prepared.GetValue()), Visible.View);
	ETranscriptStageResult State = ETranscriptStageResult::Pending;
	for (int32 Slice = 0; State == ETranscriptStageResult::Pending && Slice < 100000; ++Slice) State = Staging.Drain(FTranscriptWorkBudget());
	if (!TestTrue(TEXT("Staging publishes"), State == ETranscriptStageResult::Ready && Staging.Publish(Visible.Document, Visible.View, Visible.Rows))) return false;

	const auto AfterA = Visible.Rows.FilterByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == A.MessageId; });
	const auto AfterB = Visible.Rows.FilterByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == B.MessageId; });
	const auto AfterC = Visible.Rows.FilterByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == C.MessageId; });
	TestTrue(TEXT("Unchanged message keeps every row object across the publish"), AfterA == BeforeA);
	TestTrue(TEXT("Unchanged message keeps its canonical blocks"), Visible.Document.GetParts(A.MessageId)[3].Blocks[0] == BlockA);
	TestTrue(TEXT("Changed message receives fresh rows"), !AfterB.IsEmpty() && AfterB != BeforeB);
	TestTrue(TEXT("Changed message shows its new text"), AfterB.Last()->CopyBlockText().Contains(TEXT("grew")));
	TestTrue(TEXT("New message is projected"), !AfterC.IsEmpty());
	TestEqual(TEXT("Rows keep window order"), Visible.Rows.Num(), AfterA.Num() + AfterB.Num() + AfterC.Num());
	TestTrue(TEXT("Window order is A, B, C"), Visible.Rows[0]->Id.MessageId == A.MessageId && Visible.Rows.Last()->Id.MessageId == C.MessageId);
	TestEqual(TEXT("Published revisions come from the snapshot"), Visible.Document.MessageRevision(B.MessageId), uint64(2));

	// The reused projection still serves the append path for the last message.
	Visible.View.Rebuild(Visible.Document, {A.MessageId, B.MessageId, C.MessageId}, Visible.Rows);
	TestTrue(TEXT("A rebuild after publish keeps the reused rows"), Visible.Rows.FilterByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == A.MessageId; }) == BeforeA);
	return true;
}
}
#endif
