// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOnboardingVerification.h"
#include "NeoStackUrl.h"
#include "MCPServer.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "NativeChat/NativeChatClipboard.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "NeoStack.OnboardingVerification"

namespace NeoStackNativeChat
{
namespace GuidedCheck = NeoStackGuidedCheck;
namespace
{
bool Clean(const FString& Value, int32 Max)
{
	if (Value.IsEmpty() || Value.Len() > Max) return false;
	for (TCHAR C : Value) if (C < 0x20 || C == 0x7f) return false;
	return true;
}
bool ValidProject(const FNativeOnboardingTarget& T)
{ return T.JourneyIdentity.IsValid() && T.Generation != 0 && Clean(T.Project.CanonicalProject, NeoStackClientReadiness::MaxPathCharacters) && !FPaths::IsRelative(T.Project.CanonicalProject); }
GuidedCheck::EOperation Purpose(const FNativeOnboardingJourney& J)
{ return J.View().Step == ENativeOnboardingStep::FirstTask ? GuidedCheck::EOperation::InspectOpenLevel : GuidedCheck::EOperation::VerifyConnection; }
bool CopyPrompt(const FString& Prompt)
{ return TryCopyNativeText(Prompt); } // Actual clipboard outcome only; no client-use evidence.
bool OpenDraft(const FString& URL)
{ FString Error; NeoStackUrl::Open(URL, &Error); return Error.IsEmpty(); } // OS handoff only.
}
GuidedCheck::EClientFamily NativeOnboardingExpectedFamily(ENativeOnboardingRoute Route)
{
	switch (Route)
	{
	case ENativeOnboardingRoute::ClaudeDesktopChat: case ENativeOnboardingRoute::ClaudeCodeDesktop: case ENativeOnboardingRoute::ClaudeCodeCLI: return GuidedCheck::EClientFamily::Claude;
	case ENativeOnboardingRoute::CodexDesktop: case ENativeOnboardingRoute::CodexCLI: return GuidedCheck::EClientFamily::Codex;
	case ENativeOnboardingRoute::CopilotDesktop: case ENativeOnboardingRoute::CopilotCLI: return GuidedCheck::EClientFamily::Copilot;
	case ENativeOnboardingRoute::AntigravityDesktop: case ENativeOnboardingRoute::AntigravityCLI: return GuidedCheck::EClientFamily::Antigravity;
	default: return GuidedCheck::EClientFamily::Unknown;
	}
}
ENativeOnboardingCheckMode NativeOnboardingCheckMode(ENativeOnboardingRoute Route)
{
	// Guided verification exists for Claude Code and Codex; Desktop Chat uses the
	// manual procedure.
	switch (Route)
	{
	case ENativeOnboardingRoute::ClaudeCodeDesktop: case ENativeOnboardingRoute::ClaudeCodeCLI:
	case ENativeOnboardingRoute::CodexDesktop: case ENativeOnboardingRoute::CodexCLI: return ENativeOnboardingCheckMode::Guided;
	case ENativeOnboardingRoute::ClaudeDesktopChat: case ENativeOnboardingRoute::CopilotDesktop: case ENativeOnboardingRoute::CopilotCLI:
	case ENativeOnboardingRoute::AntigravityDesktop: case ENativeOnboardingRoute::AntigravityCLI: return ENativeOnboardingCheckMode::Manual;
	default: return ENativeOnboardingCheckMode::Unavailable;
	}
}
bool BuildNativeOnboardingManualCheck(const FNativeOnboardingTarget& T, FString& Out)
{
	Out.Reset();
	if (!ValidProject(T) || NativeOnboardingCheckMode(T.Route) == ENativeOnboardingCheckMode::Unavailable) return false;
	// Same read-only procedure as Resources/Skills/neostack-hello/SKILL.md.
	// Include the procedure itself: the Desktop Chat MCPB installs no skill.
	Out = TEXT("Check NeoStack in this intended Unreal project: ") + T.Project.CanonicalProject
		+ TEXT(". Use only NeoStack tools loaded in this app; their names may have a server prefix. ")
		+ TEXT("Call unreal_status first. Require its verified connectionReceipt to identify the actual editor instance, project path and plugin version. ")
		+ TEXT("Compare that project with the intended project before doing anything further. If the receipt is missing or the project differs, stop and explain the connection problem. ")
		+ TEXT("If the project matches, call execute_script with this read-only Lua script:\n\n")
		+ TEXT("return {\n  lua_version = _VERSION,\n  help_available = type(help) == \"function\",\n  asset_read_available = type(open_asset) == \"function\"\n}\n\n")
		+ TEXT("Report success only after that tool returns successfully with both availability fields true, and name the project that answered. ")
		+ TEXT("If no NeoStack tools are exposed, explain that this app needs to load or approve its existing NeoStack connection. ")
		+ TEXT("Do not substitute a shell command, a separate bridge process, another connection or an invented result. Do not create assets or change project settings. ")
		+ TEXT("Show the result here; this manual check does not complete verification in NeoStack's setup page.");
	if (Out.Len() > 8192) { Out.Reset(); return false; }
	return true;
}
bool BuildNativeOnboardingCheckPrompt(const FNativeOnboardingTarget& T, const FGuid& Challenge, GuidedCheck::EOperation Operation, FString& Out)
{
	Out.Reset();
	if (!ValidProject(T) || !Challenge.IsValid() || NativeOnboardingCheckMode(T.Route) != ENativeOnboardingCheckMode::Guided
		|| (Operation != GuidedCheck::EOperation::VerifyConnection && Operation != GuidedCheck::EOperation::InspectOpenLevel)) return false;
	const FString Args = FString::Printf(TEXT("{\"schemaVersion\":1,\"challengeId\":\"%s\",\"operation\":\"%s\"}"),
		*Challenge.ToString(EGuidFormats::DigitsWithHyphensLower), GuidedCheck::OperationName(Operation));
	Out = TEXT("In this app, call the loaded NeoStack neostack_guided_check tool (its server prefix is fine) with arguments ") + Args
		+ TEXT(". Use this project's existing connection: ") + T.Project.CanonicalProject
		+ TEXT(". Use the actual tool result; do not substitute a shell command, another connection or an invented result. ");
	Out += Operation == GuidedCheck::EOperation::VerifyConnection
		? TEXT("Report the project and whether the Lua checks passed. Read only; do not make changes.")
		: TEXT("Report the returned loaded-current-level sample and one useful next step. This is a bounded sample, not a complete world census. Read only; do not make changes.");
	if (Out.Len() >= 2000) { Out.Reset(); return false; }
	return true;
}
bool BuildNativeOnboardingDraftLink(const FNativeOnboardingTarget& T, const FString& Prompt, FString& Out)
{
	Out.Reset();
	if (!ValidProject(T) || !Clean(Prompt, 1999)) return false;
	const FString Project = FGenericPlatformHttp::UrlEncode(T.Project.CanonicalProject);
	if (T.Route == ENativeOnboardingRoute::ClaudeCodeDesktop)
		Out = TEXT("claude://code/new?q=") + FGenericPlatformHttp::UrlEncode(Prompt) + TEXT("&folder=") + Project;
	else if (T.Route == ENativeOnboardingRoute::ClaudeCodeCLI && !T.Project.CanonicalProject.StartsWith(TEXT("//")) && !T.Project.CanonicalProject.StartsWith(TEXT("\\\\")))
		Out = TEXT("claude-cli://open?cwd=") + Project + TEXT("&q=") + FGenericPlatformHttp::UrlEncode(Prompt);
	return !Out.IsEmpty();
}
FNativeOnboardingVerification::FNativeOnboardingVerification(const TSharedRef<FNativeOnboardingJourney>& J,
	TAttribute<bool> IsCurrent, TOptional<FNativeOnboardingVerificationIO> Fixture)
	: Journey(J), Current(MoveTemp(IsCurrent)), IO(MoveTemp(Fixture)) {}
TSharedRef<FNativeOnboardingVerification> FNativeOnboardingVerification::Create(const TSharedRef<FNativeOnboardingJourney>& J,
	TAttribute<bool> IsCurrent, TOptional<FNativeOnboardingVerificationIO> Fixture)
{
	check(IsInGameThread());
	const TSharedRef<FNativeOnboardingVerification> Self = MakeShareable(new FNativeOnboardingVerification(J, MoveTemp(IsCurrent), MoveTemp(Fixture)));
	Self->JourneyChanged = J->Changed.AddSP(Self, &FNativeOnboardingVerification::Changed);
	return Self;
}
FNativeOnboardingVerification::~FNativeOnboardingVerification() { Shutdown(); }
bool FNativeOnboardingVerification::Admitted(const FNativeOnboardingTarget& T) const
{
	if (bStopped) return false;
	const auto Check = Current;
	if (!Check.Get() || bStopped) return false;
	const auto J = Journey.Pin(); return J && J->IsCurrent(T) && ValidProject(T);
}
bool FNativeOnboardingVerification::OwnsAttempt(const FNativeOnboardingTarget& T, uint64 Serial, const TSharedPtr<GuidedCheck::FAttempt>& Expected) const
{
	// Current is caller-owned and may synchronously retire this same-target owner.
	// Pin the expected attempt before invoking it, then recheck every mutable lease.
	if (!Expected || !Admitted(T)) return false;
	const auto J = Journey.Pin();
	return Serial == RequestSerial && Attempt == Expected && J && J->GuidedOwner == Owner
		&& J->GuidedChallenge == Expected->GetChallengeId();
}
bool FNativeOnboardingVerification::CanRequest(const FNativeOnboardingTarget& T) const
{
	if (!Admitted(T) || NativeOnboardingCheckMode(T.Route) == ENativeOnboardingCheckMode::Unavailable) return false;
	const auto J = Journey.Pin(); const auto V = J->View();
	if (V.Step != ENativeOnboardingStep::Verify && V.Step != ENativeOnboardingStep::FirstTask) return false;
	if (NativeOnboardingCheckMode(T.Route) == ENativeOnboardingCheckMode::Manual) return !V.bPending;
	if (V.Check == ENativeOnboardingCheck::Running || V.Check == ENativeOnboardingCheck::Passed) return false;
	if (V.bPending) return V.Check == ENativeOnboardingCheck::Waiting && Attempt && !LastPrompt.IsEmpty();
	return V.Step == ENativeOnboardingStep::Verify || (J->GuidedOwner == Owner && J->VerifiedConnection(T).IsSet());
}
bool FNativeOnboardingVerification::HasCopySupport() const
{
	return !bStopped && (IO ? bool(IO->Copy) : NativeClipboardCapability() == ENativeClipboardCapability::CheckedWriter);
}
bool FNativeOnboardingVerification::CanCopy(const FNativeOnboardingTarget& T) const
{
	// CanRequest invokes the caller predicate. It may synchronously retire this
	// helper, so capability is checked again after admission before enabling Copy.
	return HasCopySupport() && CanRequest(T) && HasCopySupport();
}
bool FNativeOnboardingVerification::CanOpen(const FNativeOnboardingTarget& T) const
{
	if (!CanRequest(T) || NativeOnboardingCheckMode(T.Route) != ENativeOnboardingCheckMode::Guided) return false;
	const auto J = Journey.Pin(); if (J->View().Step != ENativeOnboardingStep::Verify || J->View().bPending) return false;
	FString Link; return BuildNativeOnboardingDraftLink(T, TEXT("draft"), Link);
}
TSharedPtr<GuidedCheck::FService> FNativeOnboardingVerification::Service() const
{
	if (IO) { const auto Get = IO->GetService; return Get ? Get() : nullptr; }
	return FMCPServer::Get().GetGuidedChecks();
}
void FNativeOnboardingVerification::RetireAttempt()
{
	++RequestSerial;
	const auto Old = MoveTemp(Attempt); AttemptService.Reset(); LastPrompt.Reset();
	if (Old) Old->Retire();
}
void FNativeOnboardingVerification::Changed()
{
	if (bStopped) return;
	const auto KeepAlive = AsShared();
	const auto J = Journey.Pin();
	if (Attempt && (!Admitted(AttemptTarget) || !J || J->GuidedOwner != Owner)) RetireAttempt();
}
bool FNativeOnboardingVerification::Copy(const FNativeOnboardingTarget& T) { return Request(T, false); }
bool FNativeOnboardingVerification::Open(const FNativeOnboardingTarget& T) { return Request(T, true); }
bool FNativeOnboardingVerification::Request(const FNativeOnboardingTarget& T, bool bOpen)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared();
	if (bStopped || bRequesting) return false;
	TGuardValue<bool> Requesting(bRequesting, true);
	if (!(bOpen ? CanOpen(T) : CanCopy(T))) return false;
	const auto J = Journey.Pin();
	const auto CopyEffect = IO ? IO->Copy : TFunction<bool(const FString&)>(CopyPrompt);
	const auto OpenEffect = IO ? IO->Open : TFunction<bool(const FString&)>(OpenDraft);
	if (NativeOnboardingCheckMode(T.Route) == ENativeOnboardingCheckMode::Manual)
	{
		// A clipboard-only handoff. Never acquire the service, issue a challenge,
		// create an expiry timer or consume arbitrary external output as proof.
		const uint64 Serial = RequestSerial; FString Prompt;
		const bool Built = BuildNativeOnboardingManualCheck(T, Prompt);
		const bool Copied = !bOpen && Built && CopyEffect && Admitted(T) && Serial == RequestSerial && CopyEffect(Prompt);
		if (!Admitted(T) || Serial != RequestSerial) return false;
		return J->RecordManualHandoff(T, Copied) && Copied;
	}
	if (J->View().Check == ENativeOnboardingCheck::Waiting && Attempt && !bOpen)
	{
		const FString Prompt = LastPrompt; const auto Expected = Attempt; const uint64 Serial = RequestSerial;
		const bool Copied = CopyEffect && OwnsAttempt(T, Serial, Expected) && CopyEffect(Prompt);
		if (!OwnsAttempt(T, Serial, Expected)) return false;
		if (!Copied && J->View().Check == ENativeOnboardingCheck::Waiting && Expected->GetStatus().State == GuidedCheck::EState::Waiting)
		{
			const FGuid Challenge = Expected->GetChallengeId();
			RetireAttempt(); GuidedCheck::FStatus Failed; Failed.State = GuidedCheck::EState::Failed;
			const FText FailureDetail = LOCTEXT("Verification9087924d8f", "The request could not be copied. Try copying a new check.");
			J->ObserveGuidedAttempt(T, Owner, Challenge, Failed, ENativeOnboardingFailure::Copy, FailureDetail);
		}
		return Copied; // Same live request on success; failure never fabricates proof.
	}
	RetireAttempt();
	const auto S = Service();
	if (!Admitted(T)) return false;
	if (!S) { J->ReportGuidedUnavailable(T, Owner, LOCTEXT("Verificationf5ba62d09e", "Unreal's connection is unavailable. Keep this editor open and try again.")); return false; }
	GuidedCheck::FIssue IssueArgs; IssueArgs.OwnerId = Owner; IssueArgs.JourneyIdentity = T.JourneyIdentity; IssueArgs.Generation = T.Generation;
	IssueArgs.CanonicalProject = T.Project.CanonicalProject; IssueArgs.ExpectedFamily = NativeOnboardingExpectedFamily(T.Route); IssueArgs.Operation = Purpose(*J);
	if (IssueArgs.Operation == GuidedCheck::EOperation::InspectOpenLevel)
	{
		IssueArgs.RequiredConnection = J->VerifiedConnection(T);
		if (!IssueArgs.RequiredConnection || !S->IsConnectionCurrent(IssueArgs.RequiredConnection.GetValue()))
		{
			if (Admitted(T) && J->RestartVerification(T)) J->ReportGuidedUnavailable(J->Target(), Owner, LOCTEXT("Verificatione05b3b37b6", "Your app's connection changed. Copy a new connection check before trying the first task."));
			return false;
		}
	}
	const auto Weak = TWeakPtr<FNativeOnboardingVerification>(AsShared()); const uint64 Serial = RequestSerial;
	IssueArgs.IsCurrent = [Weak, T] { const auto Self = Weak.Pin(); return Self && Self->Admitted(T); };
	FString Error;
	const auto NewAttempt = S->Issue(MoveTemp(IssueArgs), [Weak, T, Serial](const GuidedCheck::FStatus& Status)
	{
		const auto Self = Weak.Pin();
		if (!Self || Serial != Self->RequestSerial) return;
		const auto Expected = Self->Attempt;
		if (!Self->OwnsAttempt(T, Serial, Expected)) return;
		const auto Model = Self->Journey.Pin();
		Model->ObserveGuidedAttempt(T, Self->Owner, Expected->GetChallengeId(), Status);
	}, Error);
	if (!Admitted(T)) { if (NewAttempt) NewAttempt->Retire(); return false; }
	if (!NewAttempt) { J->ReportGuidedUnavailable(T, Owner, Error.IsEmpty() ? LOCTEXT("Verification2e7eeb1048", "A check could not be prepared. Try again shortly.") : FText::FromString(Error.Left(512))); return false; }
	Attempt = NewAttempt; AttemptService = S; AttemptTarget = T;
	const FGuid Challenge = NewAttempt->GetChallengeId(); const GuidedCheck::EOperation Operation = Purpose(*J);
	FString Prompt, URL;
	const bool Built = BuildNativeOnboardingCheckPrompt(T, Challenge, Operation, Prompt)
		&& (!bOpen || BuildNativeOnboardingDraftLink(T, Prompt, URL));
	// Begin broadcasts Waiting synchronously. Publish the pure, bounded prompt
	// first so that this same notification enables the actual repeat-Copy UI.
	// No clipboard/app effect runs until after its owner/serial rechecks below.
	LastPrompt = Prompt;
	if (!J->BeginGuidedAttempt(T, Owner, Challenge, Operation) || !Admitted(T) || Serial != RequestSerial
		|| Attempt != NewAttempt || J->GuidedOwner != Owner || J->GuidedChallenge != Challenge)
	{
		if (Attempt == NewAttempt) RetireAttempt(); else NewAttempt->Retire();
		return false;
	}
	const bool HandedOff = Built && OwnsAttempt(T, Serial, NewAttempt) && (bOpen ? OpenEffect && OpenEffect(URL) : CopyEffect && CopyEffect(Prompt));
	if (!OwnsAttempt(T, Serial, NewAttempt)) return false;
	if (!HandedOff)
	{
		// A handoff callback may pump a real reservation/completion. Its actual
		// tool state wins over a clipboard/OS failure from the same call stack.
		if (J->View().Check != ENativeOnboardingCheck::Waiting || NewAttempt->GetStatus().State != GuidedCheck::EState::Waiting) return false;
		RetireAttempt(); GuidedCheck::FStatus Failed; Failed.State = GuidedCheck::EState::Failed;
		const FText FailureDetail = !Built ? LOCTEXT("Verification729080848b", "This project's path is too long for a check request.")
			: bOpen ? LOCTEXT("Verificatione99c03de8e", "The app could not be opened. Copy a new check into your current project chat instead.") : LOCTEXT("Verification9087924d8f", "The request could not be copied. Try copying a new check.");
		J->ObserveGuidedAttempt(T, Owner, Challenge, Failed, !Built ? ENativeOnboardingFailure::Preparation
			: bOpen ? ENativeOnboardingFailure::OpenApp : ENativeOnboardingFailure::Copy, FailureDetail); return false;
	}
	return true; // The model stays Waiting; only the service callback can pass it.
}
bool FNativeOnboardingVerification::Continue(const FNativeOnboardingTarget& T)
{
	check(IsInGameThread()); const auto KeepAlive = AsShared();
	if (bStopped || bRequesting) return false;
	TGuardValue<bool> Requesting(bRequesting, true);
	if (!Admitted(T)) return false;
	const auto J = Journey.Pin();
	if (NativeOnboardingCheckMode(T.Route) == ENativeOnboardingCheckMode::Manual)
		return (J->View().Step == ENativeOnboardingStep::Verify || J->View().Step == ENativeOnboardingStep::FirstTask) && J->Continue(T);
	if (J->View().Step != ENativeOnboardingStep::Verify || J->GuidedOwner != Owner) return false;
	const auto Proof = J->VerifiedConnection(T); const auto S = Service();
	if (!Admitted(T) || J->GuidedOwner != Owner) return false;
	if (!Proof || !S || !S->IsConnectionCurrent(Proof.GetValue()))
	{
		RetireAttempt();
		if (J->RestartVerification(T)) J->ReportGuidedUnavailable(J->Target(), Owner, LOCTEXT("Verification940889cfcd", "Your app's connection changed. Copy a new connection check to continue."));
		return false;
	}
	if (!Admitted(T)) return false;
	const auto StillVerified = J->VerifiedConnection(T);
	return J->GuidedOwner == Owner && StillVerified && StillVerified->Matches(Proof.GetValue()) && J->Continue(T);
}
FText FNativeOnboardingVerification::Instruction() const
{
	const auto J = Journey.Pin(); if (!J) return {};
	const auto V = J->View();
	if (!HasCopySupport())
		return LOCTEXT("Verificationb934093160", "Select the manual check below, copy it with your system shortcut, and send it in your app. Review the answer there; this does not complete verification or the first task here.");
	if (NativeOnboardingCheckMode(V.Route) == ENativeOnboardingCheckMode::Manual)
		return LOCTEXT("Verificationeddbbf01ed", "The check asks your app which Unreal project answered, then runs a small read-only Lua call. Paste it into your current project chat and keep Unreal open.");
	if (V.Step == ENativeOnboardingStep::FirstTask)
		return V.bProjectVerified ? LOCTEXT("Verification21691da751", "Paste the first task in the same app conversation that passed the check. It reads a sample of actors loaded in the current editor level.")
			: LOCTEXT("Verification4bb60d50e8", "Run a connection check first, then use that same app conversation for the level inspection.");
	return FText::Format(LOCTEXT("CheckInProjectChat", "Copy the check, then paste and send it in your current {App} project chat. Keep Unreal open."), FFormatNamedArguments{{TEXT("App"), DescribeNativeOnboardingRoute(V.Route).Name}});
}
void FNativeOnboardingVerification::Shutdown()
{
	if (bStopped) return;
	check(IsInGameThread()); bStopped = true;
	const auto J = Journey.Pin(); if (J) J->Changed.Remove(JourneyChanged);
	RetireAttempt(); Current = false; IO.Reset();
	if (J) J->RetireGuidedOwner(Owner);
	Journey.Reset();
}
}

#undef LOCTEXT_NAMESPACE
