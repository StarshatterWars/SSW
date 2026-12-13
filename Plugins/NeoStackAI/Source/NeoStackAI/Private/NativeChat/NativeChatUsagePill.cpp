// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatUsagePill.h"
#include "NativeChat/NativeChatMeter.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeUsagePill"

namespace NeoStackNativeChat
{
namespace
{
constexpr double ClickSpacingSeconds = 3;

FText WindowDuration(int32 Minutes)
{
	if (Minutes <= 0) return {};
	if (Minutes < 60) return FText::Format(LOCTEXT("DurationMinutes", "{Count}m"), FFormatNamedArguments{{TEXT("Count"), Minutes}});
	if (Minutes < 1440) return FText::Format(LOCTEXT("DurationHours", "{Count}h"), FFormatNamedArguments{{TEXT("Count"), Minutes / 60}});
	return FText::Format(LOCTEXT("DurationDays", "{Count}d"), FFormatNamedArguments{{TEXT("Count"), Minutes / 1440}});
}
FText WindowLabel(const FText& Name, int32 Minutes)
{
	const FText Duration = WindowDuration(Minutes);
	return Duration.IsEmpty() ? Name : FText::Format(LOCTEXT("WindowLabel", "{Name} ({Duration})"), FFormatNamedArguments{{TEXT("Name"), Name}, {TEXT("Duration"), Duration}});
}
FText ResetsIn(FDateTime ResetsAt, FDateTime Now)
{
	if (ResetsAt == FDateTime()) return {};
	const int64 Minutes = int64((ResetsAt - Now).GetTotalMinutes());
	if (ResetsAt <= Now) return LOCTEXT("ResetsNow", "Resets now");
	if (Minutes < 60) return FText::Format(LOCTEXT("ResetsMinutes", "Resets in {Minutes}m"), FFormatNamedArguments{{TEXT("Minutes"), int32(Minutes)}});
	if (Minutes < 1440) return FText::Format(LOCTEXT("ResetsHours", "Resets in {Hours}h {Minutes}m"), FFormatNamedArguments{{TEXT("Hours"), int32(Minutes / 60)}, {TEXT("Minutes"), int32(Minutes % 60)}});
	return FText::Format(LOCTEXT("ResetsDays", "Resets in {Days}d {Hours}h"), FFormatNamedArguments{{TEXT("Days"), int32(Minutes / 1440)}, {TEXT("Hours"), int32((Minutes / 60) % 24)}});
}
FText UpdatedAgo(FDateTime LastUpdated, FDateTime Now)
{
	if (LastUpdated == FDateTime()) return {};
	const int64 Seconds = FMath::Max<int64>(0, int64((Now - LastUpdated).GetTotalSeconds()));
	if (Seconds < 10) return LOCTEXT("UpdatedNow", "Updated just now");
	if (Seconds < 60) return FText::Format(LOCTEXT("UpdatedSeconds", "Updated {Count}s ago"), FFormatNamedArguments{{TEXT("Count"), int32(Seconds)}});
	return FText::Format(LOCTEXT("UpdatedMinutes", "Updated {Count}m ago"), FFormatNamedArguments{{TEXT("Count"), int32(FMath::Min<int64>(Seconds / 60, 9999))}});
}
FText Spend(double Amount, const FString& Currency)
{
	FNumberFormattingOptions Options; Options.SetMinimumFractionalDigits(2).SetMaximumFractionalDigits(2);
	const FText Number = FText::AsNumber(Amount, &Options);
	const FString Code = Currency.Left(3).ToUpper();
	const TCHAR* Symbol = Code == TEXT("USD") ? TEXT("$") : Code == TEXT("EUR") ? TEXT("€") : Code == TEXT("GBP") ? TEXT("£") : nullptr;
	if (Symbol) return FText::Format(LOCTEXT("SpendSymbol", "{Symbol}{Amount}"), FFormatNamedArguments{{TEXT("Symbol"), FText::AsCultureInvariant(Symbol)}, {TEXT("Amount"), Number}});
	return FText::Format(LOCTEXT("SpendCode", "{Amount} {Currency}"), FFormatNamedArguments{{TEXT("Amount"), Number}, {TEXT("Currency"), FText::AsCultureInvariant(Code)}});
}
}

FNativeUsagePillView FormatNativeUsagePill(const FString& Agent, const FAgentRateLimitData& Data, FDateTime Now)
{
	FNativeUsagePillView View;
	// A foreign or unkeyed snapshot is never this account's observation.
	if (Agent.IsEmpty() || !FAgentUsageMonitor::IsAgentSupported(Agent) || !Data.AgentName.Equals(Agent, ESearchCase::CaseSensitive)) return View;
	// The number on the pill is the account-wide limit the user hits first. A
	// single model's weekly limit (e.g. one exhausted model) stays a row in the
	// breakdown: it does not stop every other model, so it must not read as
	// "100%" all week. Without an account-wide window the tightest row stands in.
	TOptional<double> AccountPeak, AnyPeak;
	auto AddWindow = [&](const FText& Name, const FAgentRateLimitWindow& Window, bool bAccountWide)
	{
		if (!Data.bHasData || !Window.bHasUsedPercent || !FMath::IsFinite(Window.UsedPercent) || Window.UsedPercent < 0 || Window.UsedPercent > 100) return;
		AnyPeak = FMath::Max(AnyPeak.Get(0), Window.UsedPercent);
		if (bAccountWide) AccountPeak = FMath::Max(AccountPeak.Get(0), Window.UsedPercent);
		View.Windows.Add({WindowLabel(Name, Window.WindowDurationMinutes), ResetsIn(Window.ResetsAt, Now), int32(FMath::RoundToInt(Window.UsedPercent))});
	};
	AddWindow(LOCTEXT("SessionWindow", "Session"), Data.Primary, true);
	AddWindow(LOCTEXT("AllModelsWindow", "All models"), Data.Secondary, true);
	AddWindow(Data.ModelSpecificLabel.IsEmpty() ? LOCTEXT("ModelWindow", "Model")
		: FText::Format(LOCTEXT("ModelOnlyWindow", "{Model} only"), FFormatNamedArguments{{TEXT("Model"), FText::FromString(Data.ModelSpecificLabel.Left(64))}}), Data.ModelSpecific, false);
	for (const FAgentScopedRateLimit& Scoped : Data.Scoped)
		AddWindow(FText::Format(LOCTEXT("ModelOnlyWindow", "{Model} only"), FFormatNamedArguments{{TEXT("Model"), FText::FromString(Scoped.Label.Left(64))}}), Scoped.Window, false);
	View.bHasWindows = !View.Windows.IsEmpty();
	View.bVisible = View.bHasWindows || Data.bIsLoading;
	if (!View.bVisible) return View;
	View.PeakPercent = int32(FMath::RoundToInt(AccountPeak.IsSet() ? AccountPeak.GetValue() : AnyPeak.Get(0)));
	View.Label = View.bHasWindows ? FText::Format(LOCTEXT("PeakPercent", "{Percent}%"), FFormatNamedArguments{{TEXT("Percent"), View.PeakPercent}}) : FText::AsCultureInvariant(TEXT("…"));
	View.Title = FText::FromString(Agent.Left(64));
	View.Plan = FText::FromString(Data.PlanType.Left(32));
	View.Error = FText::FromString(Data.ErrorMessage.Left(1024));
	View.Updated = UpdatedAgo(Data.LastUpdated, Now);
	if (Data.bHasData && Data.ExtraUsage.HasData() && FMath::IsFinite(Data.ExtraUsage.UsedAmount) && FMath::IsFinite(Data.ExtraUsage.LimitAmount) && Data.ExtraUsage.UsedAmount >= 0)
	{
		View.ExtraFraction = float(FMath::Clamp(Data.ExtraUsage.UsedAmount / Data.ExtraUsage.LimitAmount, 0.0, 1.0));
		View.ExtraAmount = FText::Format(LOCTEXT("SpendOfLimit", "{Used} / {Limit}"), FFormatNamedArguments{
			{TEXT("Used"), Spend(Data.ExtraUsage.UsedAmount, Data.ExtraUsage.CurrencyCode)}, {TEXT("Limit"), Spend(Data.ExtraUsage.LimitAmount, Data.ExtraUsage.CurrencyCode)}});
	}
	return View;
}

class SNativeUsagePill final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeUsagePill) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FNativeRateLimitSource InSource)
	{
		Source = MoveTemp(InSource);
		SetVisibility(EVisibility::Collapsed);
		const auto& Style = FNativeChatStyle::Get();
		Meter = BuildNativeMeterBar(6, 40);
		ChildSlot[SAssignNew(Button, SButton).Tag("NativeChat.UsagePill").ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(5, 3))
			.OnClicked(this, &SNativeUsagePill::OnClicked)
			.AccessibleText_Lambda([this] { return FText::Format(LOCTEXT("PillAccessible", "Account usage {Label}"), FFormatNamedArguments{{TEXT("Label"), View.Label}}); })
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Meter.ToSharedRef()]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
				[SAssignNew(Label, STextBlock).Font(Style.LabelFont)]]];
		Button->SetToolTip(SNew(SToolTip)[BuildPanel()]);
		if (Source.Changed) Source.Changed->AddSP(this, &SNativeUsagePill::OnChanged);
		Clock = RegisterActiveTimer(30, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeUsagePill::TickAge));
	}
	~SNativeUsagePill() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true;
		if (Source.Changed) Source.Changed->RemoveAll(this);
		if (const auto Timer = Clock.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		Clock.Reset(); Wake.Stop();
		// Polling belongs to a visible meter; the monitor counts watchers per agent.
		Release();
		Source = {}; SetVisibility(EVisibility::Collapsed);
	}
	void SetAgent(const FString& InAgent)
	{
		const FString Next = FAgentUsageMonitor::IsAgentSupported(InAgent) ? InAgent : FString();
		if (bStopped || Agent == Next) return;
		const auto KeepAlive = SharedThis(this);
		Release();
		Agent = Next;
		// Watching fetches at once and keeps polling; both can broadcast synchronously.
		if (!Agent.IsEmpty() && Source.Watch) { const auto Watch = Source.Watch; Watch(Agent); }
		Update(FDateTime::UtcNow());
	}
	// Reset countdowns and "updated ago" move with the clock, not with new data.
	void Age(FDateTime Now) { if (!bStopped && !Agent.IsEmpty()) Update(Now); }
	const FNativeUsagePillView& GetView() const { return View; }
	TSharedRef<SWidget> GetMeter() const { return Meter.ToSharedRef(); }
private:
	// Exactly one Unwatch for the Watch this pill made.
	void Release()
	{
		if (Agent.IsEmpty()) return;
		const FString Watched = MoveTemp(Agent); Agent.Reset();
		if (Source.Unwatch) { const auto Unwatch = Source.Unwatch; Unwatch(Watched); }
	}
	struct FPanelRow
	{
		TSharedPtr<SWidget> Root, Bar;
		TSharedPtr<STextBlock> Name, Value, Note;
	};
	TSharedRef<SWidget> BuildRow(FPanelRow& Row, FMargin Padding)
	{
		const auto& Style = FNativeChatStyle::Get();
		Row.Bar = BuildNativeMeterBar(6);
		return SAssignNew(Row.Root, SBox).Padding(Padding)
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[SAssignNew(Row.Name, STextBlock).Font(Style.LabelFont).ColorAndOpacity(FSlateColor::UseSubduedForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
					[SAssignNew(Row.Value, STextBlock).Font(Style.StrongFont)]]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)[Row.Bar.ToSharedRef()]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)
				[SAssignNew(Row.Note, STextBlock).Font(Style.CaptionFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())]];
	}
	TSharedRef<SWidget> BuildPanel()
	{
		const auto& Style = FNativeChatStyle::Get();
		TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
		Body->AddSlot().AutoHeight()
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SAssignNew(Title, STextBlock).Font(Style.StrongFont)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[SAssignNew(PlanChip, SBorder).BorderImage(&Style.Chip).Padding(FMargin(5, 1))
				[SAssignNew(Plan, STextBlock).Font(Style.CaptionFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())]]];
		Body->AddSlot().AutoHeight().Padding(0, 6, 0, 2)
		[SNew(STextBlock).Font(Style.CaptionFont).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(LOCTEXT("PanelIntro", "Your account's rate limits: how much your plan allows in each time window. They reset on their own."))];
		Rows.SetNum(3);
		for (FPanelRow& Row : Rows) Body->AddSlot().AutoHeight()[BuildRow(Row, FMargin(0, 8, 0, 0))];
		Body->AddSlot().AutoHeight()[BuildRow(Extra, FMargin(0, 12, 0, 0))];
		Extra.Name->SetText(LOCTEXT("ClaudeExtra", "Claude Extra")); Extra.Note->SetText(LOCTEXT("MonthlySpend", "Monthly spend"));
		Body->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
		[SAssignNew(Error, STextBlock).Font(Style.CaptionFont).AutoWrapText(true).ColorAndOpacity(FSlateColor(NativeRateLimitColor(60)))];
		Body->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
		[SAssignNew(Updated, STextBlock).Font(Style.CaptionFont).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())];
		return SNew(SBox).WidthOverride(270).Padding(FMargin(4))[Body];
	}
	void Update(FDateTime Now)
	{
		if (bStopped) return;
		View = FormatNativeUsagePill(Agent, Agent.IsEmpty() || !Source.Read ? FAgentRateLimitData() : Source.Read(Agent), Now);
		SetVisibility(View.bVisible ? EVisibility::Visible : EVisibility::Collapsed);
		const FLinearColor Color = View.bHasWindows ? NativeRateLimitColor(View.PeakPercent) : NativeMeterIdleColor();
		Label->SetText(View.Label); Label->SetColorAndOpacity(FSlateColor(Color));
		SetNativeMeter(Meter.ToSharedRef(), View.bHasWindows ? TOptional<float>(View.PeakPercent / 100.0f) : TOptional<float>(), Color);
		Title->SetText(View.Title); Plan->SetText(View.Plan);
		PlanChip->SetVisibility(View.Plan.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		for (int32 Index = 0; Index < Rows.Num(); ++Index)
		{
			const FPanelRow& Row = Rows[Index];
			const bool bShown = View.Windows.IsValidIndex(Index);
			Row.Root->SetVisibility(bShown ? EVisibility::Visible : EVisibility::Collapsed);
			if (!bShown) continue;
			const FNativeUsagePillWindow& Window = View.Windows[Index];
			const FLinearColor WindowColor = NativeRateLimitColor(Window.Percent);
			Row.Name->SetText(Window.Label); Row.Note->SetText(Window.Reset);
			Row.Note->SetVisibility(Window.Reset.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
			Row.Value->SetText(FText::Format(LOCTEXT("WindowPercent", "{Percent}%"), FFormatNamedArguments{{TEXT("Percent"), Window.Percent}}));
			Row.Value->SetColorAndOpacity(FSlateColor(WindowColor));
			SetNativeMeter(Row.Bar.ToSharedRef(), Window.Percent / 100.0f, WindowColor);
		}
		Extra.Root->SetVisibility(View.ExtraFraction ? EVisibility::Visible : EVisibility::Collapsed);
		if (View.ExtraFraction)
		{
			const FLinearColor ExtraColor = NativeRateLimitColor(*View.ExtraFraction * 100.0);
			Extra.Value->SetText(View.ExtraAmount); Extra.Value->SetColorAndOpacity(FSlateColor(ExtraColor));
			SetNativeMeter(Extra.Bar.ToSharedRef(), View.ExtraFraction, ExtraColor);
		}
		Error->SetText(View.Error); Error->SetVisibility(View.Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		Updated->SetText(View.Updated.IsEmpty() ? LOCTEXT("ClickToRefresh", "Click to refresh")
			: FText::Format(LOCTEXT("UpdatedAndRefresh", "{Updated} · Click to refresh"), FFormatNamedArguments{{TEXT("Updated"), View.Updated}}));
		Wake.Request();
	}
	FReply OnClicked()
	{
		const auto KeepAlive = SharedThis(this);
		const double Now = FPlatformTime::Seconds();
		if (bStopped || Agent.IsEmpty() || Now - LastClick < ClickSpacingSeconds) return FReply::Handled();
		LastClick = Now;
		if (Source.Refresh) { const auto Refresh = Source.Refresh; Refresh(Agent); }
		Update(FDateTime::UtcNow());
		return FReply::Handled();
	}
	void OnChanged(const FString& ChangedAgent, const FAgentRateLimitData&)
	{ if (!Agent.IsEmpty() && ChangedAgent.Equals(Agent, ESearchCase::CaseSensitive)) Update(FDateTime::UtcNow()); }
	EActiveTimerReturnType TickAge(double, float) { Age(FDateTime::UtcNow()); return bStopped ? EActiveTimerReturnType::Stop : EActiveTimerReturnType::Continue; }

	FString Agent;
	FNativeRateLimitSource Source;
	FNativeUsagePillView View;
	TSharedPtr<SButton> Button;
	TSharedPtr<SWidget> Meter;
	TSharedPtr<STextBlock> Label, Title, Plan, Error, Updated;
	TSharedPtr<SBorder> PlanChip;
	TArray<FPanelRow> Rows;
	FPanelRow Extra;
	TWeakPtr<FActiveTimerHandle> Clock;
	double LastClick = -ClickSpacingSeconds;
	bool bStopped = false;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativeUsagePill(FNativeRateLimitSource Source) { return SNew(SNativeUsagePill, MoveTemp(Source)); }
void SetNativeUsagePillAgent(const TSharedRef<SWidget>& Widget, const FString& Agent) { StaticCastSharedRef<SNativeUsagePill>(Widget)->SetAgent(Agent); }
void ShutdownNativeUsagePill(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeUsagePill>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
FNativeUsagePillView NativeUsagePillViewForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeUsagePill>(Widget)->GetView(); }
TSharedRef<SWidget> NativeUsagePillMeterForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeUsagePill>(Widget)->GetMeter(); }
void TickNativeUsagePillForTest(const TSharedRef<SWidget>& Widget, FDateTime Now) { StaticCastSharedRef<SNativeUsagePill>(Widget)->Age(Now); }
#endif
}

#undef LOCTEXT_NAMESPACE
