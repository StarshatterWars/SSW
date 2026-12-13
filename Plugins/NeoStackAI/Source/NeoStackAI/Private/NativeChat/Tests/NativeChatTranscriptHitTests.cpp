// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/EngineVersionComparison.h"
#include "NativeChat/NativeChatTranscriptHit.h"
#include "NativeChat/NativeChatLoadedSearch.h"
#include "NativeChat/NativeChatMarkdown.h"
#include "Framework/Text/ISlateLineHighlighter.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Misc/AutomationTest.h"
#include "Styling/AppStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/SMultiLineEditableText.h"
namespace
{
FACPChatMessage HitSource(const FString& Text)
{
	FACPChatMessage Message; Message.MessageId = FGuid::NewGuid(); Message.Role = EACPMessageRole::Assistant;
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = Text; Message.ContentBlocks.Add(MoveTemp(Part)); return Message;
}
class FOtherHighlight final : public ISlateLineHighlighter
{
public:
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	int32 OnPaint(const FPaintArgs&, const FTextLayout::FLineView&, const float, const float,
		const FTextBlockStyle&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32 Layer,
		const FWidgetStyle&, bool) const override { return Layer; }
#else
	int32 OnPaint(const FPaintArgs&, const FTextLayout::FLineView&, const FVector2D, const float,
		const FTextBlockStyle&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32 Layer,
		const FWidgetStyle&, bool) const override { return Layer; }
#endif
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptHitOwnershipTest, "NeoStack.NativeChat.Search.TranscriptHitOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptHitOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; auto Message = HitSource(TEXT("A literal needle with original identity."));
	Document.UpdateMessage(Message, 7); const auto Row = Document.GetMessageBlocks(Message.MessageId)[0];
	FString Session = TEXT("Exact-Session"); uint64 Page = 3;
	const auto State = MakeShared<FNativeTranscriptHitState>([&](const FNativeTranscriptHitIdentity& Id)
	{ return Session.Equals(Id.SessionId, ESearchCase::CaseSensitive) && Page == Id.Page && Document.MessageRevision(Id.RowId.MessageId) == Id.MessageRevision; });
	const FNativeTranscriptHitIdentity Identity{Session, Page, 7, Row->Id, Row->TextRevision};
	TestTrue(TEXT("Exact bounded source range validates without copying the message"), NativeTranscriptHitSourceMatches(Document.GetParts(Message.MessageId)[0], 10, TEXT("needle")));
	TestFalse(TEXT("A coincident substring at the wrong source offset is rejected"), NativeTranscriptHitSourceMatches(Document.GetParts(Message.MessageId)[0], 0, TEXT("needle")));
	TestFalse(TEXT("Source case variants are not accepted as the original match"), NativeTranscriptHitSourceMatches(Document.GetParts(Message.MessageId)[0], 10, TEXT("Needle")));
	TestFalse(TEXT("Overflowing offset is rejected"), NativeTranscriptHitSourceMatches(Document.GetParts(Message.MessageId)[0], MAX_int32, TEXT("needle")));
	TestTrue(TEXT("Current row admits a hint"), State->Show(Identity, Row, TEXT("needle")));
	TestTrue(TEXT("Only exact row object receives the accent"), State->Matches(Row));
	auto Alias = MakeShared<FTranscriptBlock>(); Alias->Id = Row->Id; Alias->TextRevision = Row->TextRevision;
	TestFalse(TEXT("Coincident IDs on a replaced row cannot retain the old decoration"), State->Matches(Alias));
	Session = TEXT("exact-session"); TestFalse(TEXT("Session identity remains case sensitive"), State->Matches(Row));
	Session = Identity.SessionId; ++Page; TestFalse(TEXT("Page navigation invalidates without inspecting source"), State->Matches(Row));
	Page = Identity.Page; ++Row->TextRevision; TestFalse(TEXT("Changed row text invalidates the old run"), State->Matches(Row)); --Row->TextRevision;
	Message.ContentBlocks[0].Text += TEXT(" Streamed suffix."); Document.UpdateMessage(Message, 8);
	TestFalse(TEXT("A source revision change cannot retain a search result"), State->Matches(Row));
	TestFalse(TEXT("Old result cannot be readmitted after a stream update"), State->Show(Identity, Row, TEXT("needle")));
	FNativeTranscriptHitIdentity Fresh{Session, Page, 8, Row->Id, Row->TextRevision};
	TestFalse(TEXT("Unbounded query cannot be retained"), State->Show(Fresh, Row, FString::ChrN(129, TEXT('x'))));
	TestTrue(TEXT("Folded or unmappable targets can explicitly use an accent only"), State->Show(Fresh, Row, {}));
	State->Clear(); TestFalse(TEXT("New query/cancel synchronously clears the target"), State->Matches(Row));
	State->Shutdown(); TestFalse(TEXT("Retained callback cannot restart a stopped owner"), State->Show(Fresh, Row, TEXT("needle")));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptHitSourceOwnershipTest, "NeoStack.NativeChat.Search.TranscriptHitSourceOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptHitSourceOwnershipTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; const auto Message = HitSource(TEXT("A matching needle.")); Document.UpdateMessage(Message, 1);
	const auto Row = Document.GetMessageBlocks(Message.MessageId)[0];
	const auto State = MakeShared<FNativeTranscriptHitState>([](const FNativeTranscriptHitIdentity&) { return true; });
	const FGuid Loaded = FGuid::NewGuid(), Saved = FGuid::NewGuid();
	for (const bool SavedLast : {false, true})
	{
		const FGuid Old = SavedLast ? Loaded : Saved, Current = SavedLast ? Saved : Loaded;
		State->Show({TEXT("exact-session"), 1, 1, Row->Id, Row->TextRevision, Old}, Row, TEXT("needle"));
		State->Show({TEXT("exact-session"), 1, 1, Row->Id, Row->TextRevision, Current}, Row, TEXT("needle"));
		const uint64 Generation = State->GetGeneration();
		State->ClearForOwner(Old); State->ClearForOwner(FGuid());
		TestTrue(TEXT("Earlier search completion/close cannot clear the newer source's exact target"), State->Matches(Row));
		TestEqual(TEXT("Unowned cancellation does not replace expiry generation"), State->GetGeneration(), Generation);
		State->ClearForOwner(Current); TestFalse(TEXT("The owning search can retire its own target"), State->Matches(Row));
	}
	State->Show({TEXT("exact-session"), 1, 1, Row->Id, Row->TextRevision, Saved}, Row, TEXT("needle"));
	State->Clear(); TestFalse(TEXT("True page/view retirement still clears any source"), State->Matches(Row));
	State->Shutdown(); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptHitReentryTest, "NeoStack.NativeChat.Search.TranscriptHitReentry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptHitReentryTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; const auto Message = HitSource(TEXT("An exact needle target."));
	Document.UpdateMessage(Message, 1); const auto Row = Document.GetMessageBlocks(Message.MessageId)[0];
	const FNativeTranscriptHitIdentity Identity{TEXT("owned-reentry"), 1, 1, Row->Id, Row->TextRevision};
	TSharedPtr<FNativeTranscriptHitState> State;
	bool RetireOnValidate = false;
	State = MakeShared<FNativeTranscriptHitState>([&](const FNativeTranscriptHitIdentity& Observed)
	{
		if (RetireOnValidate) { RetireOnValidate = false; State->Shutdown(); }
		return Observed.SessionId.Equals(Identity.SessionId, ESearchCase::CaseSensitive);
	});
	RetireOnValidate = true;
	TestFalse(TEXT("Validation cannot resurrect an owner retired synchronously"), State->Show(Identity, Row, TEXT("needle")));
	TestFalse(TEXT("Stopped validation leaves no active target"), State->Matches(Row));
	State = MakeShared<FNativeTranscriptHitState>([](const FNativeTranscriptHitIdentity&) { return true; });
	TestTrue(TEXT("Initial target is active"), State->Show(Identity, Row, TEXT("needle")));
	bool ReplaceOnClear = true;
	State->Changed.AddLambda([&]
	{
		if (ReplaceOnClear) { ReplaceOnClear = false; State->Show(Identity, Row, TEXT("target")); }
	});
	TestFalse(TEXT("An older Show cannot overwrite a newer target created by Clear notification"), State->Show(Identity, Row, TEXT("needle")));
	TestEqual(TEXT("The newer target keeps its literal"), State->GetLiteral(), FString(TEXT("target")));
	State->Changed.Clear(); State->Shutdown();
	bool RetireOnMatch = false;
	State = MakeShared<FNativeTranscriptHitState>([&](const FNativeTranscriptHitIdentity&)
	{ if (RetireOnMatch) { RetireOnMatch = false; State->Clear(); } return true; });
	TestTrue(TEXT("Fresh target can be admitted"), State->Show(Identity, Row, TEXT("needle")));
	RetireOnMatch = true;
	TestFalse(TEXT("Paint admission rejects a target cleared by its predicate"), State->Matches(Row));
	State->Shutdown();
	// The real loaded search cancellation hook may synchronously close its
	// owner. Opening must not leave capture/wake work behind after that close.
	TWeakPtr<SWidget> SearchWeak; bool CloseOnInvalidation = true;
	FLoadedSearchCallbacks Callbacks;
	Callbacks.Owner = [] { return FString(TEXT("owned-search")); };
	Callbacks.Begin = [](FLoadedSearchCapture& Capture) { Capture.Begin({}); };
	Callbacks.Advance = [](FLoadedSearchCapture&) { return true; };
	Callbacks.InvalidateReveal = FSimpleDelegate::CreateLambda([&]
	{
		if (CloseOnInvalidation) { CloseOnInvalidation = false; if (auto Search = SearchWeak.Pin()) CloseNativeLoadedSearch(Search.ToSharedRef(), false); }
	});
	const auto Search = BuildNativeLoadedSearch(MoveTemp(Callbacks)); SearchWeak = Search;
	OpenNativeLoadedSearch(Search);
	TestFalse(TEXT("Reentrant invalidation keeps the real search closed"), IsNativeLoadedSearchOpen(Search));
	TestEqual(TEXT("Reentrant close never begins source acquisition"), NativeLoadedSearchCaptureStartsForTest(Search), 0);
	ShutdownNativeLoadedSearchWidget(Search);
	TestFalse(TEXT("Retired real search retains no active work"), NativeLoadedSearchHasWorkForTest(Search));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeTranscriptHitLayoutTest, "NeoStack.NativeChat.Search.TranscriptHitLayoutOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeTranscriptHitLayoutTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	FTranscriptDocument Document; const auto Message = HitSource(TEXT("First line\nA needle in the second line."));
	Document.UpdateMessage(Message, 1); const auto Row = Document.GetMessageBlocks(Message.MessageId)[0];
	const auto State = MakeShared<FNativeTranscriptHitState>([](const FNativeTranscriptHitIdentity&) { return true; });
	const FNativeTranscriptHitIdentity Identity{TEXT("owned-layout"), 1, 1, Row->Id, Row->TextRevision};
	const auto Holder = MakeShared<FNativeTranscriptHitLayout>(); Holder->DisplayedRevision = Row->TextRevision;
	auto Text = SNew(SMultiLineEditableText).IsReadOnly(true).Text(FText::FromString(Row->CopyBlockText())).CreateSlateTextLayout(Holder->Factory());
	auto Decorator = DecorateNativeTranscriptHit(Text, Row, State, Holder);
	const auto Other = MakeShared<FOtherHighlight>();
	const FTextLineHighlight Selection(0, FTextRange(0, 5), -10, Other);
	{
		const auto Layout = Holder->Layout.Pin();
		if (!TestTrue(TEXT("Factory captures the actual editable layout"), Layout.IsValid())) { State->Shutdown(); return false; }
		Layout->AddLineHighlight(Selection);
		TestTrue(TEXT("Current unique literal receives a line highlight"), State->Show(Identity, Row, TEXT("needle")));
		TestEqual(TEXT("Hint is attached to the matching second line"), Layout->GetLineModels()[1].LineHighlights.Num(), 1);
		TestTrue(TEXT("Other highlight identity remains unchanged"), Layout->GetLineModels()[0].LineHighlights.Contains(Selection));
		State->Clear();
		TestEqual(TEXT("Only our second-line highlight is removed"), Layout->GetLineModels()[1].LineHighlights.Num(), 0);
		TestTrue(TEXT("Selection highlight survives hint retirement"), Layout->GetLineModels()[0].LineHighlights.Contains(Selection));
		Holder->DisplayedRevision = 0; State->Show(Identity, Row, TEXT("needle"));
		TestEqual(TEXT("A selection-frozen layout cannot borrow newer source ranges"), NativeTranscriptHitRangeCountForTest(Decorator), 0);
		Holder->DisplayedRevision = Row->TextRevision; State->Show(Identity, Row, TEXT("needle"));
		TestEqual(TEXT("Exact rendered revision restores the supported literal hint"), NativeTranscriptHitRangeCountForTest(Decorator), 1);
		Text->SetText(FText::FromString(TEXT("Short replacement")));
		State->Clear(); // The old second line no longer exists. Must not assert or touch other runs.
		TestEqual(TEXT("Shrinking the actual layout safely retires its old range"), Layout->GetLineModels().Num(), 1);
	}
	State->Shutdown();
	const auto Owner = SNew(SBox);
	const auto Layout = FSlateTextLayout::Create(&Owner.Get(), FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"));
	FNativeMarkdownMarshaller Markdown(false); FString Raw;
	Markdown.SetText(TEXT("A **needle** and a link."), *Layout);
	TestTrue(TEXT("A unique literal in rendered emphasis can be highlighted"), FindNativeTranscriptHitRange(*Layout, TEXT("needle")).IsSet());
	Markdown.GetText(Raw, *Layout); TestEqual(TEXT("Highlight lookup never changes Markdown copy source"), Raw, FString(TEXT("A **needle** and a link.")));
	Markdown.SetText(TEXT("A needle and another needle."), *Layout);
	TestFalse(TEXT("Ambiguous display matches use only the row accent"), FindNativeTranscriptHitRange(*Layout, TEXT("needle")).IsSet());
	Markdown.SetText(TEXT("[Reference](https://example.com/needle)"), *Layout);
	TestFalse(TEXT("Hidden link destinations cannot pretend to be visible text"), FindNativeTranscriptHitRange(*Layout, TEXT("needle")).IsSet());
	Markdown.SetText(FString::ChrN(TranscriptBlockCharacters + 1, TEXT('x')) + TEXT("needle"), *Layout);
	TestFalse(TEXT("Range lookup is bounded by one existing text row"), FindNativeTranscriptHitRange(*Layout, TEXT("needle")).IsSet());
	return true;
}
#endif
