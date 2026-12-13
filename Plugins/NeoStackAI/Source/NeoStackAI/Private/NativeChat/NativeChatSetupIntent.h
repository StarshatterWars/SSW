// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPTypes.h"
class SWidget;

namespace NeoStackNativeChat
{
// Exact enabled built-in managed adapter only; custom executables and ambiguous identities are refused.
FString ResolveNativeManagedAccountAgent(const FString& RegistryId, const TArray<FACPAgentConfig>& Configs, const TArray<FString>& EnabledIds);

struct FNativeChatSetupView
{
	FString AgentName, RegistryId;
	FName Section;
	FText Title, Detail, Error;
	bool bCanStart = false;
};

// A transient user choice, separate from the current chat and selected/default agent.
// Dependencies are callbacks so the same menu and continuation can be exercised without providers.
class FNativeChatSetupIntent : public TSharedFromThis<FNativeChatSetupIntent>
{
public:
	using FReadConfig = TFunction<bool(const FString&, FACPAgentConfig&)>;
	using FStartChat = TFunction<bool(const FString&)>;
	FNativeChatSetupIntent(FReadConfig InRead, FStartChat InStart, FSimpleDelegate InShowSetup,
		FSimpleDelegate InCancel, TFunction<void(const FText&)> InNotice);
	static FName SetupSection(const FACPAgentConfig& Config);
	void ChooseAgent(const FString& AgentName);
	bool Start();
	void Cancel();
	bool IsTargetCurrent() const;
	bool HasTarget() const { return !Target.AgentName.IsEmpty(); }
	uint64 GetGeneration() const { return Generation; }
	FNativeChatSetupView GetView() const;
	FSimpleMulticastDelegate OnChanged;
private:
	bool ReadTarget(FACPAgentConfig& Out) const;
	void Clear();
	FReadConfig ReadConfig;
	FStartChat StartChat;
	FSimpleDelegate ShowSetup, OnCancel;
	TFunction<void(const FText&)> Notice;
	FACPAgentConfig Target;
	FText Error;
	uint64 Generation = 0;
};

TSharedRef<SWidget> BuildNativeNewChatMenu(TArray<FACPAgentConfig> Configs,
	const TSharedRef<FNativeChatSetupIntent>& Intent, FSimpleDelegate Manage, TAttribute<bool> CanChoose = true);
TSharedRef<SWidget> BuildNativeChatSetupBanner(const TSharedRef<FNativeChatSetupIntent>& Intent,
	bool bObserveLiveState = true);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeChatSetupAuthBannerForTest(const TSharedRef<FNativeChatSetupIntent>& Intent, FSimpleMulticastDelegate& AuthSignal);
void FlushNativeChatSetupAuthForTest(const TSharedRef<SWidget>& Banner);
#endif
}
