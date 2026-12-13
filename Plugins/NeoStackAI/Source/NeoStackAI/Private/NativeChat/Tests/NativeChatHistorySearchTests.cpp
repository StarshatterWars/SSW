// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatStore.h"
#include "NativeChat/NativeChatHistorySearch.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SQLitePreparedStatement.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatHistorySearchTest, "NeoStack.NativeChat.HistorySearch.StoreAndMatcher",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatHistorySearchTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNeoStackChatStore Store;
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()
		/ (TEXT("native-history-search-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".sqlite")));
	Store.SnapshotTestDatabasePath = Path;
	ON_SCOPE_EXIT
	{
		Store.Shutdown();
		// Exact unique fixture files only. No recursive deletion or project history access.
		for (const TCHAR* Suffix : {TEXT(""), TEXT("-journal"), TEXT("-wal"), TEXT("-shm")})
			IFileManager::Get().Delete(*(Path + Suffix), false, false, true);
	};
	if (!TestTrue(TEXT("Open isolated search database"), Store.Initialize())) return false;
	auto Session = [&](const FString& Id)
	{
		FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.AgentName = TEXT("SyntheticSearchAgent");
		Metadata.Title = TEXT("Isolated saved history search"); return Store.UpsertSession(Metadata);
	};
	auto Raw = [&](const FString& Id, int64 Index, const FString& Json)
	{
		auto Statement = Store.Database->PrepareStatement(TEXT("INSERT INTO chat_messages_v2(session_id,message_index,message_json) VALUES(?1,?2,?3);"));
		return Statement.IsValid() && Statement.SetBindingValueByIndex(1, Id) && Statement.SetBindingValueByIndex(2, Index)
			&& Statement.SetBindingValueByIndex(3, Json) && Statement.Step() == ESQLitePreparedStatementStepResult::Done;
	};
	auto Message = [](int32 Index, const FString& Text)
	{
		FACPChatMessage Value; Value.MessageId = FGuid(0x20260908, 0x57534C54, 0x46585452, Index + 1);
		Value.Role = EACPMessageRole::Assistant;
		FACPContentBlock Block; Block.Type = EACPContentBlockType::Text; Block.Text = Text; Value.ContentBlocks.Add(MoveTemp(Block));
		return Value;
	};
	auto Json = [&](int32 Index, const FString& Text)
	{ auto Value = Message(Index, Text); return FNeoStackChatStore::MessageToJson(TEXT("search-fixture"), Value); };
	FNeoStackStoredSearchPage Page;

	// Sparse original indices, not displayed array offsets, are the resumable cursor.
	if (!TestTrue(TEXT("Create paged fixture"), Session(TEXT("paged")))) return false;
	for (int32 I = 0; I < 70; ++I) if (!TestTrue(TEXT("Insert bounded fixture row"), Raw(TEXT("paged"), 7 + I * 3, Json(I, TEXT("Ordinary fixture message"))))) return false;
	if (!TestTrue(TEXT("Read first bounded page"), Store.LoadMessageSearchPage(TEXT("paged"), INDEX_NONE, Page))) return false;
	TestEqual(TEXT("At most 64 rows are consumed"), Page.RowsScanned, 64); TestEqual(TEXT("64 rows decoded"), Page.Messages.Num(), 64);
	TestEqual(TEXT("Cursor is the original 64th message index"), Page.NextAfterIndex, 196);
	TestTrue(TEXT("One-row lookahead reports more without consuming it"), Page.bHasMore);
	if (!TestTrue(TEXT("Read next page without dropping lookahead"), Store.LoadMessageSearchPage(TEXT("paged"), Page.NextAfterIndex, Page))) return false;
	TestEqual(TEXT("All six remaining rows survive"), Page.Messages.Num(), 6);
	TestEqual(TEXT("Lookahead becomes the next first index"), Page.Messages[0].MessageIndex, 199);
	TestFalse(TEXT("Last page reports completion"), Page.bHasMore);

	if (!TestTrue(TEXT("Create large-row fixture"), Session(TEXT("large")))) return false;
	TestTrue(TEXT("Insert oversized first row"), Raw(TEXT("large"), 10, Json(10, FString::ChrN(524289, TEXT('x')))));
	TestTrue(TEXT("Insert normal row after oversized row"), Raw(TEXT("large"), 20, Json(20, TEXT("needle after oversized row"))));
	TestTrue(TEXT("Oversized row does not prevent forward search"), Store.LoadMessageSearchPage(TEXT("large"), INDEX_NONE, Page));
	TestEqual(TEXT("Large row is counted as skipped"), Page.SkippedLargeRows, 1);
	TestEqual(TEXT("Both physical rows are consumed"), Page.RowsScanned, 2);
	TestEqual(TEXT("Cursor advances beyond skipped row"), Page.NextAfterIndex, 20);
	auto LargeMatches = MatchNativeHistoryPage(MoveTemp(Page), TEXT("NEEDLE"), [] { return false; });
	TestTrue(TEXT("Following valid content is searchable"), LargeMatches.bSuccess && LargeMatches.Matches.Num() == 1 && LargeMatches.Matches[0].MessageIndex == 20);
	TestEqual(TEXT("Matcher retains explicit skip count"), LargeMatches.SkippedLargeRows, 1);

	if (!TestTrue(TEXT("Create cumulative payload fixture"), Session(TEXT("budget")))) return false;
	for (int32 I = 0; I < 3; ++I) TestTrue(TEXT("Insert under-limit large row"), Raw(TEXT("budget"), I, Json(I, FString::ChrN(200000, TEXT('x')))));
	TestTrue(TEXT("Cumulative TCHAR budget ends a page early"), Store.LoadMessageSearchPage(TEXT("budget"), INDEX_NONE, Page));
	TestEqual(TEXT("Two large rows fit"), Page.RowsScanned, 2); TestEqual(TEXT("Unconsumed row leaves prior cursor"), Page.NextAfterIndex, 1);
	TestTrue(TEXT("Budget refusal keeps continuation"), Page.bHasMore);
	TestTrue(TEXT("Next page admits previously deferred row"), Store.LoadMessageSearchPage(TEXT("budget"), Page.NextAfterIndex, Page));
	TestEqual(TEXT("No large-but-admissible row is lost"), Page.Messages.Num(), 1); TestEqual(TEXT("Deferred row index retained"), Page.NextAfterIndex, 2);

	if (!TestTrue(TEXT("Create UTF-8 admission fixture"), Session(TEXT("unicode")))) return false;
	const FString Wide = Json(0, FString::ChrN(180000, TCHAR(0x6C34)));
	const FTCHARToUTF8 Utf8(*Wide);
	TestTrue(TEXT("Fixture is small in TCHARs but over the UTF-8 row budget"), Wide.Len() < 524288 && Utf8.Length() > 524288);
	TestTrue(TEXT("Insert multibyte row"), Raw(TEXT("unicode"), 1, Wide));
	TestTrue(TEXT("Insert valid row after multibyte skip"), Raw(TEXT("unicode"), 2, Json(2, TEXT("unicode tail"))));
	TestTrue(TEXT("SQLite measures bytes before copying the row"), Store.LoadMessageSearchPage(TEXT("unicode"), INDEX_NONE, Page));
	TestEqual(TEXT("UTF-8 byte bound skips multibyte payload"), Page.SkippedLargeRows, 1);
	TestEqual(TEXT("Unicode skip preserves cursor"), Page.NextAfterIndex, 2);
	TestEqual(TEXT("Only admitted text reaches decoder"), Page.Messages.Num(), 1);
	if (!TestTrue(TEXT("Create cumulative Unicode fixture"), Session(TEXT("unicode-budget")))) return false;
	for (int32 I = 0; I < 4; ++I) TestTrue(TEXT("Insert individually admissible Unicode row"),
		Raw(TEXT("unicode-budget"), I, Json(I, FString::ChrN(170000, TCHAR(0x6C34)))));
	TestTrue(TEXT("Page counts decoded TCHARs while row admission counts UTF-8 bytes"), Store.LoadMessageSearchPage(TEXT("unicode-budget"), INDEX_NONE, Page));
	TestEqual(TEXT("Three multibyte rows fit cumulative TCHAR budget"), Page.RowsScanned, 3);
	TestTrue(TEXT("Fourth multibyte row remains for next page"), Page.bHasMore && Page.NextAfterIndex == 2);

	if (!TestTrue(TEXT("Create legacy fixture"), Session(TEXT("legacy")))) return false;
	{
		auto Legacy = Store.Database->PrepareStatement(TEXT("INSERT INTO chat_messages(session_id,messages_json) VALUES(?1,?2);"));
		TestTrue(TEXT("Insert intentionally unread legacy blob"), Legacy.IsValid() && Legacy.SetBindingValueByIndex(1, FString(TEXT("legacy")))
			&& Legacy.SetBindingValueByIndex(2, FString(TEXT("invalid legacy blob must not be parsed by search")))
			&& Legacy.Step() == ESQLitePreparedStatementStepResult::Done);
	}
	TestTrue(TEXT("Legacy-only read reports migration without parsing"), Store.LoadMessageSearchPage(TEXT("legacy"), INDEX_NONE, Page));
	TestTrue(TEXT("Legacy is distinct from empty completed modern history"), Page.bRequiresLegacyMigration && Page.Messages.IsEmpty() && Page.RowsScanned == 0);
	const auto LegacyBatch = MatchNativeHistoryPage(MoveTemp(Page), TEXT("needle"), [] { return false; });
	TestTrue(TEXT("Legacy disposition reaches the UI contract"), LegacyBatch.bSuccess && LegacyBatch.bLegacy);
	if (!TestTrue(TEXT("Create corrupt fixture"), Session(TEXT("corrupt")))) return false;
	TestTrue(TEXT("Insert valid prefix"), Raw(TEXT("corrupt"), 0, Json(0, TEXT("valid prefix"))));
	TestTrue(TEXT("Insert corrupt canonical row"), Raw(TEXT("corrupt"), 1, TEXT("{invalid")));
	TestFalse(TEXT("Corrupt row is a failed read, not shortened complete history"), Store.LoadMessageSearchPage(TEXT("corrupt"), INDEX_NONE, Page));
	TestTrue(TEXT("Failed page releases partial decoded content and cursor"), Page.Messages.IsEmpty() && Page.RowsScanned == 0 && Page.NextAfterIndex == INDEX_NONE);

	if (!TestTrue(TEXT("Create corrupt index fixture"), Session(TEXT("index")))) return false;
	TestTrue(TEXT("Insert index outside public cursor range"), Raw(TEXT("index"), int64(MAX_int32) + 1, Json(0, TEXT("out of range"))));
	TestFalse(TEXT("Int64 SQLite index must not wrap and revisit a prior cursor"), Store.LoadMessageSearchPage(TEXT("index"), INDEX_NONE, Page));
	if (!TestTrue(TEXT("Create noninteger index fixture"), Session(TEXT("fractional-index")))) return false;
	{
		auto BadIndex = Store.Database->PrepareStatement(TEXT("INSERT INTO chat_messages_v2(session_id,message_index,message_json) VALUES(?1,1.5,?2);"));
		TestTrue(TEXT("SQLite affinity permits the deliberately corrupt REAL index"), BadIndex.IsValid()
			&& BadIndex.SetBindingValueByIndex(1, FString(TEXT("fractional-index"))) && BadIndex.SetBindingValueByIndex(2, Json(0, TEXT("fractional")))
			&& BadIndex.Step() == ESQLitePreparedStatementStepResult::Done);
	}
	TestFalse(TEXT("REAL SQLite index cannot fabricate an integer navigation target"), Store.LoadMessageSearchPage(TEXT("fractional-index"), INDEX_NONE, Page));

	// Matcher searches recorded text only, deduplicates each original message, and
	// never needs a live provider or an image sidecar to produce a navigation target.
	FNeoStackStoredSearchPage MatchPage;
	for (int32 I = 0; I < 3; ++I)
	{
		FNeoStackStoredMessage Entry; Entry.MessageIndex = 50 + I * 4; Entry.Message = Message(I, TEXT("No prose match."));
		FACPContentBlock Tool;
		if (I == 0) { Tool.Type = EACPContentBlockType::Thought; Tool.Text = TEXT("Reasoning about NeEdLe.\r\n"); }
		else if (I == 1) { Tool.Type = EACPContentBlockType::ToolCall; Tool.ToolArguments = TEXT("{\"path\":\"Source/needle.cpp\"}"); }
		else { Tool.Type = EACPContentBlockType::ToolResult; Tool.ToolResultContent = FString::ChrN(90, TEXT('x')) + TEXT("\tneedle\n") + FString::ChrN(300, TEXT('y')); }
		Entry.Message.ContentBlocks.Add(MoveTemp(Tool));
		if (I == 2) { FACPContentBlock Duplicate; Duplicate.Text = TEXT("Another needle in this message"); Entry.Message.ContentBlocks.Add(MoveTemp(Duplicate)); }
		MatchPage.Messages.Add(MoveTemp(Entry));
	}
	MatchPage.RowsScanned = 3; MatchPage.NextAfterIndex = 58;
	const FGuid Expected = MatchPage.Messages[1].Message.MessageId;
	const auto Matches = MatchNativeHistoryPage(FNeoStackStoredSearchPage(MatchPage), TEXT("needle"), [] { return false; });
	TestTrue(TEXT("Thinking, tool arguments and tool result text are searchable"), Matches.bSuccess && Matches.Matches.Num() == 3);
	if (Matches.Matches.Num() == 3)
	{
		TestTrue(TEXT("Navigation retains stable message identity and original index"), Matches.Matches[1].MessageId == Expected && Matches.Matches[1].MessageIndex == 54);
		for (const auto& Match : Matches.Matches) TestTrue(TEXT("Snippets are bounded single-line text"), Match.Snippet.Len() <= 242 && !Match.Snippet.Contains(TEXT("\n")) && !Match.Snippet.Contains(TEXT("\r")) && !Match.Snippet.Contains(TEXT("\t")));
	}
	TestFalse(TEXT("Cancelled-before-start matcher does not report success"), MatchNativeHistoryPage(FNeoStackStoredSearchPage(MatchPage), TEXT("needle"), [] { return true; }).bSuccess);
	int32 Checks = 0;
	const auto Cancelled = MatchNativeHistoryPage(FNeoStackStoredSearchPage(MatchPage), TEXT("needle"), [&] { return ++Checks >= 3; });
	TestTrue(TEXT("Cancellation after a match drops partial results"), !Cancelled.bSuccess && Cancelled.Matches.IsEmpty());
	TestFalse(TEXT("Excessive query is rejected before matching"), MatchNativeHistoryPage(MoveTemp(MatchPage), FString::ChrN(129, TEXT('x')), [] { return false; }).bSuccess);
	return true;
}
#endif
