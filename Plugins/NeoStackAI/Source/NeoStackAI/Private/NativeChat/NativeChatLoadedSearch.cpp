// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatLoadedSearch.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Containers/Ticker.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatLoadedSearch"

namespace NeoStackNativeChat
{
void FLoadedSearchCapture::Begin(const TArray<FGuid>& Messages)
{
	// A reset must first transfer captured source to the retirement owner.
	check(Chunks.IsEmpty());
	*this = FLoadedSearchCapture();
	const int32 Count = FMath::Min(Messages.Num(), 200);
	Ids.Append(Messages.GetData(), Count);
	Revisions.Init(MAX_uint64, Count);
	bLimited = Messages.Num() > Count;
	Chunks.Reserve(64);
}
bool FLoadedSearchCapture::Advance(const FTranscriptDocument& Document)
{
	if (bChanged) return true;
	int32 Budget = 32 * 1024, Metadata = 32;
	while (Metadata-- > 0)
	{
		if (bValidating)
		{
			if (Validation >= Message) return true;
			if (Revisions[Validation] != MAX_uint64 && Document.MessageRevision(Ids[Validation]) != Revisions[Validation])
			{ bChanged = true; return true; }
			++Validation;
			continue;
		}
		if (Message >= Ids.Num() || Characters >= SearchCharacterLimit || Visits >= 4096)
		{
			bLimited |= Message < Ids.Num();
			// Include the partially copied current message in final validation.
			if (Message < Ids.Num() && Revisions[Message] != MAX_uint64) ++Message;
			bValidating = true;
			continue;
		}
		const FGuid Id = Ids[Message];
		const uint64 Revision = Document.MessageRevision(Id);
		if (Revisions[Message] == MAX_uint64) Revisions[Message] = Revision;
		if (Revision != Revisions[Message]) { bChanged = true; return true; }
		const auto& Parts = Document.GetParts(Id);
		if (Part >= Parts.Num()) { ++Message; Part = Offset = 0; continue; }
		const FString& Source = Parts[Part].Source;
		if (Offset >= Source.Len()) { ++Part; Offset = 0; ++Visits; continue; }
		const int32 Count = FMath::Min3(Budget, Source.Len() - Offset, SearchCharacterLimit - Characters);
		FLoadedSearchChunk& Chunk = Chunks.AddDefaulted_GetRef();
		Chunk.MessageId = Id; Chunk.Revision = Revision; Chunk.PartIndex = Part; Chunk.Offset = Offset;
		Chunk.Text = Source.Mid(Offset, Count);
		Offset += Count; Characters += Count; Budget -= Count;
		if (Budget == 0) return false;
	}
	return false;
}
int32 FindRetainedLoadedSearchMatch(const TArray<FLoadedSearchMatch>& Matches, const FLoadedSearchMatch& Anchor)
{
	return Matches.IndexOfByPredicate([&](const FLoadedSearchMatch& Match) {
		return Match.MessageId == Anchor.MessageId && Match.PartIndex == Anchor.PartIndex && Match.Offset == Anchor.Offset;
	});
}
FLoadedSearchResult SearchLoadedChunks(const TArray<FLoadedSearchChunk>& Chunks, const FString& Query,
	TFunctionRef<bool()> IsCancelled)
{
	FLoadedSearchResult Result;
	if (Query.IsEmpty() || Query.Len() > SearchQueryLimit) return Result;
	FString Tail;
	FGuid PreviousId;
	int32 PreviousPart = INDEX_NONE, NextOffset = 0, NextEligibleOffset = 0;
	for (const auto& Chunk : Chunks)
	{
		if (IsCancelled()) return {};
		if (Chunk.MessageId != PreviousId || Chunk.PartIndex != PreviousPart || Chunk.Offset != NextOffset) { Tail.Reset(); NextEligibleOffset = Chunk.Offset; }
		const int32 Prefix = Tail.Len();
		FString Text = Tail + Chunk.Text;
		int32 At = FMath::Max(0, NextEligibleOffset - (Chunk.Offset - Prefix));
		while (At < Text.Len())
		{
			if (IsCancelled()) return {};
			const int32 Found = Text.Find(Query, ESearchCase::IgnoreCase, ESearchDir::FromStart, At);
			if (Found == INDEX_NONE) break;
			if (Found + Query.Len() > Prefix)
			{
				auto& Match = Result.Matches.AddDefaulted_GetRef();
				Match.MessageId = Chunk.MessageId; Match.Revision = Chunk.Revision; Match.PartIndex = Chunk.PartIndex; Match.Offset = Chunk.Offset - Prefix + Found;
				Match.Context = BuildNativeSearchContext(Text, Found, Query.Len());
				if (Result.Matches.Num() == SearchResultLimit) { Result.bLimited = true; return Result; }
			}
			At = Found + Query.Len();
			NextEligibleOffset = Chunk.Offset - Prefix + At;
		}
		Tail = Text.Right(FMath::Min(Query.Len() - 1, Text.Len()));
		PreviousId = Chunk.MessageId; PreviousPart = Chunk.PartIndex; NextOffset = Chunk.Offset + Chunk.Text.Len();
	}
	return Result;
}

FLoadedSearchRetirement::~FLoadedSearchRetirement()
{
	check(Retired.IsEmpty());
}
bool FLoadedSearchRetirement::Acquire()
{
	check(IsInGameThread());
	Tick();
	if (bStopped || !Jobs.IsRunning() || Occupied >= 2) return false;
	++Occupied;
	return true;
}
void FLoadedSearchRetirement::Retire(TSharedPtr<FLoadedSearchPayload, ESPMode::ThreadSafe> Payload,
	TFuture<TOptional<FLoadedSearchResult>>&& Original)
{
	check(IsInGameThread());
	check(!bStopped && Occupied > 0);
	auto Entry = MakeUnique<FEntry>();
	Entry->Payload = MoveTemp(Payload);
	Entry->Original = MoveTemp(Original);
	Retired.Add(MoveTemp(Entry));
}
void FLoadedSearchRetirement::Tick()
{
	check(IsInGameThread());
	if (bStopped) return;
	for (int32 Index = Retired.Num() - 1; Index >= 0; --Index)
	{
		auto& Entry = *Retired[Index];
		if (Entry.Original.IsValid())
		{
			if (!Entry.Original.IsReady()) continue;
			Entry.Original.Consume();
			Entry.Original = {};
		}
		if (Entry.Disposal.IsValid())
		{
			if (!Entry.Disposal.IsReady()) continue;
			auto Disposed = Entry.Disposal.Consume();
			Entry.Disposal = {};
			if (Disposed.IsSet()) { Retired.RemoveAtSwap(Index); --Occupied; continue; }
		}
		// Only inspect payload after the original and any disposal worker finish.
		if (!Entry.Payload || Entry.Payload->Chunks.IsEmpty())
		{ Retired.RemoveAtSwap(Index); --Occupied; continue; }
		Entry.Disposal = Jobs.Submit<bool>(DisposalScope,
			[Payload = Entry.Payload](const FBackgroundJobCancellation&)
			{ Payload->Chunks.Reset(); return true; });
	}
}
void FLoadedSearchRetirement::Shutdown()
{
	check(IsInGameThread());
	if (bStopped) return;
	check(!Jobs.IsRunning());
	bStopped = true; DisposalScope.Cancel(); Retired.Reset(); Occupied = 0;
}
namespace
{
FLoadedSearchRetirement& SearchRetirement()
{
	static FLoadedSearchRetirement Owner(GetBackgroundJobs()); return Owner;
}
FTSTicker::FDelegateHandle RetirementTicker;
double RetirementDeadline = 0;
void WakeSearchRetirement()
{
	RetirementDeadline = FPlatformTime::Seconds() + 10;
	if (RetirementTicker.IsValid()) return;
	RetirementTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		SearchRetirement().Tick();
		if (!SearchRetirement().Pending() || FPlatformTime::Seconds() >= RetirementDeadline || !GetBackgroundJobs().IsRunning())
		{ RetirementTicker.Reset(); return false; }
		return true;
	}), 0.05f);
}
}
void ShutdownNativeLoadedSearchRetirement()
{
	if (RetirementTicker.IsValid()) FTSTicker::RemoveTicker(RetirementTicker);
	RetirementTicker.Reset(); SearchRetirement().Shutdown();
}

class SNativeLoadedSearch final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeLoadedSearch) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FLoadedSearchCallbacks InCallbacks)
	{
		Callbacks = MoveTemp(InCallbacks);
		SetVisibility(EVisibility::Collapsed);
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot.Padding(FMargin(8, 4))
		[SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)
				[SAssignNew(Input, SSearchBox).Tag("NativeChat.LoadedSearch.Query")
					// Own the only debounce below: an edit must cancel stale matches
					// immediately, before Enter can flush SSearchBox's delayed change.
					.DelayChangeNotificationsWhileTyping(false)
					.HintText(LOCTEXT("FindInLoadedText61e1e1", "Find in loaded text"))
					.OnTextChanged_Lambda([this](const FText&) { Start(false); })
					.OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type Type) { Committed(Type); })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("\u2039"), [this] { Navigate(-1); })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("\u203a"), [this] { Navigate(1); })]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("\u00d7"), [this] { Close(true); })]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Text_Lambda([this] { return Status; }).Font(Style.LabelFont).AutoWrapText(false).WrapTextAt(190)]
				+ SHorizontalBox::Slot().AutoWidth()[Button(TEXT("Refresh"), [this] { Start(); })]]
			+ SVerticalBox::Slot().AutoHeight().Padding(0,3)
			[SAssignNew(SelectedContext, STextBlock).Tag("NativeChat.LoadedSearch.SelectedContext")
				.Font(Style.BodyFont).AutoWrapText(true).Visibility(EVisibility::Collapsed)]];
	}
	~SNativeLoadedSearch() override { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true;
		bOpen = false;
		Stop();
		Wake.Stop();
		PreviousFocus.Reset(); Anchor.Reset(); SelectionOwner.Reset();
		SetVisibility(EVisibility::Collapsed);
	}
	bool IsOpen() const { return bOpen; }
	int32 MatchSelection() const { return Selected; }
	int32 MatchCount() const { return Result.Matches.Num(); }
#if WITH_DEV_AUTOMATION_TESTS
	int32 CaptureStarts() const { return TestCaptureStarts; }
	void LateNavigateForTest() { Committed(ETextCommit::OnEnter); Navigate(1); }
	bool HasPendingWakeForTest() const { return Wake.IsPending() || Timer.IsValid(); }
#endif
	void Open()
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped) return;
		if (!bOpen) PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		bOpen = true; SetVisibility(EVisibility::Visible);
		FSlateApplication::Get().SetKeyboardFocus(Input, EFocusCause::SetDirectly);
		Start(); if (bOpen && !bStopped) Wake.Request();
	}
	void Close(bool bRestore)
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped) return;
		bOpen = false; const uint64 StoppedEpoch = Stop();
		if (bStopped || bOpen || RevealEpoch != StoppedEpoch) return;
		SetVisibility(EVisibility::Collapsed);
		if (bRestore && FSlateApplication::IsInitialized())
			if (const auto Focus = PreviousFocus.Pin())
				if (FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef()).IsValid())
					FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
		PreviousFocus.Reset(); Anchor.Reset(); SelectionOwner.Reset(); Wake.Request();
	}
	FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override
	{
		if (Event.IsAltDown() || Event.IsControlDown() || Event.IsCommandDown()) return FReply::Unhandled();
		if (Event.GetKey() == EKeys::Escape) { Close(true); return FReply::Handled(); }
		return FReply::Unhandled();
	}
private:
	void Committed(ETextCommit::Type Type)
	{
		if (bStopped || !bOpen) return;
		if (Type == ETextCommit::OnEnter) Navigate(FSlateApplication::Get().GetModifierKeys().IsShiftDown() ? -1 : 1);
		else if (Type == ETextCommit::OnCleared) Close(true);
	}
	TSharedRef<SWidget> Button(const TCHAR* Label, TFunction<void()> Click)
	{
		const FString Text(Label);
		const bool bIcon = Text.Len() == 1;
		const FText Description = (Text == TEXT("\u2039") ? LOCTEXT("PreviousMatch8691a1", "Previous match") : (Text == TEXT("\u203a") ? LOCTEXT("NextMatchc0ba91", "Next match") : (Text == TEXT("\u00d7") ? LOCTEXT("CloseSearch0906f9", "Close search") : LOCTEXT("RefreshLoadedSearch", "Refresh"))));
		const FName WidgetTag = Text == TEXT("\u2039") ? FName(TEXT("NativeChat.LoadedSearch.Previous")) : Text == TEXT("\u203a") ? FName(TEXT("NativeChat.LoadedSearch.Next"))
			: Text == TEXT("\u00d7") ? FName(TEXT("NativeChat.LoadedSearch.Close")) : FName(TEXT("NativeChat.LoadedSearch.Refresh"));
		return SNew(SButton).Tag(WidgetTag).ButtonStyle(&FNativeChatStyle::Get().QuietButton)
			.ToolTipText(Description).ContentPadding(FMargin(bIcon ? 0 : 5, 0))
			.OnClicked_Lambda([Click] { Click(); return FReply::Handled(); })
			[SNew(SBox).MinDesiredWidth(bIcon ? 24.0f : 0.0f).MinDesiredHeight(24.0f)
				.HAlign(HAlign_Center).VAlign(VAlign_Center)
				[SNew(STextBlock).Text(bIcon ? FText::AsCultureInvariant(Label) : Description).Font(bIcon ? FNativeChatStyle::Font(12) : FNativeChatStyle::Get().LabelFont)]];
	}
	uint64 Stop()
	{
		const uint64 Expected = ++RevealEpoch;
		Scope.Cancel();
		if (bOwnsSlot)
		{
			if (!Payload) { Payload = MakeShared<FLoadedSearchPayload, ESPMode::ThreadSafe>(); Payload->Chunks = Capture.TakeChunks(); }
			SearchRetirement().Retire(MoveTemp(Payload), MoveTemp(Future));
			bOwnsSlot = false; WakeSearchRetirement();
		}
		Future = {}; Capture = {};
		if (const auto Active = Timer.Pin()) UnRegisterActiveTimer(Active.ToSharedRef());
		Timer.Reset(); bCapturing = false; bWaiting = false;
		// Finish retiring this generation before notifying its owner. A nested
		// query owns its new work and must not be cancelled on our return.
		const auto Notify = Callbacks.InvalidateReveal; Notify.ExecuteIfBound();
		return Expected;
	}
	void Start(bool bImmediate = true)
	{
		const auto KeepAlive = SharedThis(this);
		// Retained controls must not consult a retired chat's callback owner.
		if (!bOpen || bStopped) return;
		const FString FreshSelectionOwner = Callbacks.SelectionOwner ? Callbacks.SelectionOwner() : Callbacks.Owner();
		if (!SelectionOwner.Equals(FreshSelectionOwner, ESearchCase::CaseSensitive)) Anchor.Reset();
		else if (Result.Matches.IsValidIndex(Selected)) Anchor = Result.Matches[Selected];
		SelectionOwner = FreshSelectionOwner;
		const uint64 StoppedEpoch = Stop();
		if (!bOpen || bStopped || RevealEpoch != StoppedEpoch) return;
		Result = {}; Selected = INDEX_NONE; UpdateSelectedContext();
		const FString Query = Input->GetText().ToString();
		if (Query.Len() > SearchQueryLimit) { Status = LOCTEXT("SearchStatus6c5d5e7ccf", "Use at most 128 characters."); Wake.Request(); return; }
		Needle = Query.TrimStartAndEnd();
		if (Needle.IsEmpty()) { Anchor.Reset(); Status = LOCTEXT("SearchStatusd1dd6163e2", "Loaded text only \u00b7 unloaded history is not searched"); Wake.Request(); return; }
		Owner = Callbacks.Owner();
		const double Now = FPlatformTime::Seconds();
		Deadline = Now + 10;
		ReadyAt = Now + (bImmediate ? 0.0 : 0.15);
		bWaiting = true;
		Status = LOCTEXT("SearchStatus83b6c257cf", "Searching loaded text\u2026");
		Timer = RegisterActiveTimer(0.05f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeLoadedSearch::Pump));
		Wake.Request();
	}
	EActiveTimerReturnType Pump(double, float)
	{
		if (bStopped) return EActiveTimerReturnType::Stop;
		if (!bOpen || !Owner.Equals(Callbacks.Owner(), ESearchCase::CaseSensitive)) { Scope.Cancel(); Status = LOCTEXT("SearchStatus92d1e1d75a", "Chat changed. Refresh to search loaded text."); return Finish(); }
		if (FPlatformTime::Seconds() >= Deadline) { Scope.Cancel(); Status = LOCTEXT("SearchStatus8946ee9137", "Search timed out. Refresh to try again."); return Finish(); }
		if (bWaiting)
		{
			if (FPlatformTime::Seconds() < ReadyAt) return EActiveTimerReturnType::Continue;
			WakeSearchRetirement();
			if (!SearchRetirement().Acquire())
			{
				Status = LOCTEXT("SearchStatus8612711362", "Finishing previous search work...");
				return EActiveTimerReturnType::Continue;
			}
			bOwnsSlot = true;
			bWaiting = false;
			Callbacks.Begin(Capture);
			Scope.Reset();
			bCapturing = true;
#if WITH_DEV_AUTOMATION_TESTS
			++TestCaptureStarts;
#endif
		}
		if (bCapturing)
		{
			if (!Callbacks.Advance(Capture)) return EActiveTimerReturnType::Continue;
			bCapturing = false;
			if (Capture.HasChanged()) { Status = LOCTEXT("SearchStatus2d07bdf5a8", "Loaded text changed. Refresh to search again."); return Finish(); }
			const bool Limited = Capture.IsLimited();
			Payload = MakeShared<FLoadedSearchPayload, ESPMode::ThreadSafe>();
			Payload->Chunks = Capture.TakeChunks();
			Future = GetBackgroundJobs().Submit<FLoadedSearchResult>(Scope,
				[Owned = Payload, Query = Needle, Limited](const FBackgroundJobCancellation& Cancel)
				{
					auto Found = SearchLoadedChunks(Owned->Chunks, Query, [&Cancel] { return Cancel.IsCancelled(); });
					Found.bLimited |= Limited; Owned->Chunks.Reset(); return Found;
				});
		}
		if (!Future.IsReady()) return EActiveTimerReturnType::Continue;
		auto Found = Future.Consume(); Future = {};
		if (!Found) Status = LOCTEXT("SearchStatuseb01a0510b", "Search unavailable. Refresh to try again.");
		else
		{
			Result = MoveTemp(Found.GetValue());
			if (Anchor) Selected = FindRetainedLoadedSearchMatch(Result.Matches, Anchor.GetValue());
			if (Result.Matches.IsValidIndex(Selected))
			{
				Anchor = Result.Matches[Selected];
				Status = FText::Format(Result.bLimited ? LOCTEXT("RetainedLimitedSelection", "{Index} of {Count} · Selection retained · Search reached its limit") : LOCTEXT("RetainedSelection", "{Index} of {Count} · Selection retained"), FFormatNamedArguments{{TEXT("Index"), Selected + 1}, {TEXT("Count"), Result.Matches.Num()}});
			}
			else Status = FText::Format(Result.bLimited ? LOCTEXT("LimitedMatchCount", "{Count} matches in loaded text · Search reached its limit") : LOCTEXT("MatchCount", "{Count} matches in loaded text"), FFormatNamedArguments{{TEXT("Count"), Result.Matches.Num()}});
			// Restoring selection never calls Reveal or changes transcript scroll/focus.
			UpdateSelectedContext();
		}
		return Finish();
	}
	EActiveTimerReturnType Finish()
	{
		Timer.Reset();
		Stop(); // Transfers source ownership; no bulk source destruction on GT.
		Wake.Request(); return EActiveTimerReturnType::Stop;
	}
	void UpdateSelectedContext()
	{
		if (!SelectedContext) return;
		const bool bCurrent = Result.Matches.IsValidIndex(Selected);
		SelectedContext->SetVisibility(bCurrent ? EVisibility::Visible : EVisibility::Collapsed);
		SelectedContext->SetText(bCurrent ? FText::FromString(Result.Matches[Selected].Context.Text) : FText::GetEmpty());
		SelectedContext->SetHighlightText(bCurrent ? FText::FromString(Result.Matches[Selected].Context.Highlight) : FText::GetEmpty());
	}
	void Navigate(int32 Direction)
	{
		if (bStopped || !bOpen || Timer.IsValid() || Result.Matches.IsEmpty()) return;
		if (!Owner.Equals(Callbacks.Owner(), ESearchCase::CaseSensitive)) { SelectedContext->SetVisibility(EVisibility::Collapsed); Status = LOCTEXT("SearchStatusbddccd9e04", "Chat changed. Refresh to search again."); Wake.Request(); return; }
		Selected = Selected == INDEX_NONE ? (Direction > 0 ? 0 : Result.Matches.Num()-1)
			: (Selected + Direction + Result.Matches.Num()) % Result.Matches.Num();
		Anchor = Result.Matches[Selected];
		const ELoadedSearchReveal Revealed = Callbacks.Reveal(Result.Matches[Selected]);
		UpdateSelectedContext();
		if (Revealed == ELoadedSearchReveal::Missing) SelectedContext->SetVisibility(EVisibility::Collapsed);
		if (Revealed == ELoadedSearchReveal::Missing) Status = LOCTEXT("SearchStatus2222d2ef9b", "Result changed. Refresh to search again.");
		else Status = FText::Format(Result.bLimited ? LOCTEXT("LimitedSelectedMatch", "{Index} of {Count} · {State} · Search reached its limit") : LOCTEXT("SelectedMatch", "{Index} of {Count} · {State}"), FFormatNamedArguments{{TEXT("Index"), Selected + 1}, {TEXT("Count"), Result.Matches.Num()}, {TEXT("State"), Revealed == ELoadedSearchReveal::Folded ? LOCTEXT("ExpandMatch", "Expand to view match") : LOCTEXT("LoadedMatch", "Loaded text")}});
		Wake.Request();
	}
	FLoadedSearchCallbacks Callbacks;
	TSharedPtr<SSearchBox> Input;
	TSharedPtr<STextBlock> SelectedContext;
	TOptional<FLoadedSearchMatch> Anchor;
	FString SelectionOwner;
	uint64 RevealEpoch = 0;
	TWeakPtr<SWidget> PreviousFocus;
	FBackgroundJobScope Scope;
	FLoadedSearchCapture Capture;
	TFuture<TOptional<FLoadedSearchResult>> Future;
	FLoadedSearchResult Result;
	TSharedPtr<FLoadedSearchPayload, ESPMode::ThreadSafe> Payload;
	TWeakPtr<FActiveTimerHandle> Timer;
	FNativeSettingsWake Wake{*this};
	FText Status; FString Owner, Needle;
	int32 Selected = INDEX_NONE;
	double Deadline = 0, ReadyAt = 0;
#if WITH_DEV_AUTOMATION_TESTS
	int32 TestCaptureStarts = 0;
#endif
	bool bOpen = false, bCapturing = false, bStopped = false, bOwnsSlot = false, bWaiting = false;
};
TSharedRef<SWidget> BuildNativeLoadedSearch(FLoadedSearchCallbacks Callbacks)
{ return SNew(SNativeLoadedSearch, MoveTemp(Callbacks)).Tag("NativeChat.LoadedSearch"); }
void ShutdownNativeLoadedSearchWidget(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeLoadedSearch>(Widget)->Shutdown(); }
void OpenNativeLoadedSearch(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeLoadedSearch>(Widget)->Open(); }
void CloseNativeLoadedSearch(const TSharedRef<SWidget>& Widget, bool bRestoreFocus) { StaticCastSharedRef<SNativeLoadedSearch>(Widget)->Close(bRestoreFocus); }
#if WITH_DEV_AUTOMATION_TESTS
bool NativeLoadedSearchHasWorkForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeLoadedSearch>(Widget)->HasPendingWakeForTest(); }
int32 NativeLoadedSearchCaptureStartsForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeLoadedSearch>(Widget)->CaptureStarts(); }
void NativeLoadedSearchLateNavigateForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeLoadedSearch>(Widget)->LateNavigateForTest(); }
int32 NativeLoadedSearchSelectionForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeLoadedSearch>(Widget)->MatchSelection(); }
int32 NativeLoadedSearchCountForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeLoadedSearch>(Widget)->MatchCount(); }
#endif
bool IsNativeLoadedSearchOpen(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeLoadedSearch>(Widget)->IsOpen(); }
}

#undef LOCTEXT_NAMESPACE
