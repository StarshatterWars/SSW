// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatStaging.h"
#include "Misc/AutomationTest.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
NeoStackNativeChat::FTranscriptBlockPtr DetailHeader(const TArray<NeoStackNativeChat::FTranscriptBlockPtr>& Rows, int32 Part)
{
	using namespace NeoStackNativeChat;
	for (const auto& Row : Rows) if (Row->Id.PartIndex == Part && Row->Presentation && Row->Presentation->Kind == ETranscriptRowKind::Tool) return Row;
	return {};
}
FACPChatMessage DetailMessage()
{
	FACPChatMessage Message; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
	FACPContentBlock Call; Call.Type = EACPContentBlockType::ToolCall; Call.ToolCallId = TEXT("edit-parent"); Call.ToolName = TEXT("Edit"); Call.ToolCallKind = TEXT("edit");
	auto Args = MakeShared<FJsonObject>(); Args->SetStringField(TEXT("file_path"), TEXT("C:/not-accessed-by-this-test/source.cpp"));
	Args->SetStringField(TEXT("old_string"), TEXT("old line\r\nsecond line")); Args->SetStringField(TEXT("new_string"), TEXT("new line\r\nsecond line"));
	FJsonSerializer::Serialize(Args, TJsonWriterFactory<>::Create(&Call.ToolArguments));
	Message.ContentBlocks.Add(Call);
	FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Call.ToolCallId; Result.ToolCallStatus = TEXT("completed");
	Result.ToolResultContent = TEXT("Recorded result\n") + FString::ChrN(40 * 1024, TEXT('x')) + TEXT("\U0001F600"); Message.ContentBlocks.Add(Result);
	Call.ToolCallId = TEXT("child-read"); Call.ParentToolCallId = TEXT("edit-parent"); Call.ToolName = TEXT("Read"); Call.ToolCallKind = TEXT("read"); Call.ToolArguments = TEXT("{\"path\":\"C:/not-accessed-by-this-test/child.cpp\"}"); Message.ContentBlocks.Add(Call);
	return Message;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolDetailProjectionTest, "NeoStack.NativeChat.ToolDetails.RecordedProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolDetailProjectionTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	auto Message = DetailMessage();
	FTranscriptDocument Document; FTranscriptPresentation View; TArray<FTranscriptBlockPtr> Rows;
	// Collapsed receipts fold their steps into body rows; open the receipt to
	// project the tool headers themselves.
	View.Toggle({Message.MessageId, -1, -1});
	Document.UpdateMessage(Message, 1); View.Rebuild(Document, {Message.MessageId}, Rows);
	const auto Parent = DetailHeader(Rows, 0), Child = DetailHeader(Rows, 2);
	if (!TestTrue(TEXT("Both real tool headers are projected"), Parent && Child)) return false;
	TestEqual(TEXT("Actual child ID is retained"), Child->Presentation->ParentToolId, TEXT("edit-parent"));
	TestEqual(TEXT("Parent counts actual calls carrying its ID"), Parent->Presentation->ChildToolCount, 1);
	const auto Input = Parent->Presentation->ToolInput, Output = Parent->Presentation->ToolOutput;
	if (!TestTrue(TEXT("Input and paired result records are available"), Input && Output)) return false;
	TestTrue(TEXT("Record references reuse canonical blocks, without source copies"), Input->Blocks[0] == Document.GetParts(Message.MessageId)[0].Blocks[0]);
	const auto Snapshot = SnapshotNativeToolDetail(Input, Output, 1);
	TestEqual(TEXT("Snapshot removes only the tool display envelope"), Snapshot.Input, Message.ContentBlocks[0].ToolArguments);
	TestTrue(TEXT("Large output is explicitly clipped to a lossless recorded prefix"), Snapshot.bOutputTruncated && !Snapshot.Output.IsEmpty()
		&& Snapshot.Output.Len() <= NativeToolRecordBlockLimit * TranscriptBlockCharacters
		&& Message.ContentBlocks[1].ToolResultContent.StartsWith(Snapshot.Output, ESearchCase::CaseSensitive));
	const auto Blocks = Input->Blocks;
	FACPContentBlock Answer; Answer.Text = TEXT("An unrelated answer stream"); Message.ContentBlocks.Add(Answer);
	Document.UpdateMessage(Message, 2); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestTrue(TEXT("An answer update retains tool row and source-block identities"), Parent == DetailHeader(Rows, 0) && Parent->Presentation->ToolInput->Blocks == Blocks);
	TestEqual(TEXT("Projection does not materialize transcript text"), Document.GetWorkCounters().MaterializedCharacters, uint64(0));
	Message.ContentBlocks[0].ToolArguments = TEXT("{\"old_string\":\"later\",\"new_string\":\"replacement\"}");
	Message.ContentBlocks[2].ParentToolCallId.Reset();
	Document.UpdateMessage(Message, 3); View.Rebuild(Document, {Message.MessageId}, Rows);
	TestEqual(TEXT("Already opened snapshot remains independent of replacement"), Snapshot.Input, DetailMessage().ContentBlocks[0].ToolArguments);
	TestEqual(TEXT("Reopening sees current recorded input"), SnapshotNativeToolDetail(Parent->Presentation->ToolInput, Parent->Presentation->ToolOutput).Input, Message.ContentBlocks[0].ToolArguments);
	TestTrue(TEXT("Metadata replacement clears stale parent identity and counts"), Child->Presentation->ParentToolId.IsEmpty() && Parent->Presentation->ChildToolCount == 0);
	FNativeToolRecordBudget Budget; int32 Records = 0, References = 0;
	for (int32 Index = 0; Index < 1000; ++Index)
		if (auto Record = MakeNativeToolRecord(Document.GetParts(Message.MessageId)[1], Budget)) { ++Records; References += Record->Blocks.Num(); }
	TestTrue(TEXT("A message cannot retain unbounded preview records or references"), Records <= 64 && References <= 256 && Budget.Records >= 0 && Budget.Blocks >= 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeToolDetailPreparationTest, "NeoStack.NativeChat.ToolDetails.BoundedPreparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeToolDetailPreparationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	if (!TestTrue(TEXT("Start isolated owned preparation worker"), Jobs.Start(1, 4))) return false;
	const auto Message = DetailMessage(); FNativeToolDetailSnapshot Snapshot;
	Snapshot.Kind = TEXT("edit"); Snapshot.Input = Message.ContentBlocks[0].ToolArguments; Snapshot.Output = TEXT("The operation failed.");
	Snapshot.bInputPresent = Snapshot.bOutputPresent = true;
	Snapshot.bFailed = true;
	auto Future = Jobs.Submit<FNativeToolDetailPrepared>(Scope, [Snapshot](const FBackgroundJobCancellation& Cancel) { return PrepareNativeToolDetail(Snapshot, Cancel); });
	const bool Ready = Future.WaitFor(FTimespan::FromSeconds(5));
	TOptional<FNativeToolDetailPrepared> Result; if (Ready) Result = Future.Consume();
	if (TestTrue(TEXT("Worker prepares an independent recorded view"), Result.IsSet()))
	{
		TestTrue(TEXT("Known edit arguments expose requested fragments"), Result->bHasStructuredEdit);
		TestTrue(TEXT("Failed edits are clearly identified in the overview"), Result->bFailed && Result->Notice.ToString().Contains(TEXT("reported failure")));
		TestEqual(TEXT("Failure output remains available without claiming edit success"), Result->Output, Snapshot.Output);
		TestEqual(TEXT("Exact input including original JSON formatting survives preparation"), Result->Input, Snapshot.Input);
		TestEqual(TEXT("Structured edit starts with the recorded before fragment"), Result->Overview[0]->Text, FString(TEXT("Before")));
		TestTrue(TEXT("The proposed replacement is labeled as requested"), Result->Overview.ContainsByPredicate([](const auto& Line) { return Line->Tone == ENativeToolDetailTone::Heading && Line->Text == TEXT("Requested change"); }));
		FString Before; for (const auto& Line : Result->Overview) if (Line->Tone == ENativeToolDetailTone::Removed) Before += Line->Text;
		TestEqual(TEXT("Recorded before-fragment line breaks are lossless"), Before, TEXT("old line\r\nsecond line"));
	}
	Snapshot.Input = FString::ChrN(80 * 1024, TEXT('x')); Snapshot.Output = FString::ChrN(32767, TEXT('y')) + TEXT("\U0001F600") + FString::ChrN(80 * 1024, TEXT('y'));
	auto Large = Jobs.Submit<FNativeToolDetailPrepared>(Scope, [Snapshot](const FBackgroundJobCancellation& Cancel) { return PrepareNativeToolDetail(Snapshot, Cancel); });
	const bool LargeReady = Large.WaitFor(FTimespan::FromSeconds(5));
	TOptional<FNativeToolDetailPrepared> Bounded; if (LargeReady) Bounded = Large.Consume();
	if (TestTrue(TEXT("Defensive preparation bounds also cover direct callers"), Bounded.IsSet()))
	{
		TestTrue(TEXT("Malformed/truncated input never invents a structured edit"), !Bounded->bHasStructuredEdit && Bounded->Notice.ToString().Contains(TEXT("truncated")));
		TestTrue(TEXT("Both raw previews remain bounded"), Bounded->Input.Len() <= 32768 && Bounded->Output.Len() <= 32768);
		if (sizeof(TCHAR) == 2) TestEqual(TEXT("Clipping never leaves a dangling UTF-16 surrogate"), Bounded->Output.Len(), 32767);
		for (const auto& Line : Bounded->OutputLines) TestTrue(TEXT("Each selectable layout is bounded"), Line->Text.Len() <= TranscriptBlockCharacters);
	}
	Scope.Cancel();
	auto Cancelled = Jobs.Submit<FNativeToolDetailPrepared>(Scope, [](const FBackgroundJobCancellation& Cancel) { return PrepareNativeToolDetail({}, Cancel); });
	TestTrue(TEXT("Cancelled preview work cannot publish"), Cancelled.WaitFor(FTimespan::FromSeconds(5)) && !Cancelled.Consume().IsSet());
	Jobs.Shutdown();
	return true;
}
#endif
