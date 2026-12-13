// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/ClientReadiness.h"
#include "AgentRuntime/ClientConnectionOperation.h"
#include "AgentRuntime/ClaudeDesktopPackage.h"
#include "NativeChat/NativeChatClientGuidance.h"
#include "MCPGuidedCheck.h"
class SWidget;

namespace NeoStackNativeChat
{
enum class ENativeOnboardingRoute : uint8
{
	NativeChat, ClaudeDesktopChat, ClaudeCodeDesktop, ClaudeCodeCLI, CodexDesktop,
	CodexCLI, CopilotDesktop, CopilotCLI, AntigravityDesktop, AntigravityCLI, Count
};
enum class ENativeOnboardingStep : uint8 { Choose, Connect, Verify, FirstTask };
enum class ENativeOnboardingSituation : uint8 { InstalledApp, ExistingAccount, NewUser, Unsure };
enum class ENativeOnboardingCheck : uint8 { Idle, Waiting, Running, Passed, Failed, Expired };
// Transient presentation cause; neither a transport result nor persisted proof.
enum class ENativeOnboardingFailure : uint8 { None, Check, Preparation, Copy, OpenApp };
enum class ENativeOnboardingManualCopy : uint8 { Ready, Copied, Failed };
struct FNativeOnboardingRouteInfo
{
	ENativeOnboardingRoute Route = ENativeOnboardingRoute::NativeChat;
	FText Name, Description, Where, Account, HostStep, ChoiceHint;
	bool bCommandLine = false;
};
FNativeOnboardingRouteInfo DescribeNativeOnboardingRoute(ENativeOnboardingRoute Route);
struct FNativeOnboardingTarget
{
	NeoStackClientReadiness::FKey Project;
	ENativeOnboardingRoute Route = ENativeOnboardingRoute::NativeChat;
	uint64 Generation = 0;
	FGuid JourneyIdentity;
};
NeoStackClientReadiness::FKey NativeOnboardingDiscoveryKey(const FNativeOnboardingTarget& Target);
// A DTO for the shell to retain while hidden or persist with its own preferences.
// It contains navigation intent only; never serialize readiness as current truth.
struct FNativeOnboardingResume
{
	ENativeOnboardingRoute Route = ENativeOnboardingRoute::NativeChat;
	ENativeOnboardingStep Step = ENativeOnboardingStep::Choose;
	ENativeOnboardingSituation Situation = ENativeOnboardingSituation::Unsure;
	bool bHasRoute = false, bPaused = false;
};
DECLARE_MULTICAST_DELEGATE_OneParam(FOnNativeOnboardingIntentChanged, const FNativeOnboardingResume&);
struct FNativeOnboardingView
{
	ENativeOnboardingStep Step = ENativeOnboardingStep::Choose;
	ENativeOnboardingSituation Situation = ENativeOnboardingSituation::Unsure;
	ENativeOnboardingRoute Route = ENativeOnboardingRoute::NativeChat;
	bool bHasRoute = false, bPaused = false, bPending = false;
	bool bSetupPrepared = false, bProjectVerified = false, bFirstTaskSucceeded = false;
	bool bNeedsRecovery = false, bConflict = false, bCanContinue = false;
	NeoStackClientReadiness::EAuthEvidence Authentication = NeoStackClientReadiness::EAuthEvidence::Unknown;
	FText Status, Detail, PersistenceNotice;
	bool bHasResumeIntent = false;
	ENativeOnboardingCheck Check = ENativeOnboardingCheck::Idle;
	ENativeOnboardingFailure Failure = ENativeOnboardingFailure::None;
	// Ephemeral clipboard outcome only; never persistence or external-use proof.
	ENativeOnboardingManualCopy ManualCopy = ENativeOnboardingManualCopy::Ready;
};
// No IO, launch, auth probing or provider calls. Every asynchronous publication
// carries the exact visit target; Back/Skip/return retire all prior callbacks.
class FNativeOnboardingJourney : public TSharedFromThis<FNativeOnboardingJourney>
{
public:
	explicit FNativeOnboardingJourney(const NeoStackClientReadiness::FKey& ProjectIdentity);
	FNativeOnboardingTarget Target() const;
	FNativeOnboardingView View() const;
	bool IsCurrent(const FNativeOnboardingTarget& Target) const;
	void SetSituation(ENativeOnboardingSituation Situation);
	bool Choose(ENativeOnboardingRoute Route, const FNativeOnboardingTarget& Expected);
	bool Continue(const FNativeOnboardingTarget& Expected);
	bool Back(const FNativeOnboardingTarget& Expected);
	bool Skip(const FNativeOnboardingTarget& Expected);
	bool Pause(const FNativeOnboardingTarget& Expected);
	void Resume();
	// Retire a hidden/destroyed view without persisting an explicit defer choice.
	void Suspend();
	void SetPersistenceNotice(const FText& Notice);
	FNativeOnboardingResume SaveIntent() const;
	void RestoreIntent(const FNativeOnboardingResume& Intent);
	// Only observed file facts are used for recommendations. The selected client
	// operation is still authoritative for its current visit and manual path.
	bool ObserveAvailableInstallation(const NeoStackClientReadiness::FSnapshot& Snapshot);
	bool ObserveReadiness(const FNativeOnboardingTarget& Expected, const NeoStackClientReadiness::FSnapshot& Snapshot);
	bool ObserveSetup(const FNativeOnboardingTarget& Expected, const NeoStackClientConnection::FResult& Result, bool bPending);
	bool ObserveDesktopPackage(const FNativeOnboardingTarget& Expected, const NeoStackClaudeDesktop::FResult& Result, bool bPending);
	// Read-only execution binding. Only explicit Continue carries it to FirstTask.
	TOptional<NeoStackGuidedCheck::FConnection> VerifiedConnection(const FNativeOnboardingTarget& Expected) const;
	bool RestartVerification(const FNativeOnboardingTarget& Expected);
	TArray<ENativeOnboardingRoute> InstalledChoices() const;
	FSimpleMulticastDelegate Changed;
	FOnNativeOnboardingIntentChanged IntentChanged;
private:
	friend class FNativeOnboardingVerification;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FNativeOnboardingProofTestAccess;
#endif
	bool BeginGuidedAttempt(const FNativeOnboardingTarget& Expected, const FGuid& Owner, const FGuid& Challenge, NeoStackGuidedCheck::EOperation Operation);
	bool ObserveGuidedAttempt(const FNativeOnboardingTarget& Expected, const FGuid& Owner, const FGuid& Challenge, const NeoStackGuidedCheck::FStatus& Status, ENativeOnboardingFailure Failure = ENativeOnboardingFailure::Check, FText LocalDetail = FText());
	void ReportGuidedUnavailable(const FNativeOnboardingTarget& Expected, const FGuid& Owner, const FText& Reason);
	bool RecordManualHandoff(const FNativeOnboardingTarget& Expected, bool bCopied);
	void RetireGuidedOwner(const FGuid& Owner);
	void ClearGuidedEvidence();
	void PublishIntentChange();
	void RetireVisit(bool bPreserveVerifiedConnection = false);
	void ClearEvidence();
	NeoStackClientReadiness::FKey Project;
	FNativeOnboardingView Current;
	uint64 Generation = 1;
	const FGuid JourneyIdentity = FGuid::NewGuid();
	uint64 ReadinessGeneration = 0, ReadinessConfiguration = 0;
	TArray<NeoStackClientReadiness::FSnapshot> Observations;
	FGuid GuidedOwner, GuidedChallenge;
	NeoStackGuidedCheck::EOperation GuidedOperation = NeoStackGuidedCheck::EOperation::VerifyConnection;
	TOptional<NeoStackGuidedCheck::FConnection> ConnectionProof;
	FNativeOnboardingTarget VerificationOrigin, AuthorizedProofTarget;
};
NeoStackClientReadiness::FKey CaptureNativeOnboardingProject();
TSharedRef<FNativeOnboardingJourney> CreateNativeOnboardingJourney(const NeoStackClientReadiness::FKey& ProjectIdentity);
struct FNativeOnboardingVerificationIO
{
	// An engaged fixture supplies every effect; missing functions never fall
	// through to the production server, clipboard or URL handler.
	TFunction<TSharedPtr<NeoStackGuidedCheck::FService>()> GetService;
	TFunction<bool(const FString&)> Copy, Open;
};
DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnNativeOnboardingAgent, const FString& /* RegistryId */, FText& /* Error */);
struct FNativeOnboardingActions
{
	// Optional authoritative outer width from the embedding scroll viewport.
	// Unknown-width settings callers keep their existing automatic wrapping.
	TAttribute<float> ContentWidth = 0.f;
	TAttribute<bool> IsCurrent = true;
	FSimpleDelegate UseNativeChat, ReturnLater, ReviewSkills, OpenUpdates;
	// Explicit account choice to the host-owned managed installation/authentication
	// pane. Exact catalog identity, never a display-name guess or readiness claim.
	FOnNativeOnboardingAgent UseNativeAgent;
	// Fired only by successful Done after exact paused-successor admission.
	// Optional hosts retain ReturnLater fallback; never serialize this outcome.
	FSimpleDelegate Completed;
	// The embedding page owns scrolling; reveal only after an explicit route choice.
	TFunction<void(const TSharedRef<SWidget>&)> Reveal;
	// An embedding screen may own the single Details disclosure. Replaces its
	// current content; a null widget retires details from the previous step.
	TFunction<void(TSharedRef<SWidget>)> SetDetailsContent;
#if WITH_DEV_AUTOMATION_TESTS
	TOptional<FNativeOnboardingVerificationIO> VerificationForTest;
	TOptional<TArray<NeoStackClientReadiness::FSnapshot>> InstallationsForTest;
	// Omitted builder is production. A supplied builder must have a stop hook;
	// fixture controls never fall through to real app/config discovery.
	TFunction<TSharedRef<SWidget>(const FNativeOnboardingTarget&, FNativeClientGuidance)> ConnectionStepForTest;
	TFunction<void(const TSharedRef<SWidget>&)> StopConnectionStepForTest;
#endif
};
TSharedRef<SWidget> BuildNativeOnboarding(const TSharedRef<FNativeOnboardingJourney>& Journey, FNativeOnboardingActions Actions = {});
void ShutdownNativeOnboarding(const TSharedRef<SWidget>& Widget);
// The shell may reopen an existing journey. Readiness events never rebuild its
// unrelated settings form or create an agent/chat automatically.
}
