// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "ACPSessionManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStreamingNotificationTest, "NeoStack.NativeChat.StreamingNotifications",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStreamingNotificationTest::RunTest(const FString&)
{
	// A private manager fixture exercises the real mutation/notification path
	// without touching the editor's sessions, provider, journal, or database.
	FACPSessionManager Manager;
	const FString Id = TEXT("native-stream-notification-fixture");
	FACPActiveSession Session; Session.Metadata.SessionId = Id;
	Manager.ActiveSessions.Add(Id, MoveTemp(Session));
	TArray<int32> ChangedIndices;
	TArray<uint64> Revisions;
	Manager.OnSessionMessageChanged.AddLambda([&](const FString& ChangedSession, int32 Index, uint64 Revision)
	{
		TestEqual(TEXT("Notification stays scoped to its session"), ChangedSession, Id);
		TestTrue(TEXT("Notification runs on the game thread"), IsInGameThread());
		ChangedIndices.Add(Index); Revisions.Add(Revision);
		if (Index != INDEX_NONE)
		{
			FACPChatMessage Snapshot;
			TestTrue(TEXT("Subscribers can read the new message during notification"), Manager.TryGetSessionMessage(Id, Index, Snapshot));
		}
	});
	int32 LegacyPayloadEvents = 0;
	Manager.OnSessionMessageUpdated.AddLambda([&](const FString&, int32, const FACPChatMessage&) { ++LegacyPayloadEvents; });
	const int32 Index = Manager.StartAssistantMessage(Id);
	const uint64 CreationRevision = Manager.GetSessionMessageRevision(Id, Index);
	TestEqual(TEXT("Assistant is present before completion"), Manager.GetSessionMessageCount(Id), 1);
	Manager.FlushMessageChanges();
	TestEqual(TEXT("Assistant creation is observable without a tool or turn end"), ChangedIndices.Num(), 1);
	ChangedIndices.Reset(); Revisions.Reset();
	for (int32 Chunk = 0; Chunk < 1000; ++Chunk)
		Manager.AppendStreamingText(Id, Index, EACPContentBlockType::Text, TEXT("x"));
	TestEqual(TEXT("Chunks coalesce before dispatch"), ChangedIndices.Num(), 0);
	TestEqual(TEXT("Per-token path sends no full-message legacy payload"), LegacyPayloadEvents, 0);
	Manager.FlushMessageChanges();
	TestEqual(TEXT("One thousand chunks notify the dirty message once"), ChangedIndices.Num(), 1);
	TestTrue(TEXT("Content revision advances"), Revisions.Num() == 1 && Revisions[0] > CreationRevision);
	FACPChatMessage Snapshot; uint64 ReadRevision = 0;
	TestTrue(TEXT("Streaming content is readable before finalization"), Manager.TryGetSessionMessage(Id, Index, Snapshot, &ReadRevision));
	TestTrue(TEXT("Assistant is still streaming"), Snapshot.bIsStreaming);
	TestEqual(TEXT("No chunks lost during coalescing"), Snapshot.ContentBlocks[0].Text.Len(), 1000);
	TestEqual(TEXT("Snapshot and notification revisions agree"), ReadRevision, Revisions[0]);
	const FGuid OriginalMessageId = Snapshot.MessageId;
	Manager.AppendStreamingText(Id, Index, EACPContentBlockType::Thought, TEXT("thinking"));
	Manager.TryGetSessionMessage(Id, Index, Snapshot);
	TestEqual(TEXT("Message identity survives incremental reads"), Snapshot.MessageId, OriginalMessageId);
	TestEqual(TEXT("Thought keeps its own ordered block"), Snapshot.ContentBlocks.Num(), 2);
	ChangedIndices.Reset();
	Manager.ResetSessionMessagesForReplay(Id);
	Manager.StartAssistantMessage(Id);
	Manager.FlushMessageChanges();
	TestEqual(TEXT("Reset plus replacement are both signalled"), ChangedIndices.Num(), 2);
	if (ChangedIndices.Num() == 2)
	{
		TestEqual(TEXT("Reset precedes indices reused by replacement messages"), ChangedIndices[0], INDEX_NONE);
		TestEqual(TEXT("Replacement index follows reset"), ChangedIndices[1], 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSessionReadTest, "NeoStack.NativeChat.BoundedSessionReads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSessionReadTest::RunTest(const FString&)
{
	FACPSessionManager Manager;
	const FString Id = TEXT("native-bounded-read-fixture");
	FACPActiveSession Session; Session.Metadata.SessionId = Id;
	for (int32 Index = 0; Index < 10000; ++Index)
	{
		FACPChatMessage Message;
		FACPContentBlock Block; Block.Text = FString::FromInt(Index);
		Message.ContentBlocks.Add(MoveTemp(Block));
		Session.Messages.Add(MoveTemp(Message));
	}
	Manager.ActiveSessions.Add(Id, MoveTemp(Session));
	TestEqual(TEXT("Count is independent of copied rows"), Manager.GetSessionMessageCount(Id), 10000);
	TArray<FACPChatMessage> Page;
	TestEqual(TEXT("Newest window starts at requested index"), Manager.GetSessionMessageRange(Id, 9980, 20, Page), 9980);
	TestEqual(TEXT("Only newest twenty are copied"), Page.Num(), 20);
	TestEqual(TEXT("Tail order preserved"), Page[0].ContentBlocks[0].Text, FString(TEXT("9980")));
	TestEqual(TEXT("Newest entry preserved"), Page.Last().ContentBlocks[0].Text, FString(TEXT("9999")));
	const FGuid LastId = Page.Last().MessageId;
	FACPChatMessage Last;
	TestTrue(TEXT("Single message lookup succeeds"), Manager.TryGetSessionMessage(Id, 9999, Last));
	TestEqual(TEXT("Paging and single lookup preserve message identity"), Last.MessageId, LastId);
	Manager.GetSessionMessageRange(Id, 0, MAX_int32, Page);
	TestEqual(TEXT("Caller cannot accidentally copy the full transcript"), Page.Num(), FACPSessionManager::MaxMessageReadCount);
	TestEqual(TEXT("Negative start clamps to zero"), Manager.GetSessionMessageRange(Id, -10, 1, Page), 0);
	TestEqual(TEXT("Huge out-of-range index is rejected without overflow"), Manager.GetSessionMessageRange(Id, MAX_int32, MAX_int32, Page), INDEX_NONE);
	TestEqual(TEXT("Rejected range clears previous results"), Page.Num(), 0);
	TestFalse(TEXT("Missing session single lookup fails"), Manager.TryGetSessionMessage(TEXT("missing"), 0, Last));
	TestEqual(TEXT("Missing session range is empty"), Manager.GetSessionMessageRange(TEXT("missing"), 0, 20, Page), INDEX_NONE);
	TestEqual(TEXT("Negative requested count is empty"), Manager.GetSessionMessageRange(Id, 0, -1, Page), INDEX_NONE);
	return true;
}
#endif
