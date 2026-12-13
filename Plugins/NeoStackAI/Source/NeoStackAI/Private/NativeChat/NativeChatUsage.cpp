// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatUsage.h"
#include "NativeChat/NativeChatRateLimits.h"
#include "NativeChat/NativeChatMeter.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeSettingsWake.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Chat/ChatSessionManager.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeUsage"

namespace NeoStackNativeChat
{
namespace
{
FString CompactTokens(int64 Tokens)
{
	if (Tokens >= 1000000000) return FString::Printf(TEXT("%.1fb"), double(Tokens) / 1000000000.0);
	if (Tokens >= 1000000) return FString::Printf(TEXT("%.1fm"), double(Tokens) / 1000000.0);
	if (Tokens >= 1000) return FString::Printf(TEXT("%.1fk"), double(Tokens) / 1000.0);
	return FString::Printf(TEXT("%lld"), Tokens);
}
FText Money(double Amount, const FString& Currency)
{
    FNumberFormattingOptions Options; Options.SetMinimumFractionalDigits(4).SetMaximumFractionalDigits(4).SetUseGrouping(false);
    const FText Number = FText::AsNumber(Amount, &Options);
    const FString Code = Currency.Left(4).ToUpper();
    if (Code == TEXT("USD")) return FText::Format(LOCTEXT("Usd", "${Amount}"), FFormatNamedArguments{{TEXT("Amount"), Number}});
    bool Valid = Currency.Len() == 3;
    for (const TCHAR C : Code) Valid &= C >= TEXT('A') && C <= TEXT('Z');
    return FText::Format(LOCTEXT("OtherCurrency", "{Amount} {Currency}"), FFormatNamedArguments{{TEXT("Amount"), Number}, {TEXT("Currency"), Valid ? FText::AsCultureInvariant(Code) : LOCTEXT("CurrencyUnavailable", "(currency unavailable)")}});
}
bool PositiveCost(double Amount) { return FMath::IsFinite(Amount) && Amount > 0; }
}

FNativeUsageView FormatNativeUsage(const FACPUsageData& Usage, bool bGateway)
{
	FNativeUsageView Result;
	FFormatOrderedArguments Lines;
	auto Count = [&Lines](const FText& Name, int64 Value)
	{ if (Value > 0) Lines.Add(FText::Format(LOCTEXT("CountLine", "{Name}: {Count}"), FFormatNamedArguments{{TEXT("Name"), Name}, {TEXT("Count"), Value}})); };
	// The older-format snapshot cannot distinguish missing zero fields from reported
	// zero. Do not turn that ambiguity into a fabricated 0% or free-cost claim.
	if (Usage.ContextSize > 0 && Usage.ContextUsed > 0)
	{
		const double Ratio = double(Usage.ContextUsed) / Usage.ContextSize;
		Result.ContextFraction = float(FMath::Clamp(Ratio, 0.0, 1.0));
		Result.Label = Ratio > 1.0 ? LOCTEXT("OverContext", "Context >100%") : FText::Format(LOCTEXT("ContextPercent", "Context {Percent}%"), FFormatNamedArguments{{TEXT("Percent"), FMath::RoundToInt(Ratio * 100.0)}});
		if (Ratio <= 1.0)
		{
			const int32 UsedPercent = int32(FMath::RoundToInt(Ratio * 100.0));
			Lines.Add(FText::Format(LOCTEXT("ContextUsedLeft", "{Used}% used · {Left}% left"), FFormatNamedArguments{{TEXT("Used"), UsedPercent}, {TEXT("Left"), 100 - UsedPercent}}));
		}
		Lines.Add(FText::Format(LOCTEXT("ContextTokens", "Context: {Used} / {Capacity} tokens"), FFormatNamedArguments{{TEXT("Used"), Usage.ContextUsed}, {TEXT("Capacity"), Usage.ContextSize}}));
	}
	else if (Usage.ContextSize > 0) Count(LOCTEXT("Usagec1e867ac", "Context capacity"), Usage.ContextSize);
	const int64 Total = Usage.TotalTokens > 0 ? int64(Usage.TotalTokens)
		: int64(FMath::Max(0, Usage.InputTokens)) + FMath::Max(0, Usage.OutputTokens);
	if (!Result.ContextFraction && Total > 0) Result.Label = FText::Format(LOCTEXT("TokenCount", "{Count} tokens"), FFormatNamedArguments{{TEXT("Count"), FText::AsCultureInvariant(CompactTokens(Total))}});
	Count(LOCTEXT("Usage0c023aae", "Reported tokens"), Total);
	Count(LOCTEXT("Usageb568d47f", "Input"), Usage.InputTokens); Count(LOCTEXT("Usage4bed3361", "Output"), Usage.OutputTokens);
	Count(LOCTEXT("Usage62df4f2a", "Cache read"), Usage.CacheReadTokens); Count(LOCTEXT("Usage4836623f", "Cache written"), Usage.CacheCreationTokens);
	if (Usage.CacheReadTokens <= 0 && Usage.CacheCreationTokens <= 0) Count(LOCTEXT("Usageb169be96", "Cached"), Usage.CachedTokens);
	Count(LOCTEXT("Usagee272c597", "Reasoning"), Usage.ReasoningTokens);
	if (PositiveCost(Usage.CostAmount))
	{
		Lines.Add(FText::Format(LOCTEXT("ReportedCost", "Reported cost: {Cost}"), FFormatNamedArguments{{TEXT("Cost"), Money(Usage.CostAmount, Usage.CostCurrency)}}));
		if (!Result.ContextFraction && Total <= 0) Result.Label = Money(Usage.CostAmount, Usage.CostCurrency);
	}
	if (!bGateway && PositiveCost(Usage.TurnCostUSD)) Lines.Add(FText::Format(LOCTEXT("LastPromptCost", "Last prompt cost: {Cost}"), FFormatNamedArguments{{TEXT("Cost"), Money(Usage.TurnCostUSD, TEXT("USD"))}}));
	if (!bGateway) { Count(LOCTEXT("Usage4db78110", "Last prompt agentic turns"), Usage.NumTurns); Count(LOCTEXT("Usage3f64641b", "Last prompt duration (ms)"), Usage.DurationMs); }
	Result.bHasUsage = !Lines.IsEmpty();
	if (Result.bHasUsage)
	{
		const FText Scope = bGateway
			? LOCTEXT("ConnectionAccounting", "Reported during this connection. Restoring a saved chat starts new accounting; these are not lifetime totals. Missing values are omitted. Account rate limits are separate.")
			: LOCTEXT("AgentAccounting", "Latest values reported by this agent. Context, token counts and cost can cover different intervals. Missing values are omitted. Account rate limits are separate.");
		Result.Detail = FText::Format(LOCTEXT("UsageDetails", "{Values}\n\n{Scope}"), FFormatNamedArguments{{TEXT("Values"), FText::Join(FText::AsCultureInvariant(TEXT("\n")), Lines)}, {TEXT("Scope"), Scope}});
	}
	return Result;
}

class SNativeUsageIndicator final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeUsageIndicator) {}
#if WITH_DEV_AUTOMATION_TESTS
		SLATE_ARGUMENT(TOptional<FNativeRateLimitSource>, RateSource)
		SLATE_ARGUMENT(FString, RateAgent)
#endif
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
#if WITH_DEV_AUTOMATION_TESTS
		FixtureRateSource = Args._RateSource; FixtureRateAgent = Args._RateAgent;
#endif
		SetVisibility(EVisibility::Collapsed);
		const auto& Style = FNativeChatStyle::Get();
		Ring = BuildNativeMeterRing(14);
		ChildSlot[SNew(SBox).WidthOverride(112).VAlign(VAlign_Center)
			[SAssignNew(Menu, SComboButton).ComboButtonStyle(&Style.ComboButton).HasDownArrow(false).ContentPadding(FMargin(4, 2))
				.Tag("NativeChat.Usage").MenuPlacement(MenuPlacement_AboveAnchor)
				.ToolTipText_Lambda([this] { return View.Detail; })
				.OnMenuOpenChanged(this, &SNativeUsageIndicator::OnMenuOpenChanged)
				.OnGetMenuContent(this, &SNativeUsageIndicator::BuildDetails)
				.ButtonContent()
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 5, 0)[Ring.ToSharedRef()]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[SAssignNew(Label, STextBlock).Font(Style.LabelFont).Text(View.Label)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]]];
		ApplyMeters();
		FACPAgentManager::Get().OnAgentMessage.AddSP(this, &SNativeUsageIndicator::OnMessage);
		FACPSessionManager::Get().OnSessionClosed.AddSP(this, &SNativeUsageIndicator::OnClosed);
	}
	~SNativeUsageIndicator()
	{ Shutdown(); }
	void Shutdown()
	{
		if (bStopped) return;
		bStopped = true; CloseRates();
		if (Menu) { Menu->SetIsOpen(false); Menu->SetEnabled(false); }
		FACPAgentManager::Get().OnAgentMessage.RemoveAll(this);
		FACPSessionManager::Get().OnSessionClosed.RemoveAll(this);
		Wake.Stop();
	}
	void SetSession(const FString& Id)
	{
		if (bStopped || SessionId == Id) return;
		Menu->SetIsOpen(false); CloseRates();
		SessionId = Id;
		SetVisibility(Id.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		Wake.Request();
		if (const auto* Usage = FRuntimeHostSessionBridge::Get().FindSessionUsage(Id)) { Update(FormatNativeUsage(*Usage, false)); return; }
		if (const auto Session = FChatSessionManager::Get().FindSession(Id))
		{
			const auto& Source = Session->GetSessionUsage();
			FACPUsageData Usage; Usage.InputTokens = Source.InputTokens; Usage.OutputTokens = Source.OutputTokens;
			Usage.TotalTokens = Source.TotalTokens; Usage.CachedTokens = Source.CachedTokens; Usage.ReasoningTokens = Source.ReasoningTokens;
			Usage.CostAmount = Source.CostAmount; Usage.CostCurrency = Source.CostCurrency;
			Update(FormatNativeUsage(Usage, true)); return;
		}
		Update(FNativeUsageView());
	}
	bool Apply(const FString& Id, const FACPUsageData& Usage, bool bGateway)
	{ return !bStopped && !SessionId.IsEmpty() && SessionId == Id && Update(FormatNativeUsage(Usage, bGateway)); }
	const FNativeUsageView& GetView() const { return View; }
private:
	bool Update(FNativeUsageView Next)
	{
		if (View == Next) return false;
		View = MoveTemp(Next); Label->SetText(View.Label); ApplyMeters();
		if (auto Details = DetailsText.Pin()) Details->SetText(View.Detail);
		Wake.Request(); return true;
	}
	void OnMessage(const FString& Id, const FString&, const FACPSessionUpdate& UpdateMessage)
	{
		if (Id != SessionId || UpdateMessage.UpdateType != EACPUpdateType::UsageUpdate) return;
		// The outer session identity is authoritative; gateway events can carry a
		// generic agent label. The bridge cache also preserves optional prior cost.
		if (const auto* Usage = FRuntimeHostSessionBridge::Get().FindSessionUsage(Id)) Apply(Id, *Usage, false);
		else Apply(Id, UpdateMessage.Usage, FChatSessionManager::Get().FindSession(Id).IsValid());
	}
	// The ring and the popup bar share one colour rule with the reported fraction.
	void ApplyMeters()
	{
		const FLinearColor Color = View.ContextFraction ? NativeContextColor(*View.ContextFraction * 100.0) : NativeMeterIdleColor();
		Ring->SetVisibility(View.ContextFraction ? EVisibility::Visible : EVisibility::Collapsed);
		SetNativeMeter(Ring.ToSharedRef(), View.ContextFraction, Color);
		if (const auto Bar = DetailsBar.Pin())
		{
			Bar->SetVisibility(View.ContextFraction ? EVisibility::Visible : EVisibility::Collapsed);
			SetNativeMeter(Bar.ToSharedRef(), View.ContextFraction, Color);
		}
	}
	void OnClosed(const FString& Id) { if (Id == SessionId) SetSession(FString()); }
	FString RateAgent() const
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (FixtureRateSource) return SessionId.IsEmpty() ? FString() : FixtureRateAgent;
#endif
		const auto* Session = FACPSessionManager::Get().GetActiveSession(SessionId);
		return Session ? NativeRateLimitAgent(Session->Metadata.AgentName) : FString();
	}
	void OnMenuOpenChanged(bool bOpen) { if (!bOpen) CloseRates(); }
	void CloseRates()
	{
		if (auto Panel = RatePanel.Pin()) ShutdownNativeRateLimits(Panel.ToSharedRef());
		RatePanel.Reset();
	}
	TSharedRef<SWidget> BuildDetails()
	{
		if (bStopped || SessionId.IsEmpty()) return SNullWidget::NullWidget;
		CloseRates();
		const FString SelectedSession = SessionId, SelectedAgent = RateAgent();
		const TWeakPtr<SNativeUsageIndicator> Weak = SharedThis(this);
		FNativeRateLimitSource Source = NativeRateLimitSource();
#if WITH_DEV_AUTOMATION_TESTS
		if (FixtureRateSource) Source = *FixtureRateSource;
#endif
		const auto Rates = BuildNativeRateLimits(SelectedAgent, [Weak, SelectedSession, SelectedAgent]
		{ const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->SessionId == SelectedSession && Self->RateAgent() == SelectedAgent; }, MoveTemp(Source));
		RatePanel = Rates;
		TSharedPtr<STextBlock> Text;
		const TSharedRef<SWidget> Bar = BuildNativeMeterBar(6);
		auto Box = SNew(SBox).WidthOverride(290).MaxDesiredHeight(380)
			[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)
				[SNew(SScrollBox)
					+ SScrollBox::Slot().Padding(0, 0, 0, 8)[Bar]
					+ SScrollBox::Slot()[SAssignNew(Text, STextBlock).Text(View.Detail).Font(FNativeChatStyle::Get().LabelFont).AutoWrapText(true)]
					+ SScrollBox::Slot()[Rates]]];
		DetailsText = Text; DetailsBar = Bar; ApplyMeters(); return Box;
	}
	TSharedPtr<SComboButton> Menu;
	TWeakPtr<SWidget> RatePanel;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FNativeRateLimitSource> FixtureRateSource;
	FString FixtureRateAgent;
#endif

	FString SessionId;
	bool bStopped = false;
	FNativeUsageView View;
	TSharedPtr<STextBlock> Label;
	TWeakPtr<STextBlock> DetailsText;
	TSharedPtr<SWidget> Ring;
	TWeakPtr<SWidget> DetailsBar;
	FNativeSettingsWake Wake{*this};
};

TSharedRef<SWidget> BuildNativeUsageIndicator() { return SNew(SNativeUsageIndicator); }
void SetNativeUsageSession(const TSharedRef<SWidget>& Widget, const FString& Id)
{ StaticCastSharedRef<SNativeUsageIndicator>(Widget)->SetSession(Id); }
void ShutdownNativeUsageIndicator(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeUsageIndicator>(Widget)->Shutdown(); }
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeUsageWithRatesForTest(FString Agent, const FNativeRateLimitSource& Source)
{ return SNew(SNativeUsageIndicator).RateAgent(MoveTemp(Agent)).RateSource(Source); }
FNativeUsageView NativeUsageViewForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeUsageIndicator>(Widget)->GetView(); }
bool ApplyNativeUsageForTest(const TSharedRef<SWidget>& Widget, const FString& Id, const FACPUsageData& Usage, bool bGateway)
{ return StaticCastSharedRef<SNativeUsageIndicator>(Widget)->Apply(Id, Usage, bGateway); }
#endif
}

#undef LOCTEXT_NAMESPACE
