// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatOnboarding.h"
class SWidget;

namespace NeoStackNativeChat
{
using FNativeFirstUseContent = TFunction<TSharedRef<SWidget>(TAttribute<bool>, TAttribute<float>)>;
struct FNativeChatFirstUseState
{
	bool bHasSession = false, bHasRows = false, bDemo = false;
	bool bLoading = false, bLoadFailed = false, bStored = false;
	bool bStopped = false, bWorkspaceActive = true;
};
// Empty history is not first use when a current/resumed chat already owns it.
bool ShouldShowNativeChatFirstUse(const FNativeChatFirstUseState& State);

// Shared explanatory UI; action ownership remains with its caller. Constructing
// this guide does not query an app/account or begin configuration work.
// A positive authoritative outer width measures wrapping before first paint;
// zero preserves automatic wrapping for callers without a known content width.
TSharedRef<SWidget> BuildNativeChatChoiceGuide(TSharedPtr<SWidget> NativeAction = {}, TSharedPtr<SWidget> AppAction = {},
	TAttribute<float> ContentWidth = 0.f);
// ContentWidth is a maximum. The viewport supplies the actual available width
// before its scroll subtree is arranged; it never uses transcript tick geometry.
TSharedRef<SWidget> BuildNativeChatFirstUse(TAttribute<bool> IsCurrent, TAttribute<float> ContentWidth,
	TFunction<TSharedRef<SWidget>(TAttribute<bool>)> NativeMenu, FSimpleDelegate OpenConnections,
	TSharedPtr<FNativeOnboardingJourney> Journey = {}, FNativeOnboardingActions JourneyActions = {}, FNativeFirstUseContent NativeContent = {});
// Retire owned setup/tutorial work before releasing the surface. A retained
// Slate child cannot reopen a tutorial, change route or launch an agent after this.
void ShutdownNativeChatFirstUse(const TSharedRef<SWidget>& Widget);
// Focus the current mounted page's first enabled action using Slate navigation.
// Does not navigate, start setup, or focus a hidden/retired first-use surface.
bool FocusNativeChatFirstUse(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
struct FNativeFirstUseLayout;
FNativeFirstUseLayout NativeFirstUseLayoutForTest(const TSharedRef<SWidget>& Widget);
#endif
}
