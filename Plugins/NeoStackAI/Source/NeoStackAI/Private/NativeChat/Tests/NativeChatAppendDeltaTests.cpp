// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "ACPSessionManager.h"
#include "NativeChat/NativeChatDocument.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatAppendDeltaTest, "NeoStack.NativeChat.Document.SessionAppendDeltas",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatAppendDeltaTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	// Actual session mutation/read -> document projection. No live session,
	// provider, disk mutation or UI rendering; both modes use the same workload.
	FACPSessionManager Manager;
	const FString Id = TEXT("native-append-delta-fixture");
	FACPActiveSession Session; Session.Metadata.SessionId = Id; Session.bIsLoadingHistory = true;
	Manager.ActiveSessions.Add(Id, MoveTemp(Session));
	const FString Source = FString::ChrN(4 * 1024 * 1024, TEXT('x'));
	const FString Chunk = TEXT(" small live delta");
	constexpr int32 Appends = 256;
	struct FRun { double Milliseconds = 0; uint64 Copied = 0, Compared = 0, MaxSegmented = 0, MaxMetadata = 0; };
	auto Run = [&](bool bUseDelta)
	{
		FACPChatMessage Initial; Initial.bIsStreaming = true;
		FACPContentBlock Block; Block.Text = Source; Block.bIsStreaming = true;
		Initial.ContentBlocks.Add(MoveTemp(Block));
		Manager.ActiveSessions[Id].Messages = {MoveTemp(Initial)};
		Manager.QueueMessageChange(Id, 0);
		FACPChatMessage Snapshot; uint64 Revision = 0;
		Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision);
		FTranscriptDocument Document; Document.UpdateMessage(Snapshot, Revision);
		const FGuid MessageId = Snapshot.MessageId;
		const auto Prefix = Document.GetMessageBlocks(MessageId)[0];
		const auto Middle = Document.GetMessageBlocks(MessageId)[100];
		const auto PrefixRevision = Prefix->TextRevision, MiddleRevision = Middle->TextRevision;
		const FText PrefixText = Prefix->GetText();
		FRun Result; bool bAccepted = true;
		const double Start = FPlatformTime::Seconds();
		for (int32 Index = 0; Index < Appends; ++Index)
		{
			const auto Before = Document.GetStats();
			Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, Chunk);
			if (bUseDelta)
			{
				FACPMessageAppendCursor Cursor; FACPMessageAppend Append; FTranscriptDocumentUpdate Update;
				bAccepted &= Document.GetAppendCursor(MessageId, Cursor)
					&& Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append) && Document.ApplyAppend(Append, Update);
				Result.Copied += Append.Text.Len();
			}
			else
			{
				bAccepted &= Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision);
				Result.Copied += Snapshot.ContentBlocks[0].Text.Len();
				bAccepted &= Document.ClassifyPreparation(Snapshot) == ETranscriptPreparationClass::Synchronous;
				Document.UpdateMessage(Snapshot, Revision);
			}
			const auto After = Document.GetStats();
			Result.MaxSegmented = FMath::Max(Result.MaxSegmented, After.SegmentedCharacters - Before.SegmentedCharacters);
			Result.MaxMetadata = FMath::Max(Result.MaxMetadata, After.MetadataBlockVisits - Before.MetadataBlockVisits);
		}
		Result.Milliseconds = (FPlatformTime::Seconds() - Start) * 1000;
		Result.Compared = Document.GetStats().SourceComparisonCharacters;
		TestTrue(TEXT("Every real session read and document update succeeds"), bAccepted);
		const auto& Canonical = Manager.ActiveSessions[Id].Messages[0];
		TestEqual(TEXT("Final document retains every canonical character"), Document.CopyMessageText(MessageId), Canonical.ContentBlocks[0].Text);
		FString Joined; for (const auto& Part : Document.GetMessageBlocks(MessageId)) Joined += Part->CopyBlockText();
		TestEqual(TEXT("Projected source segments remain lossless"), Joined, Canonical.ContentBlocks[0].Text);
		TestEqual(TEXT("Completed first row stays unchanged"), Prefix->TextRevision, PrefixRevision);
		TestEqual(TEXT("Completed middle row stays unchanged"), Middle->TextRevision, MiddleRevision);
		TestTrue(TEXT("Document still owns the exact completed first row"), Document.GetMessageBlocks(MessageId)[0] == Prefix);
		TestTrue(TEXT("Document still owns the exact completed middle row"), Document.GetMessageBlocks(MessageId)[100] == Middle);
		TestTrue(TEXT("Visible completed FText retains identity"), Prefix->GetText().IdenticalTo(PrefixText));
		TestTrue(TEXT("Only bounded tail plus new text is segmented"), Result.MaxSegmented <= uint64(TranscriptBlockCharacters + Chunk.Len()));
		TestTrue(TEXT("Tail metadata work is bounded"), Result.MaxMetadata <= 4);
		TestEqual(TEXT("Revision metadata history is bounded"), Manager.AppendHistories[Id].Points.Num(), 128);
		if (bUseDelta)
		{
			TestEqual(TEXT("Append path copies only new characters from the service"), Result.Copied, uint64(Appends * Chunk.Len()));
			TestEqual(TEXT("Proven append path performs no old-source comparisons"), Result.Compared, uint64(0));
			TestEqual(TEXT("Every append used the new production document path"), Document.GetStats().AcceptedAppendDeltas, uint64(Appends));
		}
		return Result;
	};
	const auto SnapshotRun = Run(false);
	const auto DeltaRun = Run(true);
	UE_LOG(LogTemp, Display, TEXT("NativeSessionAppendBenchmark sourceTCHAR=%d appends=%d snapshotMs=%.3f deltaMs=%.3f snapshotCopied=%llu deltaCopied=%llu snapshotCompared=%llu deltaCompared=%llu maxDeltaSegmented=%llu maxDeltaMetadata=%llu"),
		Source.Len(), Appends, SnapshotRun.Milliseconds, DeltaRun.Milliseconds, SnapshotRun.Copied, DeltaRun.Copied,
		SnapshotRun.Compared, DeltaRun.Compared, DeltaRun.MaxSegmented, DeltaRun.MaxMetadata);

	FACPChatMessage Snapshot; uint64 Revision = 0;
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision);
	TArray<FACPChatMessage> Window; TArray<uint64> WindowRevisions;
	Manager.GetSessionMessageRange(Id, 0, 1, Window, &WindowRevisions);
	TestEqual(TEXT("Window snapshot supplies one exact cursor revision"), WindowRevisions.Num(), 1);
	if (!Window.IsEmpty() && !WindowRevisions.IsEmpty())
	{
		TestEqual(TEXT("Window revision matches snapshot"), WindowRevisions[0], Revision);
		TestEqual(TEXT("Window payload matches snapshot"), Window[0].ContentBlocks[0].Text, Snapshot.ContentBlocks[0].Text);
	}
	Manager.GetSessionMessageRange(TEXT("missing"), 0, 1, Window, &WindowRevisions);
	TestTrue(TEXT("Failed window read clears payload and revisions together"), Window.IsEmpty() && WindowRevisions.IsEmpty());
	FTranscriptDocument Document; Document.UpdateMessage(Snapshot, Revision);
	FACPMessageAppendCursor Cursor; Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	// Coalescing may skip several notifications; an exact retained base still works.
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, TEXT(" one"));
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, TEXT(" two"));
	FACPMessageAppend Append; FTranscriptDocumentUpdate Update;
	TestTrue(TEXT("Coalesced revisions return one exact suffix"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	TestEqual(TEXT("Coalesced payload has no prefix"), Append.Text, FString(TEXT(" one two")));
	auto Wrong = Append; Wrong.Base.SourceCharacters++;
	TestFalse(TEXT("Wrong source length cannot corrupt the document"), Document.ApplyAppend(Wrong, Update));
	Wrong = Append; Wrong.Base.MessageId = FGuid::NewGuid();
	TestFalse(TEXT("Foreign message delta is rejected"), Document.ApplyAppend(Wrong, Update));
	Wrong = Append; Wrong.Text = FString::ChrN(FACPMessageAppend::MaxCharacters + 1, TEXT('b'));
	TestFalse(TEXT("Oversized delta cannot bypass document work budget"), Document.ApplyAppend(Wrong, Update));
	TestTrue(TEXT("Exact base applies once"), Document.ApplyAppend(Append, Update));
	TestFalse(TEXT("Duplicate delta is rejected"), Document.ApplyAppend(Append, Update));
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	for (int32 Index = 0; Index < 140; ++Index) Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, TEXT("x"));
	TestFalse(TEXT("Evicted cursor requests a snapshot instead of guessing"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	TestEqual(TEXT("Evicted history remains bounded"), Manager.AppendHistories[Id].Points.Num(), 128);
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision); Document.UpdateMessage(Snapshot, Revision);
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	// A longer replacement with a changed beginning must never be accepted as append.
	Snapshot.ContentBlocks[0].Text[0] = TEXT('z'); Snapshot.ContentBlocks[0].Text += TEXT(" correction");
	Manager.UpdateMessage(Id, 0, Snapshot);
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, TEXT(" after correction"));
	TestFalse(TEXT("Replacement breaks append lineage even when it grows"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision); Document.UpdateMessage(Snapshot, Revision);
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, FString::ChrN(FACPSessionManager::MaxMessageAppendCharacters + 1, TEXT('b')));
	TestFalse(TEXT("Oversized catch-up requests a snapshot"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision);
	TestTrue(TEXT("Production fallback classifies oversized catch-up for background preparation"),
		Document.ClassifyPreparation(Snapshot, FACPMessageAppend::MaxCharacters) == ETranscriptPreparationClass::Background);
	Document.UpdateMessage(Snapshot, Revision);
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Thought, TEXT("new thought"));
	TestFalse(TEXT("A new content part requires a snapshot"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision); Document.UpdateMessage(Snapshot, Revision);
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Thought, TEXT(" continued"));
	TestTrue(TEXT("Existing thought supports proven append"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	TestTrue(TEXT("Thought append applies without changing its envelope"), Document.ApplyAppend(Append, Update));
	TestTrue(TEXT("Thought label is preserved"), Document.CopyMessageText(Snapshot.MessageId).EndsWith(TEXT("\n\nThinking\nnew thought continued")));
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision);
	Snapshot.bIsStreaming = false;
	for (auto& Part : Snapshot.ContentBlocks) Part.bIsStreaming = false;
	Manager.UpdateMessage(Id, 0, Snapshot);
	TestFalse(TEXT("Finalization metadata breaks the append lineage"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	Manager.TryGetSessionMessage(Id, 0, Snapshot, &Revision); Document.UpdateMessage(Snapshot, Revision);
	TestFalse(TEXT("Fallback snapshot clears the document streaming state"), Document.IsStreaming(Snapshot.MessageId));
	TestFalse(TEXT("Fallback snapshot clears the tail streaming state"), Document.GetMessageBlocks(Snapshot.MessageId).Last()->bStreaming);
	Document.GetAppendCursor(Snapshot.MessageId, Cursor);
	Manager.ResetSessionMessagesForReplay(Id); Manager.StartAssistantMessage(Id);
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, TEXT("replacement"));
	Manager.AppendStreamingText(Id, 0, EACPContentBlockType::Text, TEXT(" append"));
	TestFalse(TEXT("Reused message index after replay cannot satisfy old identity"), Manager.TryGetSessionMessageAppend(Id, 0, Cursor, Append));
	TestFalse(TEXT("Foreign session cannot read this cursor"), Manager.TryGetSessionMessageAppend(TEXT("missing"), 0, Cursor, Append));
	return true;
}
#endif
