// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
namespace NeoStackNativeChat
{
enum class ENativeChatPreference : uint8 { EnterToSend, ShowHistory, ShowStudio, ShowTerminal };
struct FNativeChatPreferences
{
	bool bEnterToSend = false;
	bool bShowHistory = true;
	bool bShowStudio = true;
	bool bShowTerminal = true;
	int32 ReadingTextSize = 10;
	int32 CodeTextSize = 9;
};
DECLARE_MULTICAST_DELEGATE(FOnNativeChatPreferencesChanged);
FOnNativeChatPreferencesChanged& OnNativeChatPreferencesChanged();
// Game thread. OverridePath isolates tests from the real config cache and notifications.
bool LoadNativeChatPreferences(FNativeChatPreferences& Out, FString& Error, const FString& OverridePath = FString());
bool SetNativeChatPreferenceChecked(ENativeChatPreference Preference, bool Value, FString& Error, const FString& OverridePath = FString());
// Saves both sizes atomically; controls and editor DPI remain unchanged.
bool SetNativeChatTextSizesChecked(int32 ReadingSize, int32 CodeSize, FString& Error, const FString& OverridePath = FString());
class FNativePreferenceWrites;
TSharedRef<SWidget> BuildNativePreferencesSettings(TSharedPtr<FNativePreferenceWrites> Writes = nullptr);
void ShutdownNativePreferencesSettings(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativePreferencesSettingsForTest(TSharedRef<FNativePreferenceWrites> Writes, FString PreferencePath, TAttribute<bool> ReportsAllowed = true);
#endif
}
