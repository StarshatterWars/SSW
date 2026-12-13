// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
class SWidget;
namespace NeoStackNativeChat
{
struct FNativePlanGoalView
{
	FText Summary, GoalDetail; FString Feedback;
	TArray<FACPPlanEntry> Entries;
	bool bVisible = false, bCanPause = false, bCanClear = false, bPending = false;
	bool bTruncated = false;
};
FNativePlanGoalView FormatNativePlanGoal(const FRuntimeHostSessionBridge::FPlanGoalState& State,
	const FString& ProviderId, bool bRuntimeReady);
// A compact strip; no plan/goal means collapsed. No provider work starts on view.
TSharedRef<SWidget> BuildNativePlanGoal();
void SetNativePlanGoalSession(const TSharedRef<SWidget>& Widget, const FString& SessionId);
void ShutdownNativePlanGoal(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
FNativePlanGoalView NativePlanGoalViewForTest(const TSharedRef<SWidget>& Widget);
bool ApplyNativePlanGoalForTest(const TSharedRef<SWidget>& Widget, const FString& SessionId,
	const FRuntimeHostSessionBridge::FPlanGoalState& State, const FString& ProviderId, bool bReady = true);
void ExpandNativePlanGoalForTest(const TSharedRef<SWidget>& Widget, bool bExpanded);
#endif
}
