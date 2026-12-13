// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatRateLimits.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeUsagePillWindow
{
	FText Label, Reset;
	int32 Percent = 0;
};
struct FNativeUsagePillView
{
	// Hidden until this agent's local CLI account has a report or a fetch in flight.
	bool bVisible = false, bHasWindows = false;
	// The tightest account-wide window (session, all models): the limit that
	// stops every model. A single model's weekly limit is a row, not the number.
	int32 PeakPercent = 0;
	FText Label, Title, Plan, Error, Updated, ExtraAmount;
	TArray<FNativeUsagePillWindow> Windows;
	TOptional<float> ExtraFraction;
};
// Reads session, all-models and every scoped window; missing and invalid utilization never become zero.
FNativeUsagePillView FormatNativeUsagePill(const FString& Agent, const FAgentRateLimitData& Data, FDateTime Now);
// The account-limit meter in the chat header. While it shows an agent it keeps
// that agent polled, so the number stays current without a click.
TSharedRef<SWidget> BuildNativeUsagePill(FNativeRateLimitSource Source = NativeRateLimitSource());
// Pass the chat's agent name; unsupported and empty names hide the pill and release its polling.
void SetNativeUsagePillAgent(const TSharedRef<SWidget>& Widget, const FString& Agent);
void ShutdownNativeUsagePill(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
FNativeUsagePillView NativeUsagePillViewForTest(const TSharedRef<SWidget>& Widget);
TSharedRef<SWidget> NativeUsagePillMeterForTest(const TSharedRef<SWidget>& Widget);
void TickNativeUsagePillForTest(const TSharedRef<SWidget>& Widget, FDateTime Now);
#endif
}
