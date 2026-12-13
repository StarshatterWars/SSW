// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatHistorySearch.h"
#include "NativeChat/NativeChatSearchContext.h"
#include "Widgets/Layout/SBox.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "Chat/ChatStore.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NeoStackHistorySearch"
namespace NeoStackNativeChat
{
void FNativeHistorySearchSelection::Reset() { Selected.Reset(); bVerified = bChecking = bInBatch = false; }
void FNativeHistorySearchSelection::BeginQuery(bool bEmpty)
{
	if (bEmpty) { Reset(); return; }
	bVerified = bInBatch = false; bChecking = Selected.IsSet();
}
void FNativeHistorySearchSelection::BeginBatch() { bInBatch = false; bChecking = Selected.IsSet() && !bVerified; }
void FNativeHistorySearchSelection::Select(const FNativeHistorySearchMatch& Match)
{
	Selected = Match; bVerified = bInBatch = true; bChecking = false;
}
int32 FNativeHistorySearchSelection::Reconcile(const TArray<TSharedPtr<FNativeHistorySearchMatch>>& Matches, bool bComplete)
{
	if (!Selected) return INDEX_NONE;
	const int32 Index = Matches.IndexOfByPredicate([&](const auto& Match) {
		return Match && Match->MessageId == Selected->MessageId && Match->MessageIndex == Selected->MessageIndex;
	});
	if (Index != INDEX_NONE) Select(*Matches[Index]);
	else if (bComplete) bChecking = false;
	return Index;
}

FNativeHistorySearchBatch MatchNativeHistoryPage(FNeoStackStoredSearchPage&& Page, const FString& Query, TFunctionRef<bool()> Cancelled)
{
	FNativeHistorySearchBatch Out;
	Out.NextAfterIndex = Page.NextAfterIndex; Out.RowsScanned = Page.RowsScanned;
	Out.SkippedLargeRows = Page.SkippedLargeRows; Out.bHasMore = Page.bHasMore; Out.bLegacy = Page.bRequiresLegacyMigration;
	if (Query.IsEmpty() || Query.Len() > 128 || Cancelled()) return Out;
	for (const auto& Entry : Page.Messages)
	{
		if (Cancelled()) return {};
		const FString* Found = nullptr; int32 Offset = INDEX_NONE, FoundPart = INDEX_NONE; FText SourceLabel;
		for (int32 Part = 0; Part < Entry.Message.ContentBlocks.Num(); ++Part)
		{
			const auto& Block = Entry.Message.ContentBlocks[Part];
			for (const FString* Text : { &Block.Text, &Block.ToolArguments, &Block.ToolResultContent })
			{
				Offset = Text->Find(Query, ESearchCase::IgnoreCase);
				if (Offset != INDEX_NONE)
				{
					Found = Text; FoundPart = Part;
					SourceLabel = Text == &Block.ToolArguments ? LOCTEXT("Historyc8ac89685f", "Tool arguments") : Text == &Block.ToolResultContent ? LOCTEXT("Historyc6a723b947", "Tool result")
						: Block.Type == EACPContentBlockType::Thought ? LOCTEXT("Historyd08d8da0b3", "Thinking") : Block.Type == EACPContentBlockType::ToolResult ? LOCTEXT("Historyc6a723b947", "Tool result")
						: Block.Type == EACPContentBlockType::ToolCall ? LOCTEXT("Historye313188e62", "Tool call") : LOCTEXT("History723e79cd24", "Message text");
					break;
				}
			}
			if (Found) break;
		}
		if (!Found) continue;
		FNativeHistorySearchMatch Match; Match.MessageId = Entry.Message.MessageId; Match.MessageIndex = Entry.MessageIndex;
		Match.PartIndex = FoundPart; Match.SourceOffset = Offset; Match.SourceLabel = MoveTemp(SourceLabel);
		auto Context = BuildNativeSearchContext(*Found, Offset, Query.Len());
		Match.Snippet = MoveTemp(Context.Text); Match.Highlight = MoveTemp(Context.Highlight); Match.SnippetHitOffset = Context.HitOffset;
		Out.Matches.Add(MoveTemp(Match));
	}
	Out.bSuccess = true;
	return Out;
}

class SNativeHistorySearch final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeHistorySearch) {} SLATE_ARGUMENT(FNativeHistorySearchPageSource, PageSource) SLATE_EVENT(FSimpleDelegate, InvalidateReveal) SLATE_END_ARGS()
	void Construct(const FArguments& Args, FString InSessionId, FNativeHistorySearchNavigate InNavigate)
	{
		SessionId = MoveTemp(InSessionId); Navigate = MoveTemp(InNavigate);
		PageSource = Args._PageSource; InvalidateReveal = Args._InvalidateReveal;
		if (!PageSource) PageSource = [](const FString& Id, int32 After, FNeoStackStoredSearchPage& Page)
		{ return FNeoStackChatStore::Get().LoadMessageSearchPage(Id, After, Page); };
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(12)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(QueryBox, SSearchBox).DelayChangeNotificationsWhileTyping(false).Tag("NativeChat.HistorySearch.Query").HintText(LOCTEXT("Hint", "Search this chat’s saved history"))
			.OnTextChanged_Lambda([this](const FText& Value) { Change(Value.ToString()); })]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(Status, STextBlock).Tag("NativeChat.HistorySearch.Status").Text(LOCTEXT("Initial", "Search messages, thinking and recorded tool text. New live text appears after it is saved.")).Font(Style.LabelFont).AutoWrapText(true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,0,0,8)[SAssignNew(SelectedContext, SBox).Visibility(EVisibility::Collapsed)
			[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(SelectedLabel, STextBlock).Tag("NativeChat.HistorySearch.SelectedLabel").Font(Style.LabelFont).AutoWrapText(true)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,3,0,0)[SAssignNew(SelectedText, STextBlock).Tag("NativeChat.HistorySearch.SelectedContext").Font(Style.BodyFont).AutoWrapText(true)]]]
		+ SVerticalBox::Slot().FillHeight(1)[SAssignNew(List, SListView<TSharedPtr<FNativeHistorySearchMatch>>).Tag("NativeChat.HistorySearch.List").ListItemsSource(&Matches)
			.OnGenerateRow_Lambda([](TSharedPtr<FNativeHistorySearchMatch> Match, const TSharedRef<STableViewBase>& Owner)
			{ return SNew(STableRow<TSharedPtr<FNativeHistorySearchMatch>>, Owner).Tag("NativeChat.HistorySearch.Match").Padding(FMargin(6,8))
				[SNew(STextBlock).Tag("NativeChat.HistorySearch.Snippet").Text(FText::FromString(Match->Snippet)).HighlightText(FText::FromString(Match->Highlight)).Font(FNativeChatStyle::Get().BodyFont).AutoWrapText(true)]; })
			.OnSelectionChanged_Lambda([this](TSharedPtr<FNativeHistorySearchMatch> Match, ESelectInfo::Type Type)
			{
				if (bStopped || !Match || !Matches.Contains(Match) || Type == ESelectInfo::Direct) return;
				Selection.Select(*Match); RefreshSelectedContext();
				const auto KeepAlive = SharedThis(this); const auto Callback = Navigate;
				Callback.ExecuteIfBound(*Match);
			})]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag("NativeChat.HistorySearch.Refresh").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5))
			.OnClicked_Lambda([this] { Change(QueryBox->GetText().ToString()); return FReply::Handled(); })
			[SNew(STextBlock).Text(LOCTEXT("Refresh", "Search again")).Font(Style.LabelFont)]]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8,0)[SNew(SButton).Tag("NativeChat.HistorySearch.Continue").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5))
			.Visibility_Lambda([this] { return bPaused && bMore ? EVisibility::Visible : EVisibility::Collapsed; })
			.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); if (bStopped || !bPaused || !bMore) return FReply::Handled(); if (!InvalidateTarget()) return FReply::Handled(); Scope.Reset(); ++Generation; Selection.BeginBatch(); Matches.Reset(); List->ClearSelection(); List->RequestListRefresh(); RefreshSelectedContext(); SliceRows = 0; bPaused = false; bPending = true; Due = 0; Wake(); return FReply::Handled(); })
			[SNew(STextBlock).Text(LOCTEXT("Continue", "Continue searching")).Font(Style.LabelFont)]]
		+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Tag("NativeChat.HistorySearch.Stop").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(8,5))
			.IsEnabled_Lambda([this] { return bPending || Future.IsValid(); })
			.OnClicked_Lambda([this] { const auto KeepAlive = SharedThis(this); if (bStopped) return FReply::Handled(); if (!InvalidateTarget()) return FReply::Handled(); Scope.Cancel(); ++Generation; bPending = false; bPaused = true; Selection.Reconcile(Matches, true); RefreshSelectedContext(); RefreshStatus(); return FReply::Handled(); })
			[SNew(STextBlock).Text(LOCTEXT("Stop", "Stop search")).Font(Style.LabelFont)]]]]];
	}
	~SNativeHistorySearch() override { Shutdown(); }
	void SetNavigate(FNativeHistorySearchNavigate InNavigate, FSimpleDelegate InInvalidateReveal, bool bNewOwner)
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped) return;
		if (!InvalidateTarget()) return;
		Navigate = MoveTemp(InNavigate); InvalidateReveal = MoveTemp(InInvalidateReveal);
		// Rows retained by the previous owner must not invoke its replacement's
		// navigation callback. Reuse the query through the normal admission path.
		if (bNewOwner) { Selection.Reset(); Change(QueryBox->GetText().ToString()); }
	}
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; bPending = bMore = bPaused = false; Scope.Cancel(); Navigate.Unbind();
		++RevealEpoch;
		const auto Notify = InvalidateReveal; InvalidateReveal.Unbind(); Notify.ExecuteIfBound();
		if (const auto Handle = Timer.Pin()) UnRegisterActiveTimer(Handle.ToSharedRef());
		Timer.Reset(); Future = {}; Matches.Reset(); Selection.Reset(); RefreshSelectedContext(); PageSource = {};
	}
private:
	bool InvalidateTarget()
	{
		const uint64 Expected = ++RevealEpoch;
		const auto Notify = InvalidateReveal; Notify.ExecuteIfBound();
		return !bStopped && RevealEpoch == Expected;
	}
	void Change(FString Value)
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped) return;
		if (!InvalidateTarget()) return;
		Scope.Reset(); ++Generation; Query = Value.TrimStartAndEnd();
		Selection.BeginQuery(Query.IsEmpty()); Matches.Reset(); List->ClearSelection(); List->RequestListRefresh(); RefreshSelectedContext(); Cursor = INDEX_NONE; Rows = Skipped = SliceRows = 0; bMore = true; bPaused = false;
		bPending = !Query.IsEmpty() && Query.Len() <= 128; Due = FPlatformTime::Seconds() + 0.25;
		Status->SetText(Query.Len() > 128 ? LOCTEXT("Long", "Use a search of 128 characters or fewer.") : bPending ? LOCTEXT("Searching", "Searching saved history…") : LOCTEXT("Empty", "Enter text to search this chat."));
		// At most one worker envelope is retained. Rapid typing cancels it; a new
		// generation starts only after its bounded page has returned.
		if (!bPending) { Selection.Reconcile(Matches, true); RefreshSelectedContext(); }
		if (bPending || Future.IsValid()) Wake();
	}
	void RefreshSelectedContext()
	{
		if (!SelectedContext) return;
		const auto& Match = Selection.Get();
		SelectedContext->SetVisibility(Match ? EVisibility::Visible : EVisibility::Collapsed);
		if (!Match) { SelectedText->SetText(FText::GetEmpty()); SelectedText->SetHighlightText(FText::GetEmpty()); return; }
		const FText Label = !Selection.IsVerified() ? (Selection.IsChecking() ? LOCTEXT("History9025a134ff", "Rechecking the selected message…") : LOCTEXT("History79b05a25c3", "The selected message is not in these results."))
			: FText::Format(Selection.IsInBatch() ? LOCTEXT("SelectedSource", "Selected message · {Source}") : LOCTEXT("EarlierSelectedSource", "Selected message · {Source} · earlier results"), FFormatNamedArguments{{TEXT("Source"), Match->SourceLabel}});
		SelectedLabel->SetText(Label);
		SelectedText->SetVisibility(Selection.IsVerified() ? EVisibility::Visible : EVisibility::Collapsed);
		SelectedText->SetText(Selection.IsVerified() ? FText::FromString(Match->Snippet) : FText::GetEmpty());
		SelectedText->SetHighlightText(Selection.IsVerified() ? FText::FromString(Match->Highlight) : FText::GetEmpty());
	}
	void Wake() { if (!Timer.IsValid()) Timer = RegisterActiveTimer(0.05f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeHistorySearch::Poll)); }
	void RefreshStatus()
	{
        FFormatOrderedArguments Parts;
        Parts.Add(FText::Format(LOCTEXT("HistoryMatchCounts", "{Matches} matching messages · {Searched} saved messages searched"), FFormatNamedArguments{{TEXT("Matches"), Matches.Num()}, {TEXT("Searched"), Rows}}));
        if (Skipped) Parts.Add(FText::Format(LOCTEXT("SkippedLargeMessages", "{Count} large messages skipped"), FFormatNamedArguments{{TEXT("Count"), Skipped}}));
        Parts.Add(bPaused && bMore ? LOCTEXT("SearchPaused", "paused; continue to search later messages") : bMore ? LOCTEXT("SearchInProgress", "searching…") : LOCTEXT("SearchComplete", "complete"));
        Status->SetText(FText::Join(FText::AsCultureInvariant(TEXT(" · ")), Parts));
	}
	EActiveTimerReturnType Poll(double, float)
	{
		if (bStopped) { Timer.Reset(); return EActiveTimerReturnType::Stop; }
		if (Future.IsValid() && Future.IsReady())
		{
			auto Result = Future.Consume();
			if (Submitted == Generation)
			{
				if (!Result || !Result->bSuccess)
				{ bPending = false; Selection.Reconcile(Matches, true); RefreshSelectedContext(); Status->SetText(LOCTEXT("Failed", "Saved history could not be searched. Search again when ready.")); }
				else
				{
					Cursor = Result->NextAfterIndex; Rows += Result->RowsScanned; SliceRows += Result->RowsScanned; Skipped += Result->SkippedLargeRows; bMore = Result->bHasMore;
					for (auto& Match : Result->Matches) Matches.Add(MakeShared<FNativeHistorySearchMatch>(MoveTemp(Match)));
					List->RequestListRefresh();
					const int32 Restored = Selection.Reconcile(Matches, !bMore);
					if (Matches.IsValidIndex(Restored)) List->SetSelection(Matches[Restored], ESelectInfo::Direct);
					RefreshSelectedContext();
					bPaused = bMore && (Matches.Num() >= 500 || SliceRows >= 4096);
					bPending = bMore && !bPaused; RefreshStatus();
					if (Result->bLegacy) { bPending = false; Status->SetText(LOCTEXT("Legacy", "This older chat must be migrated before its saved history can be searched.")); }
				}
			}
		}
		if (bPending && !Future.IsValid() && FPlatformTime::Seconds() >= Due)
		{
			bPending = false; Submitted = Generation;
			Future = GetBackgroundJobs().Submit<FNativeHistorySearchBatch>(Scope, [Id = SessionId, Text = Query, After = Cursor, Source = PageSource](const FBackgroundJobCancellation& Cancel)
			{
				FNeoStackStoredSearchPage Page;
				if (Cancel.IsCancelled() || !Source(Id, After, Page)) return FNativeHistorySearchBatch();
				return MatchNativeHistoryPage(MoveTemp(Page), Text, [&Cancel] { return Cancel.IsCancelled(); });
			});
		}
		if (bPending || Future.IsValid()) return EActiveTimerReturnType::Continue;
		Timer.Reset(); return EActiveTimerReturnType::Stop;
	}
	FNativeHistorySearchSelection Selection;
	TSharedPtr<SBox> SelectedContext;
	TSharedPtr<STextBlock> SelectedLabel, SelectedText;
	FString SessionId, Query;
	FNativeHistorySearchNavigate Navigate;
	FSimpleDelegate InvalidateReveal;
	uint64 RevealEpoch = 0;
	FNativeHistorySearchPageSource PageSource;
	FBackgroundJobScope Scope;
	TFuture<TOptional<FNativeHistorySearchBatch>> Future;
	TArray<TSharedPtr<FNativeHistorySearchMatch>> Matches;
	TSharedPtr<SSearchBox> QueryBox;
	TSharedPtr<STextBlock> Status;
	TSharedPtr<SListView<TSharedPtr<FNativeHistorySearchMatch>>> List;
	TWeakPtr<FActiveTimerHandle> Timer;
	uint64 Generation = 0, Submitted = 0;
	int32 Cursor = INDEX_NONE, Rows = 0, Skipped = 0, SliceRows = 0;
	double Due = 0;
	bool bPending = false, bMore = false, bPaused = false, bStopped = false;
};
struct FSearchWindow { TWeakPtr<SWindow> Window; TWeakPtr<SNativeHistorySearch> View; FString SessionId; TWeakPtr<SWidget> Parent; };
namespace HistorySearchPrivate
{
static TArray<FSearchWindow> Windows;
}
static TSharedRef<SWindow> MakeHistorySearchWindow(const TSharedRef<SNativeHistorySearch>& View)
{
	const auto Window = SNew(SWindow).Title(LOCTEXT("Title", "Search saved history")).ClientSize(FVector2D(620,440)).MinWidth(420).MinHeight(280)[View];
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([Weak = TWeakPtr<SNativeHistorySearch>(View)](const TSharedRef<SWindow>&) { if (const auto Pinned = Weak.Pin()) Pinned->Shutdown(); }));
	return Window;
}
static TSharedPtr<SWindow> OpenHistorySearch(const FString& SessionId, const TSharedRef<SWidget>& Parent,
	FNativeHistorySearchNavigate Navigate, FNativeHistorySearchPageSource Source, FSimpleDelegate InvalidateReveal)
{
	if (SessionId.IsEmpty() || !FSlateApplication::IsInitialized()) return {};
	HistorySearchPrivate::Windows.RemoveAll([](const FSearchWindow& Item) { return !Item.Window.IsValid(); });
	for (auto& Item : HistorySearchPrivate::Windows) if (Item.SessionId == SessionId)
	{
		const bool bNewOwner = Item.Parent.Pin() != Parent;
		Item.Parent = Parent;
		if (const auto View = Item.View.Pin())
		{
			View->SetNavigate(MoveTemp(Navigate), MoveTemp(InvalidateReveal), bNewOwner);
			const auto Window = Item.Window.Pin();
			const auto NativeParent = FSlateApplication::Get().FindWidgetWindow(Parent);
			if (Window && NativeParent && Window->GetParentWindow() != NativeParent)
			{
				// A logical owner change cannot move an OS child window. Retain the
				// query/view in a new native child before the old parent can close it.
				Window->SetOnWindowClosed(FOnWindowClosed());
				Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow();
				const auto Replacement = MakeHistorySearchWindow(View.ToSharedRef());
				Item.Window = Replacement;
				ShowNativePreviewWindow(Replacement, Parent); return Replacement;
			}
		}
		if (const auto Window = Item.Window.Pin()) { Window->BringToFront(); return Window; }
		return {};
	}
	if (HistorySearchPrivate::Windows.Num() >= 2) return {};
	const auto View = SNew(SNativeHistorySearch, SessionId, MoveTemp(Navigate)).PageSource(MoveTemp(Source)).InvalidateReveal(MoveTemp(InvalidateReveal));
	const auto Window = MakeHistorySearchWindow(View);
	HistorySearchPrivate::Windows.Add({Window, View, SessionId, Parent}); ShowNativePreviewWindow(Window, Parent);
	return Window;
}
void OpenNativeHistorySearch(const FString& SessionId, const TSharedRef<SWidget>& Parent, FNativeHistorySearchNavigate Navigate, FSimpleDelegate InvalidateReveal)
{ OpenHistorySearch(SessionId, Parent, MoveTemp(Navigate), {}, MoveTemp(InvalidateReveal)); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedPtr<SWindow> OpenNativeHistorySearchForTest(const FString& SessionId, const TSharedRef<SWidget>& Parent,
	FNativeHistorySearchNavigate Navigate, FNativeHistorySearchPageSource Source, FSimpleDelegate InvalidateReveal)
{
	if (!Source) return {};
	return OpenHistorySearch(SessionId, Parent, MoveTemp(Navigate), MoveTemp(Source), MoveTemp(InvalidateReveal));
}
TArray<TSharedPtr<SWindow>> GetNativeHistorySearchWindowsForTest()
{
	TArray<TSharedPtr<SWindow>> Result;
	for (const auto& Item : HistorySearchPrivate::Windows) if (auto Window = Item.Window.Pin()) Result.Add(MoveTemp(Window));
	return Result;
}
#endif
void ShutdownNativeHistorySearchForOwner(const SWidget* Owner)
{
	for (int32 I = HistorySearchPrivate::Windows.Num() - 1; I >= 0; --I)
	{
		if (HistorySearchPrivate::Windows[I].Parent.IsValid() && HistorySearchPrivate::Windows[I].Parent.Pin().Get() != Owner) continue;
		const FSearchWindow Item = HistorySearchPrivate::Windows[I]; HistorySearchPrivate::Windows.RemoveAt(I);
		if (const auto View = Item.View.Pin()) View->Shutdown();
		if (const auto Window = Item.Window.Pin()) { Window->SetOnWindowClosed(FOnWindowClosed()); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
	}
}
void ShutdownNativeHistorySearch()
{
	auto Closing = MoveTemp(HistorySearchPrivate::Windows); HistorySearchPrivate::Windows.Reset();
	for (const auto& Item : Closing)
	{
		if (const auto View = Item.View.Pin()) View->Shutdown();
		if (const auto Window = Item.Window.Pin()) { Window->SetOnWindowClosed(FOnWindowClosed()); Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
	}
}
}
#undef LOCTEXT_NAMESPACE
