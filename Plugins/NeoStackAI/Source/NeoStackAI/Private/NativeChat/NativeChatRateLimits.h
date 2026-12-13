// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentUsageMonitor.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeRateLimitView
{
	FText Status, Observation;
	TArray<FText> Windows;
	bool bCanRefresh = false, bStale = false;
};
// Reads at most three windows; missing and invalid utilization never become zero.
FNativeRateLimitView FormatNativeRateLimits(const FString& Agent, const FAgentRateLimitData& Data, FDateTime Now);
struct FNativeRateLimitSource
{
	TFunction<FAgentRateLimitData(const FString&)> Read;
	TFunction<bool(const FString&)> Refresh;
	// A visible header meter keeps its agent polled for as long as it shows it.
	// Counted per agent by the monitor, so panes never take polling from each
	// other. Every Watch is paired with one Unwatch. The popup stays cache-only.
	TFunction<void(const FString&)> Watch, Unwatch;
	FOnAgentUsageDataUpdated* Changed = nullptr;
};
FNativeRateLimitSource NativeRateLimitSource();
// The name back when this configured agent signs in through a local Claude or
// Codex CLI account, which is the only account these limits describe.
FString NativeRateLimitAgent(const FString& AgentName);
TSharedRef<SWidget> BuildNativeRateLimits(const FString& Agent, TFunction<bool()> IsCurrent, FNativeRateLimitSource Source);
void ShutdownNativeRateLimits(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
FNativeRateLimitView NativeRateLimitViewForTest(const TSharedRef<SWidget>& Widget);
#endif
}
