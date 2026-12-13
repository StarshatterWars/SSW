// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatContextPicker.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatDesign.h"
#include "NativeChat/NativeSettingsWake.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatContextPicker"

namespace NeoStackNativeChat
{
class SNativeContextPicker final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeContextPicker) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FString Project, FNativeContextCallbacks InCallbacks, FNativeChatBackgroundJobs& InJobs, FNativeContextQuery InQuery, TAttribute<float> InMaxHeight)
	{
		Callbacks = MoveTemp(InCallbacks); Jobs = &InJobs; Query = MoveTemp(InQuery);
		if (!Query)
		{
			const auto Source = MakeShared<FNativeContextPathSource, ESPMode::ThreadSafe>(MoveTemp(Project));
			Query = [Source](const FString& Text, bool Reload, const FBackgroundJobCancellation& Cancel)
			{ if (Reload) Source->Reset(); return Source->Query(Text, [&Cancel] { return Cancel.IsCancelled(); }); };
		}
		SetTag(TEXT("NativeChat.ContextPicker")); SetVisibility(EVisibility::Collapsed);
		const auto& Style = FNativeChatStyle::Get();
		ChildSlot[SNew(SBox).MaxDesiredHeight_Lambda([Height = MoveTemp(InMaxHeight)] { return FMath::Clamp(Height.Get(180.0f), 72.0f, 180.0f); })
			[SAssignNew(Scroll, SScrollBox).Style(&Style.ComposerScroll).ScrollBarThickness(FVector2D(4, 4))
				+ SScrollBox::Slot()[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(4, 3)
					[SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
						[SNew(STextBlock).Text(LOCTEXT("SavedAssetsAndCPathsUnsavedAssetsExcluded96b564", "Saved assets and C++ paths · unsaved assets excluded")).Font(Style.LabelFont).AutoWrapText(true)]
						+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
						[SNew(SButton).Tag("NativeChat.ContextPicker.Refresh").IsFocusable(false).ButtonStyle(&Style.QuietButton)
							.ToolTipText(LOCTEXT("RefreshSavedPathsCtrlCmdR09ff30", "Refresh saved paths (Ctrl/Cmd+R)"))
							.Text(LOCTEXT("RefreshPathsa83ed1", "Refresh paths")).OnClicked(FOnClicked::CreateSPLambda(this, [this] { Reload(); return FReply::Handled(); }))]]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Choices, SVerticalBox)]
					+ SVerticalBox::Slot().AutoHeight().Padding(4, 3)
					[SAssignNew(Status, STextBlock).Tag("NativeChat.ContextPicker.Status").Font(Style.LabelFont).AutoWrapText(true)]]]];
	}
	~SNativeContextPicker() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; Scope.Cancel(); Current.Reset(); Suppressed.Reset(); ++Generation;
		StopTimers(); Future = {}; Query = {}; Callbacks = {}; Result = {}; Jobs = nullptr;
		SetVisibility(EVisibility::Collapsed);
	}
	void Dismiss()
	{
		if (bStopped) return;
		Suppressed = Current; Current.Reset(); ++Generation; Scope.Cancel(); Result = {}; bNeedsQuery = false;
		StopTimers(); SetVisibility(EVisibility::Collapsed);
		// A single outstanding callable retains its source cache until complete.
		// Closing/dismissing never waits on filesystem I/O or launches replacement
		// work concurrently against that cache. Keep its canceled future passively:
		// collapsed widgets do not paint their active timers. The next visible
		// query consumes it before submitting, and module teardown drains the worker.
	}
	void Refresh()
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped || bApplying) return;
		const uint64 Expected = Generation;
		FNativeContextCapture Fresh;
		const bool Captured = CaptureFor(Expected, Fresh);
		if (bStopped || Generation != Expected) return;
		if (!Captured)
		{
			if (Current) Dismiss();
			return;
		}
		if (Suppressed && Suppressed->Same(Fresh)) return;
		if (Current && Current->Same(Fresh)) return;
		Suppressed.Reset(); Current = MoveTemp(Fresh); ++Generation; Scope.Cancel(); Result = {}; Selected = 0;
		Due = FPlatformTime::Seconds() + 0.15; bNeedsQuery = true;
		SetVisibility(EVisibility::Visible); Render(); EnsureTimer();
	}
	bool Key(const FKeyEvent& Event, bool& Accepted)
	{
		const auto KeepAlive = SharedThis(this);
		Accepted = false; Refresh();
		if (bStopped || !Current) return false;
		if (Event.GetKey() == EKeys::R && (Event.IsControlDown() || Event.IsCommandDown()) && !Event.IsAltDown() && !Event.IsShiftDown())
		{ if (!Event.IsRepeat()) Reload(); return true; }
		if (Event.IsAltDown() || Event.IsControlDown() || Event.IsCommandDown() || Event.IsShiftDown()) return false;
		const FKey Value = Event.GetKey();
		if (Value == EKeys::Escape) { Dismiss(); return true; }
		if (Value != EKeys::Up && Value != EKeys::Down && Value != EKeys::Tab && Value != EKeys::Enter) return false;
		if (Result.Items.IsEmpty()) return true; // Pending/empty search must not send.
		if (Value == EKeys::Up || Value == EKeys::Down)
		{
			Selected = (Selected + (Value == EKeys::Down ? 1 : Result.Items.Num() - 1)) % Result.Items.Num(); Render(); return true;
		}
		if (!Event.IsRepeat()) Accepted = Choose(Generation, Selected);
		return true;
	}
	int32 Count() const { return Result.Items.Num(); }
private:
	bool CaptureFor(uint64 Expected, FNativeContextCapture& Out)
	{
		if (bStopped || Generation != Expected) return false;
		// Capture is an owner callback: invoking it can retire/rebind this view.
		// Keep the callable alive separately, then read state again after return.
		const auto Capture = Callbacks.Capture;
		if (!Capture) return false;
		const bool Captured = Capture(Out);
		return Captured && !bStopped && Generation == Expected;
	}
	void Reload()
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped) return;
		const uint64 Expected = Generation;
		FNativeContextCapture Fresh;
		const bool Captured = Current && CaptureFor(Expected, Fresh);
		if (bStopped || Generation != Expected) return;
		if (!Captured || !Current->Same(Fresh)) { Refresh(); return; }
		bReload = true; ++Generation; Scope.Cancel(); Result = {}; Selected = 0; bNeedsQuery = true; Due = FPlatformTime::Seconds();
		Render(); EnsureTimer();
	}
	void StopTimers()
	{
		if (auto Active = Timer.Pin()) UnRegisterActiveTimer(Active.ToSharedRef());
		Timer.Reset(); Wake.Stop();
	}
	void EnsureTimer()
	{
		if (!Timer.IsValid()) Timer = RegisterActiveTimer(0.03f, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeContextPicker::TickWork));
	}
	EActiveTimerReturnType TickWork(double, float)
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped) { Timer.Reset(); return EActiveTimerReturnType::Stop; }
		Refresh();
		if (bStopped || !Current) { Timer.Reset(); return EActiveTimerReturnType::Stop; }
		if (Future.IsValid() && Future.IsReady())
		{
			auto Completed = Future.Consume(); Future = {};
			if (Completed && InFlightReload && InFlightGeneration == Generation) bReload = false;
			FNativeContextCapture Fresh;
			if (Current && InFlightGeneration == Generation && CaptureFor(InFlightGeneration, Fresh) && Current->Same(Fresh))
			{
				if (Completed) Result = MoveTemp(Completed.GetValue());
				else Result.Notice = LOCTEXT("PathSearchCancelled", "Path search was cancelled or is busy. Edit the query to retry.");
				// The source callback may be fixture-supplied; never trust unbounded
				// path/result data at the widget/action boundary.
				Result.Items.SetNum(FMath::Min(Result.Items.Num(), ContextResultLimit));
				Result.Items.RemoveAll([](const auto& Item) { return NativeContextInsertion(Item).IsEmpty(); });
				Selected = 0; Render();
			}
		}
		if (bStopped) { Timer.Reset(); return EActiveTimerReturnType::Stop; }
		if (Current && bNeedsQuery && !Future.IsValid() && FPlatformTime::Seconds() >= Due)
		{
			bNeedsQuery = false; InFlightGeneration = Generation; Scope.Reset();
			const FString Text = Current->Query;
			InFlightReload = bReload;
			Future = Jobs->Submit<FNativeContextResults>(Scope, [Operation = Query, Text, Reload = InFlightReload](const FBackgroundJobCancellation& Cancel)
			{ return Operation(Text, Reload, Cancel); });
		}
		if (Future.IsValid() || (Current && bNeedsQuery)) return EActiveTimerReturnType::Continue;
		Timer.Reset(); return EActiveTimerReturnType::Stop;
	}
	bool Choose(uint64 ExpectedGeneration, int32 Index)
	{
		const auto KeepAlive = SharedThis(this);
		if (bStopped || !Current || ExpectedGeneration != Generation || !Result.Items.IsValidIndex(Index) || !Callbacks.Apply) return false;
		FNativeContextCapture Fresh;
		if (!CaptureFor(ExpectedGeneration, Fresh) || !Current->Same(Fresh))
		{ if (!bStopped && Generation == ExpectedGeneration) Dismiss(); return false; }
		const FNativeContextCapture Expected = *Current; const FNativeContextItem Item = Result.Items[Index];
		if (NativeContextInsertion(Item).IsEmpty()) return false;
		const auto Apply = Callbacks.Apply;
		bool Applied = false;
		{ TGuardValue<bool> Guard(bApplying, true); Applied = Apply(Expected, Item); }
		if (bStopped || Generation != ExpectedGeneration) return Applied;
		Current.Reset(); Result = {}; ++Generation; bNeedsQuery = false;
		StopTimers(); SetVisibility(EVisibility::Collapsed);
		Refresh(); // Folder selection changes the query, final paths are suppressed by their exact inserted range.
		return Applied;
	}
	void Render()
	{
		Choices->ClearChildren();
		TSharedPtr<SButton> SelectedButton;
		for (int32 Index = 0; Index < Result.Items.Num(); ++Index)
		{
			const auto& Item = Result.Items[Index]; TSharedPtr<SButton> Button;
			const bool bSelected = Index == Selected;
			const FString Suffix = Item.Kind == ENativeContextKind::Folder ? TEXT("/") : TEXT("");
			const TCHAR* Icon = Item.Kind == ENativeContextKind::Folder ? TEXT("ContentBrowser.AssetTreeFolderClosed")
				: Item.Kind == ENativeContextKind::Asset ? TEXT("ContentBrowser.ColumnViewAssetIcon") : TEXT("MainFrame.OpenSourceCodeEditor");
			const FText Action = Item.Kind == ENativeContextKind::Folder ? LOCTEXT("Contextf728eb6e6c", "browse folder")
				: Item.Kind == ENativeContextKind::Asset ? LOCTEXT("Contexta69e1a64b2", "insert asset path") : LOCTEXT("Context0432a6b48e", "insert source file path");
			const auto& Style = FNativeChatStyle::Get();
			const auto& Rows = FNativeChatDesign::Get().NavigationRow;
			Choices->AddSlot().AutoHeight()
				[SNew(SBorder).Tag(FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Surface.%d"), Index))).Padding(0)
					.BorderImage(bSelected ? &Rows.ActiveBrush : &Rows.EvenRowBackgroundBrush)
					[SAssignNew(Button, SButton).Tag(FName(*FString::Printf(TEXT("NativeChat.ContextPicker.%d"), Index)))
						.IsFocusable(false).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(4, 4)).HAlign(HAlign_Fill)
						.ToolTipText(FText::FromString(Item.Path)).AccessibleText(FText::Format(bSelected ? LOCTEXT("SelectedContextAction", "{Path} · {Action} · selected") : LOCTEXT("ContextAction", "{Path} · {Action}"), FFormatNamedArguments{{TEXT("Path"), FText::FromString(Item.Path)}, {TEXT("Action"), Action}}))
						.OnClicked(FOnClicked::CreateSPLambda(this, [this, Expected = Generation, Index] { Choose(Expected, Index); return FReply::Handled(); }))
						[SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
							[SNew(SImage).Tag(FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Icon.%d"), Index)))
								.Image(FAppStyle::GetBrush(Icon)).DesiredSizeOverride(FVector2D(Style.IconSize)).ColorAndOpacity(FSlateColor::UseForeground())]
							+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
							[SNew(STextBlock).Tag(FName(*FString::Printf(TEXT("NativeChat.ContextPicker.Label.%d"), Index)))
								.Text(FText::FromString(Item.Path + Suffix)).Font(bSelected ? Style.StrongFont : Style.LabelFont)
								.OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]]];
			if (Index == Selected) SelectedButton = Button;
		}
		Status->SetText((!Result.Notice.IsEmpty() ? Result.Notice : (Result.Items.IsEmpty() ? (bNeedsQuery || Future.IsValid() ? LOCTEXT("FindingPaths2ac17a", "Finding paths…") : LOCTEXT("NoSavedPathsMatchBrowseGameOrSource877856", "No saved paths match. Browse /Game/ or Source/.")) : LOCTEXT("UpDownToChooseTabEnterToInsertEscToDismiss9bc273", "Up/Down to choose · Tab/Enter to insert · Esc to dismiss"))));
		if (SelectedButton) Scroll->ScrollDescendantIntoView(SelectedButton, false);
		Wake.Request();
	}
	FNativeContextCallbacks Callbacks;
	FNativeContextQuery Query;
	FNativeChatBackgroundJobs* Jobs = nullptr;
	FBackgroundJobScope Scope;
	TFuture<TOptional<FNativeContextResults>> Future;
	TOptional<FNativeContextCapture> Current, Suppressed;
	FNativeContextResults Result;
	uint64 Generation = 0, InFlightGeneration = 0;
	double Due = 0;
	int32 Selected = 0;
	bool bStopped = false, bApplying = false, bNeedsQuery = false;
	bool bReload = false, InFlightReload = false;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SVerticalBox> Choices;
	TSharedPtr<STextBlock> Status;
	TWeakPtr<FActiveTimerHandle> Timer;
	FNativeSettingsWake Wake{*this};
};
TSharedRef<SWidget> BuildNativeContextPicker(FString Project, FNativeContextCallbacks Callbacks, FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query, TAttribute<float> MaxHeight)
{ return SNew(SNativeContextPicker, MoveTemp(Project), MoveTemp(Callbacks), Jobs, MoveTemp(Query), MoveTemp(MaxHeight)); }
void RefreshNativeContextPicker(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeContextPicker>(Widget)->Refresh(); }
void DismissNativeContextPicker(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeContextPicker>(Widget)->Dismiss(); }
void ShutdownNativeContextPicker(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeContextPicker>(Widget)->Shutdown(); }
bool NativeContextPickerKey(const TSharedRef<SWidget>& Widget, const FKeyEvent& Event, bool& Accepted) { return StaticCastSharedRef<SNativeContextPicker>(Widget)->Key(Event, Accepted); }
#if WITH_DEV_AUTOMATION_TESTS
int32 NativeContextPickerCountForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeContextPicker>(Widget)->Count(); }
#endif
}

#undef LOCTEXT_NAMESPACE
