// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatUsagePill.h"
#include "NativeChat/NativeChatMeter.h"
#include "NativeChat/NativeChatSignals.h"
#include "NativeChat/NativeChatUsage.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include <limits>

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUsagePillViewTest, "NeoStack.NativeChat.Usage.PillValuesAndIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeUsagePillViewTest::RunTest(const FString&)
{
	const FDateTime Now(2026, 9, 17, 12, 0, 0);
	FAgentRateLimitData Data; Data.AgentName = TEXT("Claude Agent");
	TestFalse(TEXT("No report and no fetch keeps the header clear"), FormatNativeUsagePill(Data.AgentName, Data, Now).bVisible);
	Data.bIsLoading = true;
	auto View = FormatNativeUsagePill(Data.AgentName, Data, Now);
	TestTrue(TEXT("A first fetch shows a pending pill without a number"), View.bVisible && !View.bHasWindows && !View.Label.ToString().Contains(TEXT("%")));
	TestFalse(TEXT("An unsupported agent never shows another account's limits"), FormatNativeUsagePill(TEXT("Local & BYOK"), Data, Now).bVisible);
	TestFalse(TEXT("A foreign snapshot is rejected"), FormatNativeUsagePill(TEXT("Codex CLI"), Data, Now).bVisible);

	Data.bIsLoading = false; Data.bHasData = true; Data.LastUpdated = Now - FTimespan::FromSeconds(4);
	Data.Primary.WindowDurationMinutes = 300;
	TestFalse(TEXT("A duration alone cannot become a zero meter"), FormatNativeUsagePill(Data.AgentName, Data, Now).bVisible);
	Data.Primary.bHasUsedPercent = true; Data.Primary.UsedPercent = 0;
	View = FormatNativeUsagePill(Data.AgentName, Data, Now);
	TestTrue(TEXT("A reported zero is a real value"), View.bVisible && View.bHasWindows && View.Label.ToString() == TEXT("0%"));

	Data.Primary.UsedPercent = 42; Data.Primary.ResetsAt = Now + FTimespan(2, 14, 30);
	Data.Secondary.bHasUsedPercent = true; Data.Secondary.UsedPercent = 73.4; Data.Secondary.WindowDurationMinutes = 10080;
	Data.Secondary.ResetsAt = Now + FTimespan(3, 1, 5, 0);
	Data.ModelSpecific.bHasUsedPercent = true; Data.ModelSpecific.UsedPercent = 12; Data.ModelSpecific.WindowDurationMinutes = 10080;
	Data.ModelSpecific.ResetsAt = Now - FTimespan::FromMinutes(1);
	Data.ModelSpecificLabel = TEXT("Opus"); Data.PlanType = TEXT("Max");
	View = FormatNativeUsagePill(Data.AgentName, Data, Now);
	TestEqual(TEXT("The pill shows the tightest account-wide window, the limit hit first"), View.PeakPercent, 73);
	TestEqual(TEXT("Peak label"), View.Label.ToString(), FString(TEXT("73%")));
	Data.ModelSpecific.UsedPercent = 100;
	TestEqual(TEXT("An exhausted single-model window stays a row and does not become the number"), FormatNativeUsagePill(Data.AgentName, Data, Now).PeakPercent, 73);
	Data.ModelSpecific.UsedPercent = 12;
	if (!TestEqual(TEXT("Every valid window is listed"), View.Windows.Num(), 3)) return false;
	TestEqual(TEXT("Session window names its length"), View.Windows[0].Label.ToString(), FString(TEXT("Session (5h)")));
	TestEqual(TEXT("Weekly window names its length"), View.Windows[1].Label.ToString(), FString(TEXT("All models (7d)")));
	TestEqual(TEXT("Model window carries the reported model"), View.Windows[2].Label.ToString(), FString(TEXT("Opus only (7d)")));
	TestEqual(TEXT("Reset is a countdown, not a timestamp"), View.Windows[0].Reset.ToString(), FString(TEXT("Resets in 2h 14m")));
	TestEqual(TEXT("Long resets count days"), View.Windows[1].Reset.ToString(), FString(TEXT("Resets in 3d 1h")));
	TestEqual(TEXT("A passed reset never claims remaining time"), View.Windows[2].Reset.ToString(), FString(TEXT("Resets now")));
	TestEqual(TEXT("Plan badge"), View.Plan.ToString(), FString(TEXT("Max")));
	TestEqual(TEXT("Fresh report age"), View.Updated.ToString(), FString(TEXT("Updated just now")));
	Data.LastUpdated = Now - FTimespan::FromSeconds(42);
	TestEqual(TEXT("Seconds age"), FormatNativeUsagePill(Data.AgentName, Data, Now).Updated.ToString(), FString(TEXT("Updated 42s ago")));
	Data.LastUpdated = Now - FTimespan::FromSeconds(200);
	TestEqual(TEXT("Minutes age"), FormatNativeUsagePill(Data.AgentName, Data, Now).Updated.ToString(), FString(TEXT("Updated 3m ago")));

	Data.Secondary.UsedPercent = std::numeric_limits<double>::infinity(); Data.ModelSpecific.UsedPercent = 101;
	View = FormatNativeUsagePill(Data.AgentName, Data, Now);
	TestTrue(TEXT("Non-finite and out-of-range windows are dropped, not clamped"), View.Windows.Num() == 1 && View.PeakPercent == 42);
	Data.ErrorMessage = TEXT("Authentication unavailable");
	View = FormatNativeUsagePill(Data.AgentName, Data, Now);
	TestTrue(TEXT("An error keeps the last report and explains itself"), View.bVisible && View.PeakPercent == 42 && View.Error.ToString().Contains(TEXT("Authentication")));

	TestFalse(TEXT("Disabled overage shows no spend row"), View.ExtraFraction.IsSet());
	Data.ExtraUsage.bIsEnabled = true; Data.ExtraUsage.UsedAmount = 12.5; Data.ExtraUsage.LimitAmount = 50;
	View = FormatNativeUsagePill(Data.AgentName, Data, Now);
	TestTrue(TEXT("Overage spend is a fraction of its limit"), View.ExtraFraction.IsSet() && FMath::IsNearlyEqual(*View.ExtraFraction, 0.25f));
	TestEqual(TEXT("Overage spend names both amounts"), View.ExtraAmount.ToString(), FString(TEXT("$12.50 / $50.00")));
	Data.ExtraUsage.UsedAmount = std::numeric_limits<double>::quiet_NaN();
	TestFalse(TEXT("A non-finite spend is unavailable"), FormatNativeUsagePill(Data.AgentName, Data, Now).ExtraFraction.IsSet());

	TestTrue(TEXT("Account limits turn yellow at 60 and red at 85"), NativeRateLimitColor(59.9) != NativeRateLimitColor(60)
		&& NativeRateLimitColor(84.9) == NativeRateLimitColor(60) && NativeRateLimitColor(85) != NativeRateLimitColor(60));
	TestTrue(TEXT("Context turns yellow at 50 and red at 80"), NativeContextColor(49) == NativeRateLimitColor(0)
		&& NativeContextColor(50) == NativeRateLimitColor(60) && NativeContextColor(80) == NativeRateLimitColor(100));

	FACPUsageData Usage; Usage.ContextSize = 200000; Usage.ContextUsed = 84000;
	TestTrue(TEXT("Context detail states what is left"), FormatNativeUsage(Usage, false).Detail.ToString().Contains(TEXT("42% used · 58% left")));
	Usage.ContextUsed = 250000;
	TestFalse(TEXT("Over-capacity context never reports a negative remainder"), FormatNativeUsage(Usage, false).Detail.ToString().Contains(TEXT("% left")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeUsagePillPollingTest, "NeoStack.NativeChat.Usage.PillPollingOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeUsagePillPollingTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	const FDateTime Now = FDateTime::UtcNow();
	FAgentRateLimitData Data; Data.AgentName = TEXT("Claude Agent"); Data.bHasData = true; Data.LastUpdated = Now;
	Data.Primary.bHasUsedPercent = true; Data.Primary.UsedPercent = 42;
	FOnAgentUsageDataUpdated Signal; TArray<FString> Watched, Unwatched; int32 Refreshes = 0;
	FNativeRateLimitSource Source; Source.Changed = &Signal;
	Source.Read = [&](const FString& Agent) { return Agent == TEXT("Claude Agent") ? Data : FAgentRateLimitData(); };
	Source.Refresh = [&](const FString&) { ++Refreshes; return true; };
	Source.Watch = [&](const FString& Agent) { Watched.Add(Agent); };
	Source.Unwatch = [&](const FString& Agent) { Unwatched.Add(Agent); };
	const auto Pill = BuildNativeUsagePill(Source);
	TestTrue(TEXT("No chat, no meter and no polling"), !Pill->GetVisibility().IsVisible() && Watched.IsEmpty());

	SetNativeUsagePillAgent(Pill, TEXT("Claude Agent"));
	TestTrue(TEXT("Showing a supported agent watches exactly that agent"), Watched.Num() == 1 && Watched[0] == TEXT("Claude Agent") && Unwatched.IsEmpty());
	TestTrue(TEXT("A cached report shows at once"), Pill->GetVisibility().IsVisible() && NativeUsagePillViewForTest(Pill).Label.ToString() == TEXT("42%"));
	const auto Meter = NativeUsagePillMeterForTest(Pill);
	TestTrue(TEXT("The bar carries the reported fraction"), NativeMeterFractionForTest(Meter).IsSet() && FMath::IsNearlyEqual(*NativeMeterFractionForTest(Meter), 0.42f));
	TestTrue(TEXT("Below 60 percent is green"), NativeMeterColorForTest(Meter) == NativeRateLimitColor(0));
	SetNativeUsagePillAgent(Pill, TEXT("Claude Agent"));
	TestEqual(TEXT("Re-selecting the same agent does not watch twice"), Watched.Num(), 1);

	FAgentRateLimitData Foreign; Foreign.AgentName = TEXT("Codex CLI"); Foreign.bHasData = true;
	Foreign.Primary.bHasUsedPercent = true; Foreign.Primary.UsedPercent = 99;
	Signal.Broadcast(Foreign.AgentName, Foreign);
	TestEqual(TEXT("Another provider's event cannot replace this meter"), NativeUsagePillViewForTest(Pill).PeakPercent, 42);
	Data.Primary.UsedPercent = 90; Signal.Broadcast(Data.AgentName, Data);
	TestTrue(TEXT("A polled update lands without a click and turns red"), NativeUsagePillViewForTest(Pill).PeakPercent == 90
		&& NativeMeterColorForTest(Meter) == NativeRateLimitColor(100));
	TestEqual(TEXT("Updates never came from a manual refresh"), Refreshes, 0);

	TickNativeUsagePillForTest(Pill, Now + FTimespan::FromSeconds(200));
	TestTrue(TEXT("The clock refreshes the age label without touching polling"), Watched.Num() == 1 && Unwatched.IsEmpty()
		&& NativeUsagePillViewForTest(Pill).Updated.ToString() == TEXT("Updated 3m ago"));

	// Review of #183: one pane must never take or stop another pane's polling.
	SetNativeUsagePillAgent(Pill, TEXT("Codex CLI"));
	TestTrue(TEXT("Changing agent releases the old watch and takes the new one, once each"),
		Unwatched.Num() == 1 && Unwatched[0] == TEXT("Claude Agent") && Watched.Num() == 2 && Watched[1] == TEXT("Codex CLI"));
	SetNativeUsagePillAgent(Pill, TEXT("Local & BYOK"));
	TestTrue(TEXT("An agent without a local CLI account hides the meter and releases only its own watch"), !Pill->GetVisibility().IsVisible()
		&& Unwatched.Num() == 2 && Unwatched[1] == TEXT("Codex CLI") && Watched.Num() == 2);
	SetNativeUsagePillAgent(Pill, FString());
	TestEqual(TEXT("A meter that watches nothing has nothing to release"), Unwatched.Num(), 2);
	SetNativeUsagePillAgent(Pill, TEXT("Claude Agent"));
	TestEqual(TEXT("Coming back watches again"), Watched.Num(), 3);
	ShutdownNativeUsagePill(Pill);
	TestTrue(TEXT("Shutdown releases its one watch and its subscription"), Unwatched.Num() == 3 && Unwatched[2] == TEXT("Claude Agent") && !Signal.IsBound());
	ShutdownNativeUsagePill(Pill); SetNativeUsagePillAgent(Pill, TEXT("Claude Agent"));
	TestTrue(TEXT("A stopped meter neither watches nor releases again"), Watched.Num() == 3 && Unwatched.Num() == 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatSignalsTest, "NeoStack.NativeChat.Signals.RowStateAndPermissionTone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeChatSignalsTest::RunTest(const FString&)
{
	FNativeSessionSignalState State;
	TestTrue(TEXT("An idle chat shows nothing"), ResolveNativeSessionSignal(State) == ENativeSessionSignal::None);
	State.bFinished = true;
	TestTrue(TEXT("A background chat that completed is marked finished"), ResolveNativeSessionSignal(State) == ENativeSessionSignal::Finished);
	State.bBusy = true;
	TestTrue(TEXT("A new prompt replaces the finished mark"), ResolveNativeSessionSignal(State) == ENativeSessionSignal::Working);
	State.bConnecting = true;
	TestTrue(TEXT("Connecting outranks working"), ResolveNativeSessionSignal(State) == ENativeSessionSignal::Connecting);
	State.bError = true;
	TestTrue(TEXT("An error outranks progress"), ResolveNativeSessionSignal(State) == ENativeSessionSignal::Error);
	State.bAttention = true;
	TestTrue(TEXT("A chat waiting on the user outranks everything"), ResolveNativeSessionSignal(State) == ENativeSessionSignal::Attention);
	TestTrue(TEXT("Working is blue, finished is green, waiting is amber, failed is red"),
		NativeSessionSignalColor(ENativeSessionSignal::Working) == FNativeChatStyle::Working()
		&& NativeSessionSignalColor(ENativeSessionSignal::Finished) == FNativeChatStyle::Allow()
		&& NativeSessionSignalColor(ENativeSessionSignal::Attention) == FNativeChatStyle::Attention()
		&& NativeSessionSignalColor(ENativeSessionSignal::Error) == FNativeChatStyle::Reject());

	TestTrue(TEXT("Both allow kinds are green"), NativePermissionTone(TEXT("allow_once")) == ENativePermissionTone::Allow
		&& NativePermissionTone(TEXT("allow_always")) == ENativePermissionTone::Allow);
	TestTrue(TEXT("Both reject kinds are red"), NativePermissionTone(TEXT("reject_once")) == ENativePermissionTone::Reject
		&& NativePermissionTone(TEXT("reject_always")) == ENativePermissionTone::Reject);
	TestTrue(TEXT("An unknown kind is never guessed from its wording"), NativePermissionTone(TEXT("allow")) == ENativePermissionTone::Neutral
		&& NativePermissionTone(TEXT("")) == ENativePermissionTone::Neutral && NativePermissionTone(TEXT("Yes, allow")) == ENativePermissionTone::Neutral);
	TestTrue(TEXT("Leaving plan mode is a go-ahead"), IsNativePlanReadyRequest(TEXT("toolu_ExitPlanMode_1"), TEXT(""))
		&& IsNativePlanReadyRequest(TEXT(""), TEXT("Ready to code?")));
	TestFalse(TEXT("An ordinary tool call is not a plan approval"), IsNativePlanReadyRequest(TEXT("toolu_edit_1"), TEXT("Edit Blueprint BP_Door")));
	return true;
}
}
#endif
