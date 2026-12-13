// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatStore.h"
#include "AgentService.h"
#include "SQLitePreparedStatement.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatStoredHistoryTest, "NeoStack.NativeChat.StoredHistoryPaging",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatStoredHistoryTest::RunTest(const FString&)
{
	// An isolated in-memory store: never add fixture chats to the user's history.
	FNeoStackChatStore Store;
	Store.Database = MakeUnique<FSQLiteDatabase>();
	if (!TestTrue(TEXT("Open isolated SQLite fixture"), Store.Database->Open(TEXT(":memory:")))) return false;
	Store.bInitialized = true;
	if (!TestTrue(TEXT("Create real production schema"), Store.CreateSchema())) { Store.Shutdown(); return false; }
	FACPSessionMetadata Metadata;
	Metadata.SessionId = TEXT("native-paging-fixture");
	Metadata.AgentName = TEXT("fixture");
	Metadata.Title = TEXT("Literal 100%_done\\history");
	Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime::UtcNow();
	TestTrue(TEXT("Save session"), Store.UpsertSession(Metadata));
	TArray<FACPChatMessage> Original;
	for (int32 Index = 0; Index < 125; ++Index)
	{
		FACPChatMessage Message;
		Message.Role = Index % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
		FACPContentBlock Text;
		Text.Text = FString::Printf(TEXT("Message %d — exact text"), Index);
		Message.ContentBlocks.Add(MoveTemp(Text));
		Original.Add(MoveTemp(Message));
	}
	FACPContentBlock ToolMetadata; ToolMetadata.Type = EACPContentBlockType::ToolCall;
	ToolMetadata.ToolCallId = TEXT("read-fixture"); ToolMetadata.ToolCallKind = TEXT("read"); ToolMetadata.ToolCallStatus = TEXT("completed");
	Original[75].ContentBlocks.Add(ToolMetadata);
	TestTrue(TEXT("Save original transcript"), Store.SaveMessages(Metadata.SessionId, Original));
	FNeoStackStoredMessagePage Page;
	TestTrue(TEXT("Read newest page"), Store.LoadMessagesBefore(Metadata.SessionId, INDEX_NONE, 50, Page));
	TestEqual(TEXT("Newest page bounded to 50"), Page.Messages.Num(), 50);
	TestTrue(TEXT("Older history remains available"), Page.bHasOlder);
	TestEqual(TEXT("Cursor uses original message indices"), Page.NextBeforeIndex, 75);
	if (Page.Messages.Num() == 50)
	{
		TestEqual(TEXT("Page begins at message 75"), Page.Messages[0].MessageIndex, 75);
		TestEqual(TEXT("Page ends at newest message"), Page.Messages.Last().MessageIndex, 124);
		TestEqual(TEXT("Exact text survives round trip"), Page.Messages[0].Message.ContentBlocks[0].Text, Original[75].ContentBlocks[0].Text);
		if (TestEqual(TEXT("Structured tool metadata has its own stored block"), Page.Messages[0].Message.ContentBlocks.Num(), 2))
		{
			TestEqual(TEXT("Tool kind survives bounded history reads"), Page.Messages[0].Message.ContentBlocks[1].ToolCallKind, FString(TEXT("read")));
			TestEqual(TEXT("Tool progress survives bounded history reads"), Page.Messages[0].Message.ContentBlocks[1].ToolCallStatus, FString(TEXT("completed")));
		}
	}
	TestTrue(TEXT("Prepend next older page"), Store.LoadMessagesBefore(Metadata.SessionId, Page.NextBeforeIndex, 50, Page));
	TestEqual(TEXT("No duplicate cursor item"), Page.NextBeforeIndex, 25);
	TestTrue(TEXT("Read oldest page"), Store.LoadMessagesBefore(Metadata.SessionId, Page.NextBeforeIndex, 50, Page));
	TestEqual(TEXT("Oldest remainder retained"), Page.Messages.Num(), 25);
	TestFalse(TEXT("Oldest page ends pagination"), Page.bHasOlder);
	TestTrue(TEXT("Empty page is success"), Store.LoadMessagesBefore(Metadata.SessionId, 0, 50, Page));
	TestEqual(TEXT("Before zero returns no messages"), Page.Messages.Num(), 0);
	TArray<FACPChatMessage> AfterRead;
	TestTrue(TEXT("Original full API remains compatible"), Store.LoadMessages(Metadata.SessionId, AfterRead));
	TestEqual(TEXT("Paging did not replace the stored transcript"), AfterRead.Num(), Original.Num());
	FACPChatMessage Huge;
	FACPContentBlock HugeText; HugeText.Text = FString::ChrN(2 * 1024 * 1024, TEXT('x'));
	Huge.ContentBlocks.Add(MoveTemp(HugeText));
	TestTrue(TEXT("Save oversized message"), Store.SaveMessage(Metadata.SessionId, 125, Huge));
	TestTrue(TEXT("Oversized row still makes progress"), Store.LoadMessagesBefore(Metadata.SessionId, INDEX_NONE, 200, Page));
	TestEqual(TEXT("Oversized page contains only one row"), Page.Messages.Num(), 1);
	if (Page.Messages.Num() == 1 && Page.Messages[0].Message.ContentBlocks.Num() == 1)
		TestEqual(TEXT("Oversized message never silently truncated"), Page.Messages[0].Message.ContentBlocks[0].Text.Len(), 2 * 1024 * 1024);
	TestTrue(TEXT("Oversized message does not hide older history"), Page.bHasOlder);
	FACPChatMessage ImageMessage;
	FACPContentBlock ImageBlock; ImageBlock.Type = EACPContentBlockType::ToolResult;
	FACPToolResultImage Image;
	Image.StoredFileName = TEXT("unread-sidecar.png"); Image.Width = 1920; Image.Height = 1080;
	ImageBlock.ToolResultImages.Add(Image); ImageMessage.ContentBlocks.Add(MoveTemp(ImageBlock));
	TestTrue(TEXT("Save sidecar-only fixture without reading an image"), Store.SaveMessage(Metadata.SessionId, 126, ImageMessage));
	TestTrue(TEXT("Seek forward to byte boundary"), Store.LoadMessagesAfter(Metadata.SessionId, 74, 100, Page));
	TestEqual(TEXT("Forward page stops before oversized row"), Page.Messages.Num(), 50);
	TestEqual(TEXT("Forward cursor preserves exact last index"), Page.NextAfterIndex, 124);
	TestTrue(TEXT("Forward byte boundary advertises more"), Page.bHasNewer);
	TestTrue(TEXT("Forward page can return to earlier history"), Page.bHasOlder);
	TestTrue(TEXT("Forward seek returns oversized next row"), Store.LoadMessagesAfter(Metadata.SessionId, Page.NextAfterIndex, 100, Page));
	TestEqual(TEXT("Oversized forward page makes progress"), Page.Messages.Num(), 1);
	TestEqual(TEXT("No messages skipped at byte boundary"), Page.NextAfterIndex, 125);
	TestTrue(TEXT("Forward seek beyond oversized row"), Store.LoadMessagesAfter(Metadata.SessionId, Page.NextAfterIndex, 100, Page));
	TestEqual(TEXT("Final forward row is retained"), Page.NextAfterIndex, 126);
	TestFalse(TEXT("Forward pagination ends at newest message"), Page.bHasNewer);
	TestTrue(TEXT("Forward empty page succeeds"), Store.LoadMessagesAfter(Metadata.SessionId, 126, 100, Page));
	TestEqual(TEXT("Forward empty page has no duplicate"), Page.Messages.Num(), 0);
	TestTrue(TEXT("Browse without touching absent sidecar"), Store.LoadMessagesBefore(Metadata.SessionId, INDEX_NONE, 1, Page));
	if (TestEqual(TEXT("Image placeholder row retained"), Page.Messages.Num(), 1))
	{
		const auto& Images = Page.Messages[0].Message.ContentBlocks[0].ToolResultImages;
		if (TestEqual(TEXT("Image metadata retained"), Images.Num(), 1))
		{
			TestEqual(TEXT("Image identity retained for lazy loading"), Images[0].StoredFileName, Image.StoredFileName);
			TestEqual(TEXT("Image width retained"), Images[0].Width, 1920);
			TestTrue(TEXT("No image bytes materialized for history preview"), Images[0].Base64Data.IsEmpty());
		}
	}
	// A corrupt row decoded after releasing the store lock must retain the
	// prior all-or-nothing contract, including clearing cursor/availability.
	TestTrue(TEXT("Seed corrupt newest row"), Store.Database->Execute(TEXT("UPDATE chat_messages_v2 SET message_json='{' WHERE session_id='native-paging-fixture' AND message_index=126;")));
	TestFalse(TEXT("Corrupt page decoding fails cleanly"), Store.LoadMessagesBefore(Metadata.SessionId, INDEX_NONE, 2, Page));
	TestEqual(TEXT("Corrupt page exposes no partial messages"), Page.Messages.Num(), 0);
	TestEqual(TEXT("Corrupt page clears its before cursor"), Page.NextBeforeIndex, INDEX_NONE);
	TestEqual(TEXT("Corrupt page clears its after cursor"), Page.NextAfterIndex, INDEX_NONE);
	TestFalse(TEXT("Corrupt page clears older availability"), Page.bHasOlder);
	TestFalse(TEXT("Corrupt page clears newer availability"), Page.bHasNewer);
	TestTrue(TEXT("Repair corrupt row through ordinary delta save"), Store.SaveMessage(Metadata.SessionId, 126, ImageMessage));
	TestTrue(TEXT("Page reading recovers after a valid write"), Store.LoadMessagesBefore(Metadata.SessionId, INDEX_NONE, 1, Page));
	TestEqual(TEXT("Recovered page preserves original cursor"), Page.NextBeforeIndex, 126);
	TArray<FNeoStackStoredSession> Sessions;
	bool bMore = false;
	TestTrue(TEXT("Literal wildcard title search"), Store.ListSessionsPage(TEXT("100%_done\\"), 0, 50, Sessions, bMore));
	TestEqual(TEXT("Search escapes SQLite wildcards"), Sessions.Num(), 1);
	TestTrue(TEXT("Unmatched search succeeds empty"), Store.ListSessionsPage(TEXT("not in fixture"), 0, 50, Sessions, bMore));
	TestEqual(TEXT("No unrelated titles"), Sessions.Num(), 0);
	TestTrue(TEXT("Deleted session excluded"), Store.MarkSessionDeleted(Metadata.SessionId));
	TestTrue(TEXT("Empty catalog is success"), Store.ListSessionsPage(FString(), 0, 50, Sessions, bMore));
	TestEqual(TEXT("Tombstone not offered for resume"), Sessions.Num(), 0);
	Metadata.SessionId = TEXT("legacy-fixture");
	TestTrue(TEXT("Save legacy session metadata"), Store.UpsertSession(Metadata));
	TestTrue(TEXT("Seed legacy fixture"), Store.Database->Execute(TEXT("INSERT INTO chat_messages(session_id,messages_json,updated_at) VALUES('legacy-fixture','[]','2026-01-01');")));
	TestTrue(TEXT("Legacy history identified without unbounded load"), Store.LoadMessagesBefore(TEXT("legacy-fixture"), INDEX_NONE, 50, Page));
	TestTrue(TEXT("Migration requirement explicit"), Page.bRequiresLegacyMigration);
	Store.Shutdown();
	TestTrue(TEXT("Empty native resume fails without starting an agent"), FAgentService::Get().ResumeSession(FString()).Contains(TEXT("Empty session ID")));
	return true;
}
#endif
