// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatRateLimits.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPAgentManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatRateLimits"

namespace NeoStackNativeChat
{
namespace
{
FText Duration(int32 Minutes)
{
	if (Minutes <= 0) return {};
	if (Minutes % 1440 == 0) return FText::Format(LOCTEXT("Durationd", " ({Count} d)"), FFormatNamedArguments{{TEXT("Count"), Minutes / 1440}});
	if (Minutes % 60 == 0) return FText::Format(LOCTEXT("Durationh", " ({Count} h)"), FFormatNamedArguments{{TEXT("Count"), Minutes / 60}});
	return FText::Format(LOCTEXT("Durationmin", " ({Count} min)"), FFormatNamedArguments{{TEXT("Count"), Minutes}});
}
FText Timestamp(FDateTime Time) { return FText::AsDateTime(Time, EDateTimeStyle::Short, EDateTimeStyle::Short, FText::GetInvariantTimeZone()); }
}
FNativeRateLimitView FormatNativeRateLimits(const FString& Agent, const FAgentRateLimitData& Data, FDateTime Now)
{
	FNativeRateLimitView View;
	if (!FAgentUsageMonitor::IsAgentSupported(Agent))
	{ View.Status = LOCTEXT("Rate9f368a1e25", "Rate-limit reporting is unavailable for this chat."); return View; }
	View.bCanRefresh = true;
	if (!Data.AgentName.IsEmpty() && !Data.AgentName.Equals(Agent, ESearchCase::CaseSensitive))
	{ View.Status = LOCTEXT("Rate9afa262c19", "No cached rate-limit report for this agent. Refresh to check."); return View; }
	// An unkeyed default or partial value is never a provider-owned observation.
	if (Data.AgentName.IsEmpty())
	{ View.Status = LOCTEXT("Rate783ff381c2", "No cached rate-limit report. Refresh to check this local CLI account."); return View; }
	View.bCanRefresh = !Data.bIsLoading;
	View.bStale = Data.LastUpdated == FDateTime() || Data.LastUpdated > Now
		|| (Now - Data.LastUpdated).GetTotalSeconds() > 180 || !Data.ErrorMessage.IsEmpty();
	auto AddWindow = [&](const FText& Name, const FAgentRateLimitWindow& Window)
	{
		if (!Data.bHasData || !Window.bHasUsedPercent || !FMath::IsFinite(Window.UsedPercent)
			|| Window.UsedPercent < 0 || Window.UsedPercent > 100) return;
        FNumberFormattingOptions PercentOptions;
        PercentOptions.SetMinimumFractionalDigits(1).SetMaximumFractionalDigits(1);
        FFormatOrderedArguments Lines;
        Lines.Add(FText::Format(LOCTEXT("RateWindowUsage", "{Name}{Duration}: {Percent}% used"),
            FFormatNamedArguments{{TEXT("Name"), Name}, {TEXT("Duration"), Duration(Window.WindowDurationMinutes)},
                {TEXT("Percent"), FText::AsNumber(Window.UsedPercent, &PercentOptions)}}));
        if (Window.ResetsAt != FDateTime())
        {
            Lines.Add(FText::Format(Window.ResetsAt <= Now
                ? LOCTEXT("PastReportedReset", "Reported reset: {Time} UTC (passed; refresh to check)")
                : LOCTEXT("ReportedReset", "Reported reset: {Time} UTC"), FFormatNamedArguments{{TEXT("Time"), Timestamp(Window.ResetsAt)}}));
            if (Window.ResetsAt <= Now) View.bStale = true;
        }
        else Lines.Add(LOCTEXT("NoReportedReset", "Reset time not reported."));
        FText Line = FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines);
		View.Windows.Add(MoveTemp(Line));
	};
	AddWindow(LOCTEXT("PrimaryWindow", "Primary"), Data.Primary); AddWindow(LOCTEXT("SecondaryWindow", "Secondary"), Data.Secondary);
	const FText ModelLabel = Data.ModelSpecificLabel.IsEmpty() ? LOCTEXT("ModelWindow", "Model-specific") : FText::FromString(Data.ModelSpecificLabel.Left(64));
	AddWindow(ModelLabel, Data.ModelSpecific);
	for (const FAgentScopedRateLimit& Scoped : Data.Scoped)
		AddWindow(FText::Format(LOCTEXT("ScopedWindow", "{Model} only"), FFormatNamedArguments{{TEXT("Model"), FText::FromString(Scoped.Label.Left(64))}}), Scoped.Window);
	if (Data.LastUpdated != FDateTime()) View.Observation = FText::Format(LOCTEXT("LastReport", "Last report: {Time} UTC"), FFormatNamedArguments{{TEXT("Time"), Timestamp(Data.LastUpdated)}});
	if (Data.bIsLoading) View.Status = View.Windows.IsEmpty() ? LOCTEXT("Ratebb57850d45", "Checking usage…") : LOCTEXT("Rate8dfdef92f3", "Checking usage… Previous report shown below.");
	else if (!Data.ErrorMessage.IsEmpty()) View.Status = FText::FromString(Data.ErrorMessage.Left(1024));
	else if (View.Windows.IsEmpty()) View.Status = Data.bHasData
		? LOCTEXT("Rate55b1cc8a58", "The last response did not report valid rate-limit windows.") : LOCTEXT("Rate5fbfb24c9b", "No cached rate-limit report. Refresh to check.");
	else View.Status = View.bStale ? LOCTEXT("Rate3366b6ba7f", "Cached report may be out of date. Refresh to check current limits.") : LOCTEXT("Ratebc8ca50ddf", "Latest reported account limits.");
	return View;
}

FNativeRateLimitSource NativeRateLimitSource()
{
	FNativeRateLimitSource Source;
	Source.Read = [](const FString& Agent) { return FAgentUsageMonitor::Get().GetCachedUsage(Agent); };
	Source.Refresh = [](const FString& Agent) { return FAgentUsageMonitor::Get().RequestUsageOnce(Agent); };
	Source.Changed = &FAgentUsageMonitor::Get().OnUsageDataUpdated;
	// An automation run opens real chats; it must not read credentials or call a provider.
	Source.Watch = [](const FString& Agent) { if (!GIsAutomationTesting) FAgentUsageMonitor::Get().WatchUsage(Agent); };
	Source.Unwatch = [](const FString& Agent) { if (!GIsAutomationTesting) FAgentUsageMonitor::Get().UnwatchUsage(Agent); };
	return Source;
}

FString NativeRateLimitAgent(const FString& AgentName)
{
	FACPAgentConfig Config;
	if (AgentName.IsEmpty() || !FACPAgentManager::Get().GetAgentConfig(AgentName, Config) || Config.bIsBuiltIn || !Config.GatewayProviderId.IsEmpty()) return {};
	const bool Supported = (Config.RegistryId == TEXT("claude-acp") && ACPAgentIdentity::IsClaudeName(AgentName))
		|| (Config.RegistryId == TEXT("codex-acp") && ACPAgentIdentity::IsCodexName(AgentName));
	return Supported ? AgentName : FString();
}

class SNativeRateLimits final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeRateLimits) {} SLATE_END_ARGS()
	void Construct(const FArguments&, FString InAgent, TFunction<bool()> InCurrent, FNativeRateLimitSource InSource)
	{
		Agent = MoveTemp(InAgent); IsCurrent = MoveTemp(InCurrent); Source = MoveTemp(InSource);
		const auto& Style = FNativeChatStyle::Get();
		TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
		Body->AddSlot().AutoHeight()[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(Style.StrongFont).Text(LOCTEXT("RateLimits8ba9b8", "Rate limits"))]
			+ SHorizontalBox::Slot().AutoWidth()[SAssignNew(RefreshButton, SButton).Tag("NativeUsage.Rates.Refresh")
				.ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(5, 3)).Text(LOCTEXT("RefreshUsagea4a94d", "Refresh usage"))
				.ToolTipText(LOCTEXT("CheckTheSupportedProviderUsingThisComputerSExistingCliCredential4e4cbc", "Check the supported provider using this computer's existing CLI credentials. Does not enable periodic polling."))
				.OnClicked(this, &SNativeRateLimits::OnRefreshClicked)]];
		Body->AddSlot().AutoHeight().Padding(0, 5)[SNew(STextBlock).Font(Style.LabelFont).AutoWrapText(true)
			.Text((Agent.IsEmpty() ? LOCTEXT("SeparateFromChatTokenUsagecfe21b", "Separate from chat token usage.") : FText::Format(LOCTEXT("LocalAccountScope", "{Agent} · Local CLI account, not this chat's token usage."), FFormatNamedArguments{{TEXT("Agent"), FText::FromString(Agent)}})))];
		Body->AddSlot().AutoHeight()[SAssignNew(Status, STextBlock).Tag("NativeUsage.Rates.Status").Font(Style.LabelFont).AutoWrapText(true)];
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TSharedPtr<STextBlock> Text;
			Body->AddSlot().AutoHeight().Padding(0, 5)[SAssignNew(Text, STextBlock).Font(Style.LabelFont).AutoWrapText(true).Tag(FName(*FString::Printf(TEXT("NativeUsage.Rates.Window%d"), Index)))];
			Windows.Add(Text);
		}
		Body->AddSlot().AutoHeight()[SAssignNew(Observation, STextBlock).Font(Style.LabelFont).AutoWrapText(true).Tag("NativeUsage.Rates.Observed")];
		ChildSlot[SNew(SBorder).BorderImage(&Style.Panel).Padding(FMargin(0, 10, 0, 0))[Body]];
		if (Source.Changed) Source.Changed->AddSP(this, &SNativeRateLimits::OnChanged);
		Update();
		if (!bStopped) Clock = RegisterActiveTimer(30, FWidgetActiveTimerDelegate::CreateSP(this, &SNativeRateLimits::TickAge));
	}
	~SNativeRateLimits() { Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true;
		if (Source.Changed) Source.Changed->RemoveAll(this);
		if (const auto Timer = Clock.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		Clock.Reset(); Wake.Stop(); Source = {}; IsCurrent = {}; RefreshButton->SetEnabled(false);
	}
	const FNativeRateLimitView& GetView() const { return View; }
private:
	bool Current()
	{
		if (bStopped) return false;
		if (!IsCurrent || !IsCurrent()) { Shutdown(); Status->SetText(LOCTEXT("ChatChangedReopenUsageToInspectItsLimits665fc5", "Chat changed. Reopen Usage to inspect its limits.")); return false; }
		return true;
	}
	void Update()
	{
		if (!Current()) return;
		View = FormatNativeRateLimits(Agent, Source.Read ? Source.Read(Agent) : FAgentRateLimitData(), FDateTime::UtcNow());
		Status->SetText(View.Status); Observation->SetText(View.Observation);
		for (int32 Index = 0; Index < Windows.Num(); ++Index)
		{
			Windows[Index]->SetText(View.Windows.IsValidIndex(Index) ? View.Windows[Index] : FText());
			Windows[Index]->SetVisibility(View.Windows.IsValidIndex(Index) ? EVisibility::Visible : EVisibility::Collapsed);
		}
		RefreshButton->SetEnabled(View.bCanRefresh && bool(Source.Refresh)); Wake.Request();
	}
	FReply OnRefreshClicked() { const auto KeepAlive = SharedThis(this); Refresh(); return FReply::Handled(); }
	void Refresh()
	{
		if (!Current()) return;
		Update();
		if (bStopped || !View.bCanRefresh || !Source.Refresh) return;
		// The call can synchronously broadcast, close this popup or change the chat.
		const auto RefreshCall = Source.Refresh;
		const bool Accepted = RefreshCall(Agent);
		if (!Current()) return;
		Update();
		if (!Accepted) Status->SetText(LOCTEXT("UsageRefreshIsUnavailableOrBusyTryAgainShortly4ac06e", "Usage refresh is unavailable or busy. Try again shortly."));
	}
	void OnChanged(const FString& ChangedAgent, const FAgentRateLimitData&)
	{ if (ChangedAgent.Equals(Agent, ESearchCase::CaseSensitive)) Update(); }
	EActiveTimerReturnType TickAge(double, float) { Update(); return bStopped ? EActiveTimerReturnType::Stop : EActiveTimerReturnType::Continue; }
	FString Agent;
	FNativeRateLimitSource Source;
	TFunction<bool()> IsCurrent;
	FNativeRateLimitView View;
	TSharedPtr<STextBlock> Status, Observation;
	TArray<TSharedPtr<STextBlock>> Windows;
	TSharedPtr<SButton> RefreshButton;
	TWeakPtr<FActiveTimerHandle> Clock;
	bool bStopped = false;
	FNativeSettingsWake Wake{*this};
};
TSharedRef<SWidget> BuildNativeRateLimits(const FString& Agent, TFunction<bool()> IsCurrent, FNativeRateLimitSource Source)
{ return SNew(SNativeRateLimits, Agent, MoveTemp(IsCurrent), MoveTemp(Source)); }
void ShutdownNativeRateLimits(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeRateLimits>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
FNativeRateLimitView NativeRateLimitViewForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeRateLimits>(Widget)->GetView(); }
#endif
}

#undef LOCTEXT_NAMESPACE
