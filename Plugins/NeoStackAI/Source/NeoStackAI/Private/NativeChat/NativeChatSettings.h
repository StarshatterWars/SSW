// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatOnboarding.h"
class SWidget;
class SWindow;
class FJsonObject;
class UUserPreferencesSubsystem;
namespace NeoStackNativeChat
{
class FNativeChatSetupIntent;
struct FNativeAgentSetupTarget;
// Only the ordinary user-facing settings window opts into durable onboarding.
// Direct factories and fixtures default to a temporary journey.
TSharedRef<SWidget> BuildNativeChatSettings(TSharedPtr<FNativeChatSetupIntent> Intent = nullptr, bool bPersistOnboarding = false);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeAccountSettingsRouteForTest(FOnNativeOnboardingAgent Action);
#endif
void RouteNativeChatSettingsSetup(const TSharedRef<SWidget>& Settings, const TSharedRef<FNativeChatSetupIntent>& Intent);

// Owns the ordinary settings window across setup routes. Presentation is supplied
// by the chat owner; a test can retain the real SWindow without opening a native window.
class FNativeChatSettingsWindow
{
public:
	using FPresent = TFunction<void(const TSharedRef<SWindow>&, bool)>;
	using FBuildShell = TFunction<TSharedRef<SWidget>(TSharedPtr<FNativeChatSetupIntent>)>;
	explicit FNativeChatSettingsWindow(FPresent InPresent, FBuildShell InBuild = {});
	~FNativeChatSettingsWindow();
	void Open(TSharedPtr<FNativeChatSetupIntent> Intent = nullptr);
	void OpenSection(FName Section);
	void Close();
	bool IsSetup() const;
	// Only a registered settings window containing this exact initiating widget may close.
	static bool CloseOwningWindow(const TSharedRef<SWidget>& Source);
private:
	FPresent Present;
	FBuildShell Build;
	struct FWindowState;
	static TArray<TWeakPtr<FWindowState>>& WindowOwners();
	TSharedPtr<FWindowState> State;
};
// Single-line summary; optional bounded detail preserves line breaks for inspection.
FText NativeAgentUpdateSummary(const TSharedPtr<FJsonObject>& Status, bool bDetails = false);
#if WITH_DEV_AUTOMATION_TESTS
struct FNativeAgentInstructionDraft;
TSharedRef<SWidget> BuildNativeChatSettingsForTest(UUserPreferencesSubsystem* Preferences,
	TSharedPtr<FNativeAgentInstructionDraft> InstructionDraft);
TSharedRef<SWidget> BuildNativeChatSetupSettingsForTest(TSharedPtr<FNativeChatSetupIntent> Intent,
	TFunction<TSharedRef<SWidget>(FName)> BuildPage,
	TFunction<TSharedRef<SWidget>(const FNativeAgentSetupTarget&, TFunction<bool()>)> BuildAgentSetup = {});
FName NativeChatSettingsSectionForTest(const TSharedRef<SWidget>& Settings);
bool SelectNativeChatSettingsSectionForTest(const TSharedRef<SWidget>& Settings, FName Section);
#endif
}
