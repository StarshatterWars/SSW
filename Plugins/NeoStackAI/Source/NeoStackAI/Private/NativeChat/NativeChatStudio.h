// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
namespace NeoStackNativeChat
{
class FNativeStudioState;
// Starts inactive. The owning navigation surface explicitly activates the page.
TSharedRef<SWidget> BuildNativeChatStudio(FSimpleDelegate OpenAccount = {});
void SetNativeChatStudioActive(const TSharedRef<SWidget>& Widget, bool bActive);
void ShutdownNativeChatStudio(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeChatStudioForTest(const TSharedRef<FNativeStudioState>& State, FSimpleDelegate OpenAccount = {});
#endif
}
