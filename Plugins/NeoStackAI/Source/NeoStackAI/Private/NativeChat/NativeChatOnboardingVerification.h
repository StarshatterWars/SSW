// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatOnboarding.h"

namespace NeoStackNativeChat
{
NeoStackGuidedCheck::EClientFamily NativeOnboardingExpectedFamily(ENativeOnboardingRoute Route);
enum class ENativeOnboardingCheckMode : uint8 { Unavailable, Guided, Manual };
// Selected intent is not a sourced initialize alias. Keep this capability
// decision separate from the server's exact, reported-family classification.
ENativeOnboardingCheckMode NativeOnboardingCheckMode(ENativeOnboardingRoute Route);
// Pure bounded draft generation; does not issue a challenge or perform a handoff.
bool BuildNativeOnboardingCheckPrompt(const FNativeOnboardingTarget& Target, const FGuid& Challenge,
	NeoStackGuidedCheck::EOperation Operation, FString& Out);
bool BuildNativeOnboardingDraftLink(const FNativeOnboardingTarget& Target, const FString& Prompt, FString& Out);
// The ordinary read-only procedure is also a selectable fallback when a
// guided route has no checked clipboard adapter. It never issues a challenge.
bool BuildNativeOnboardingManualCheck(const FNativeOnboardingTarget& Target, FString& Out);

// One GT-owned observer per view. No native tool execution, provider submission,
// polling or file IO. Service-owned finite expiry supplies status events.
class FNativeOnboardingVerification : public TSharedFromThis<FNativeOnboardingVerification>
{
public:
	static TSharedRef<FNativeOnboardingVerification> Create(const TSharedRef<FNativeOnboardingJourney>& Journey,
		TAttribute<bool> IsCurrent, TOptional<FNativeOnboardingVerificationIO> Fixture = {});
	~FNativeOnboardingVerification();
	bool Copy(const FNativeOnboardingTarget& Target);
	bool Open(const FNativeOnboardingTarget& Target);
	bool Continue(const FNativeOnboardingTarget& Target);
	bool CanRequest(const FNativeOnboardingTarget& Target) const;
	// Pure capability, separate from transient OS failures and from app proof.
	bool HasCopySupport() const;
	bool CanCopy(const FNativeOnboardingTarget& Target) const;
	bool CanOpen(const FNativeOnboardingTarget& Target) const;
	FText Instruction() const;
	void Shutdown();
private:
	FNativeOnboardingVerification(const TSharedRef<FNativeOnboardingJourney>& Journey,
		TAttribute<bool> IsCurrent, TOptional<FNativeOnboardingVerificationIO> Fixture);
	bool Admitted(const FNativeOnboardingTarget& Target) const;
	bool OwnsAttempt(const FNativeOnboardingTarget& Target, uint64 Serial, const TSharedPtr<NeoStackGuidedCheck::FAttempt>& Expected) const;
	bool Request(const FNativeOnboardingTarget& Target, bool bOpen);
	void Changed();
	void RetireAttempt();
	TSharedPtr<NeoStackGuidedCheck::FService> Service() const;
	TWeakPtr<FNativeOnboardingJourney> Journey;
	TAttribute<bool> Current;
	TOptional<FNativeOnboardingVerificationIO> IO;
	const FGuid Owner = FGuid::NewGuid();
	FDelegateHandle JourneyChanged;
	TSharedPtr<NeoStackGuidedCheck::FAttempt> Attempt;
	TWeakPtr<NeoStackGuidedCheck::FService> AttemptService;
	FNativeOnboardingTarget AttemptTarget;
	FString LastPrompt;
	uint64 RequestSerial = 0;
	bool bStopped = false, bRequesting = false;
};
}
