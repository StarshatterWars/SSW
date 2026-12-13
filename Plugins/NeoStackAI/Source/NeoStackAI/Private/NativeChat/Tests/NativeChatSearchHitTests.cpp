// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatSearchContext.h"
#include "NativeChat/NativeChatHistorySearch.h"
#include "NativeChat/NativeChatLoadedSearch.h"
#include "Chat/ChatStore.h"
#include "Misc/AutomationTest.h"

namespace SearchHitTestsPrivate
{
constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSearchHitContextTest, "NeoStack.NativeChat.Search.HitContext", SearchHitTestsPrivate::Flags)
bool FNativeSearchHitContextTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Source = FString::ChrN(90, TEXT('x')) + TEXT("NeEdLe\n<literal>") + FString::ChrN(500, TEXT('y'));
	const auto Context = BuildNativeSearchContext(Source, 90, 6);
	TestTrue(TEXT("Context has bounded surrounding text and exact highlighted source case"), Context.Text.Len() <= 242 && Context.Highlight == TEXT("NeEdLe"));
	TestEqual(TEXT("Context offset addresses the same matched bytes after display normalization"), Context.Text.Mid(Context.HitOffset, 6), Context.Highlight);
	TestTrue(TEXT("Presentation leaves the original assistant source unchanged"), Source.Mid(90, 16) == TEXT("NeEdLe\n<literal>"));
	const auto Whitespace = BuildNativeSearchContext(Source, 90, 8);
	TestTrue(TEXT("Whitespace normalization preserves the selected range length"), Whitespace.Highlight == TEXT("NeEdLe <") && Whitespace.Text.Mid(Whitespace.HitOffset, 8) == Whitespace.Highlight);
	TestTrue(TEXT("Out-of-source and over-limit hit ranges cannot decorate unrelated text"), BuildNativeSearchContext(Source, Source.Len(), 1).Text.IsEmpty()
		&& BuildNativeSearchContext(Source, -1, 2).Text.IsEmpty() && BuildNativeSearchContext(Source, 0, 129).Text.IsEmpty());
	FString Unicode = FString::ChrN(75, TEXT('x')); Unicode[26] = TCHAR(0xD83D); Unicode[27] = TCHAR(0xDE03); Unicode += TEXT("needle") + FString::ChrN(300, TEXT('y'));
	const auto Wide = BuildNativeSearchContext(Unicode, 75, 6);
	TestTrue(TEXT("Context boundary preserves a UTF-16 pair while keeping hit offsets exact"), Wide.Text.Len() <= 242 && Wide.Text[1] == TCHAR(0xD83D)
		&& Wide.Text[2] == TCHAR(0xDE03) && Wide.Text.Mid(Wide.HitOffset, 6) == TEXT("needle"));
	FNeoStackStoredSearchPage Page;
	auto& Entry = Page.Messages.AddDefaulted_GetRef(); Entry.MessageIndex = 7; Entry.Message.MessageId = FGuid::NewGuid();
	FACPContentBlock Prose; Prose.Text = TEXT("No match here."); Entry.Message.ContentBlocks.Add(Prose);
	FACPContentBlock Tool; Tool.Type = EACPContentBlockType::ToolResult; Tool.ToolResultContent = Source; Entry.Message.ContentBlocks.Add(Tool);
	const auto Saved = MatchNativeHistoryPage(MoveTemp(Page), TEXT("needle"), [] { return false; });
	if (TestEqual(TEXT("One canonical tool-result message matches"), Saved.Matches.Num(), 1))
	{
		const auto& Match = Saved.Matches[0];
		TestTrue(TEXT("Saved result retains the source part/offset and concrete source label"), Match.PartIndex == 1 && Match.SourceOffset == 90 && Match.SourceLabel.ToString() == TEXT("Tool result"));
		TestEqual(TEXT("Saved highlight addresses its bounded snippet"), Match.Snippet.Mid(Match.SnippetHitOffset, Match.Highlight.Len()), Match.Highlight);
	}
	const FGuid Id = FGuid::NewGuid();
	const auto Loaded = SearchLoadedChunks({{Id, 5, 2, 0, TEXT("prefix nee")}, {Id, 5, 2, 10, TEXT("dle suffix")}}, TEXT("needle"), [] { return false; });
	if (TestEqual(TEXT("Loaded hit can span a capture chunk boundary"), Loaded.Matches.Num(), 1))
	{
		const auto& Match = Loaded.Matches[0];
		TestTrue(TEXT("Loaded context includes the entire cross-chunk hit at its immutable source offset"), Match.Offset == 7
			&& Match.Context.Highlight == TEXT("needle") && Match.Context.Text.Mid(Match.Context.HitOffset, 6) == TEXT("needle"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeSearchHitRetentionTest, "NeoStack.NativeChat.Search.HitRetention", SearchHitTestsPrivate::Flags)
bool FNativeSearchHitRetentionTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FNativeHistorySearchMatch Original; Original.MessageId = FGuid::NewGuid(); Original.MessageIndex = 42;
	Original.Snippet = TEXT("old selected context"); Original.Highlight = TEXT("selected");
	FNativeHistorySearchSelection Selection; Selection.Select(Original); Selection.BeginBatch();
	TestTrue(TEXT("Discarding a bounded result page retains one verified selected context"), Selection.Get().IsSet() && Selection.IsVerified() && !Selection.IsInBatch());
	auto Other = MakeShared<FNativeHistorySearchMatch>(); Other->MessageId = FGuid::NewGuid(); Other->MessageIndex = 99;
	TestEqual(TEXT("A later page does not silently replace the selected message"), Selection.Reconcile({Other}, true), INDEX_NONE);
	TestEqual(TEXT("Selected identity remains available outside the current batch"), Selection.Get()->MessageId, Original.MessageId);
	Selection.BeginQuery(false);
	TestTrue(TEXT("Typing immediately invalidates old highlighted context while retaining its identity"), !Selection.IsVerified() && Selection.IsChecking());
	auto Alias = MakeShared<FNativeHistorySearchMatch>(Original); Alias->MessageIndex = 43;
	TestEqual(TEXT("GUID at a different original index is not the selected saved hit"), Selection.Reconcile({Alias}, false), INDEX_NONE);
	TestTrue(TEXT("Partial pages continue revalidating without exposing stale context"), Selection.IsChecking() && !Selection.IsVerified());
	auto Fresh = MakeShared<FNativeHistorySearchMatch>(Original); Fresh->Snippet = TEXT("fresh narrowed context"); Fresh->Highlight = TEXT("narrowed");
	TestEqual(TEXT("Fresh selected identity can move to a new result-list position"), Selection.Reconcile({Other, Alias, Fresh}, true), 2);
	TestTrue(TEXT("Only fresh highlighted content is installed"), Selection.IsVerified() && Selection.IsInBatch()
		&& Selection.Get()->Snippet == Fresh->Snippet && Selection.Get()->Highlight == Fresh->Highlight);
	Selection.BeginQuery(false); Selection.Reconcile({Other}, true);
	TestTrue(TEXT("No-match completion does not call old context verified"), !Selection.IsVerified() && !Selection.IsChecking());
	Selection.BeginQuery(true); TestFalse(TEXT("Clearing the query releases the retained hit"), Selection.Get().IsSet());
	FLoadedSearchMatch Anchor; Anchor.MessageId = Original.MessageId; Anchor.PartIndex = 3; Anchor.Offset = 40; Anchor.Revision = 1;
	FLoadedSearchMatch Updated = Anchor; Updated.Revision = 2; Updated.Context.Highlight = TEXT("fresh");
	FLoadedSearchMatch Different = Updated; Different.Offset = 41;
	TestEqual(TEXT("A newly matched revision restores the same exact source location, not its old result index"), FindRetainedLoadedSearchMatch({Different, Updated}, Anchor), 1);
	Different = Updated; Different.PartIndex = 4;
	TestEqual(TEXT("Adjacent content parts cannot steal the selected occurrence"), FindRetainedLoadedSearchMatch({Different}, Anchor), INDEX_NONE);
	Different = Updated; Different.MessageId = FGuid::NewGuid();
	TestEqual(TEXT("Another message at the same character offset is a different hit"), FindRetainedLoadedSearchMatch({Different}, Anchor), INDEX_NONE);
	return true;
}
#endif
