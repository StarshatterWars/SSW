// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativeUsageView
{
	FText Label = NSLOCTEXT("NeoStack.NativeUsage", "Usage", "Usage");
	FText Detail = NSLOCTEXT("NeoStack.NativeUsage", "NotReported", "This agent has not reported usage for this connection.");
	TOptional<float> ContextFraction;
	bool bHasUsage = false;
	bool operator==(const FNativeUsageView& Other) const
	{ return Label.EqualTo(Other.Label) && Detail.EqualTo(Other.Detail) && ContextFraction == Other.ContextFraction && bHasUsage == Other.bHasUsage; }
};
// Formats a fixed set of reported scalar fields, never scans per-model arrays.
// Gateway totals describe this connection and do not provide a last-turn cost.
FNativeUsageView FormatNativeUsage(const FACPUsageData& Usage, bool bGateway);
TSharedRef<SWidget> BuildNativeUsageIndicator();
void SetNativeUsageSession(const TSharedRef<SWidget>& Widget, const FString& SessionId);
void ShutdownNativeUsageIndicator(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
struct FNativeRateLimitSource;
TSharedRef<SWidget> BuildNativeUsageWithRatesForTest(FString Agent, const FNativeRateLimitSource& Source);
FNativeUsageView NativeUsageViewForTest(const TSharedRef<SWidget>& Widget);
bool ApplyNativeUsageForTest(const TSharedRef<SWidget>& Widget, const FString& SessionId, const FACPUsageData& Usage, bool bGateway = false);
#endif
}
