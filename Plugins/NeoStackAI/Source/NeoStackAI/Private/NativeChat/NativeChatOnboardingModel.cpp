// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOnboarding.h"
#include "NativeChat/NativeChatOnboardingVerification.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeChatOnboardingModel"

namespace NeoStackNativeChat
{
namespace Readiness = NeoStackClientReadiness;
FNativeOnboardingRouteInfo DescribeNativeOnboardingRoute(ENativeOnboardingRoute Route)
{
	FNativeOnboardingRouteInfo R; R.Route = Route;
	R.Account = LOCTEXT("TheAppWillGuideYouThroughSignInAndCheckAccessForYourAcco7cda17", "The app will guide you through sign-in and check access for your account.");
	switch (Route)
	{
	case ENativeOnboardingRoute::NativeChat:
		R.ChoiceHint = LOCTEXT("ChatBesideYourEditorb49d6b", "Chat beside your editor");
		R.Name = LOCTEXT("ChatInsideUnreal24e899", "Chat inside Unreal"); R.Description = LOCTEXT("KeepYourConversationBesideTheEditorChooseAnAgentOrConnecdf0ad0", "Keep your conversation beside the editor. Choose an agent or connect a model provider in NeoStack.");
		R.Where = LOCTEXT("YouWorkInThisUnrealWindow9941f6", "You work in this Unreal window."); R.Account = LOCTEXT("YourChosenAgentOrModelProviderDeterminesSignInAccessAndB4a41ef", "Your chosen agent or model provider determines sign-in, access and billing.");
		R.HostStep = LOCTEXT("ChooseAnAgentInNeostackThenFollowItsSignInOrApiKeySetup2d3de6", "Choose an agent in NeoStack, then follow its sign-in or API-key setup."); break;
	case ENativeOnboardingRoute::ClaudeDesktopChat:
		R.ChoiceHint = LOCTEXT("RegularClaudeConversations2f9916", "Regular Claude conversations");
		R.Name = LOCTEXT("ClaudeDesktopChat101e72", "Claude Desktop · Chat"); R.Description = LOCTEXT("UseClaudeSRegularChatExperienceNeostackAddsAnExtensionFobb730d", "Use Claude's regular Chat experience. NeoStack adds an extension for Unreal tools.");
		R.Where = LOCTEXT("YouChatInTheClaudeDesktopAppUnrealStaysOpene23afd", "You chat in the Claude desktop app; Unreal stays open.");
		R.HostStep = LOCTEXT("ApproveTheExtensionInClaudeSelectThisProjectInItsSettingec5dc5", "Approve the extension in Claude, select this project in its settings, then start a new chat. Your organization may control extensions."); break;
	case ENativeOnboardingRoute::ClaudeCodeDesktop:
		R.ChoiceHint = LOCTEXT("ProjectFocusedCodingf8e7e1", "Project-focused coding");
		R.Name = LOCTEXT("ClaudeDesktopCodefe4a26", "Claude Desktop · Code"); R.Description = LOCTEXT("UseTheCodeExperienceForAProjectFocusedCodingConversation06c033", "Use the Code experience for a project-focused coding conversation. This is separate from the regular Chat extension.");
		R.Where = LOCTEXT("WorkInTheCodeTabOfTheClaudeDesktopAppWithNeostackConnect2c8b2d", "Work in the Code tab of the Claude desktop app, with NeoStack connected to this Unreal project.");
		R.HostStep = LOCTEXT("OpenThisProjectInClaudeCodeAndApproveNeostackWhenPromptee9f0ea", "Open this project in Claude Code and approve NeoStack when prompted."); break;
	case ENativeOnboardingRoute::ClaudeCodeCLI:
		R.ChoiceHint = LOCTEXT("CodeInYourTerminal0aba34", "Code in your terminal");
		R.Name = LOCTEXT("ClaudeCodeCommandLinea0827f", "Claude Code · command line"); R.Description = LOCTEXT("ForPeopleWhoAlreadyPreferClaudeCodeInATerminalNeostackPr4afa23", "For people who already prefer Claude Code in a terminal. NeoStack prepares the project connection for you.");
		R.Where = LOCTEXT("YouContinueInYourExistingClaudeCodeCommandLineClientff1978", "You continue in your existing Claude Code command-line client."); R.HostStep = LOCTEXT("OpenThisProjectInClaudeCodeAndApproveNeostackWhenPromptee9f0ea", "Open this project in Claude Code and approve NeoStack when prompted."); R.bCommandLine = true; break;
	case ENativeOnboardingRoute::CodexDesktop:
		R.ChoiceHint = LOCTEXT("CodeInTheCodexApp431bf0", "Code in the Codex app");
		R.Name = LOCTEXT("CodexAppb29ed8", "Codex app"); R.Description = LOCTEXT("WorkWithCodexInItsDesktopAppWhileItUsesNeostackSUnrealTo95a486", "Work with Codex in its desktop app while it uses NeoStack's Unreal tools.");
		R.Where = LOCTEXT("ChatInTheCodexAppWithThisUnrealProjectSelected4a0bfd", "Chat in the Codex app with this Unreal project selected.");
		R.HostStep = LOCTEXT("OpenThisProjectInCodexTrustItIfAskedThenReloadAndStartAN1c55ef", "Open this project in Codex, trust it if asked, then reload and start a new chat."); break;
	case ENativeOnboardingRoute::CodexCLI:
		R.ChoiceHint = LOCTEXT("CodexInYourTerminalf847b4", "Codex in your terminal");
		R.Name = LOCTEXT("CodexCommandLine87bef9", "Codex · command line"); R.Description = LOCTEXT("UseYourExistingCodexCommandLineWorkflowWithThisUnrealProce7a63", "Use your existing Codex command-line workflow with this Unreal project.");
		R.Where = LOCTEXT("YouContinueInTheCodexCommandLineClient9d1a41", "You continue in the Codex command-line client."); R.HostStep = LOCTEXT("OpenThisProjectInCodexAndConfirmItsTrustAndToolPrompts989c78", "Open this project in Codex and confirm its trust and tool prompts."); R.bCommandLine = true; break;
	case ENativeOnboardingRoute::CopilotDesktop:
		R.ChoiceHint = LOCTEXT("CodeWithYourRepositoryfff584", "Code with your repository");
		R.Name = LOCTEXT("GithubCopilotAppdabc7e", "GitHub Copilot app"); R.Description = LOCTEXT("UseCopilotWithTheGitRepositoryThatContainsThisUnrealProj76b4bd", "Use Copilot with the Git repository that contains this Unreal project.");
		R.Where = LOCTEXT("YouWorkInTheCopilotAppWithThisRepositorySelected354e15", "You work in the Copilot app with this repository selected.");
		R.HostStep = LOCTEXT("OpenThisGitRepositoryInCopilotTrustItIfAskedThenReloadAn433f3d", "Open this Git repository in Copilot, trust it if asked, then reload and start a new session."); break;
	case ENativeOnboardingRoute::CopilotCLI:
		R.ChoiceHint = LOCTEXT("CopilotInYourTerminale1e1a2", "Copilot in your terminal");
		R.Name = LOCTEXT("GithubCopilotCommandLineaa4a34", "GitHub Copilot · command line"); R.Description = LOCTEXT("KeepYourExistingCopilotCommandLineWorkflowForThisGitRepo144078", "Keep your existing Copilot command-line workflow for this Git repository.");
		R.Where = LOCTEXT("YouContinueInTheCopilotCommandLineClienta356b5", "You continue in the Copilot command-line client."); R.HostStep = LOCTEXT("OpenThisGitRepositoryInCopilotAndApproveItsToolPrompts6e22e9", "Open this Git repository in Copilot and approve its tool prompts."); R.bCommandLine = true; break;
	case ENativeOnboardingRoute::AntigravityDesktop:
		R.ChoiceHint = LOCTEXT("WorkInYourWorkspace0c876a", "Work in your workspace");
		R.Name = LOCTEXT("AntigravityApp533a04", "Antigravity app"); R.Description = LOCTEXT("AddNeostackAsALocalPluginForThisAntigravityWorkspace4f8956", "Add NeoStack as a local plugin for this Antigravity workspace.");
		R.Where = LOCTEXT("WorkInAntigravityWithThisUnrealProjectSFolderOpen7c7e49", "Work in Antigravity with this Unreal project's folder open.");
		R.HostStep = LOCTEXT("ReopenTheWorkspaceFindNeostackInSettingsCustomizationsAn9455d7", "Reopen the workspace, find NeoStack in Settings > Customizations, and approve tools in a new chat."); break;
	case ENativeOnboardingRoute::AntigravityCLI:
		R.ChoiceHint = LOCTEXT("WorkInYourTerminala558b7", "Work in your terminal");
		R.Name = LOCTEXT("AntigravityCommandLineee3319", "Antigravity · command line"); R.Description = LOCTEXT("UseYourExistingAntigravityCommandLineClientWithThisProje9b798e", "Use your existing Antigravity command-line client with this project.");
		R.Where = LOCTEXT("YouContinueInTheAntigravityCommandLineClientca8f01", "You continue in the Antigravity command-line client."); R.HostStep = LOCTEXT("ReloadServersInAntigravityThenStartANewChatAndApproveNeo8f062e", "Reload servers in Antigravity, then start a new chat and approve NeoStack's tools."); R.bCommandLine = true; break;
	default: R.Name = LOCTEXT("ChooseWhereToWork6de972", "Choose where to work"); break;
	}
	return R;
}
NeoStackClientReadiness::FKey NativeOnboardingDiscoveryKey(const FNativeOnboardingTarget& Target)
{
	NeoStackClientReadiness::FKey Key = Target.Project; Key.ConfigurationRevision = Target.Generation;
	Key.Surface = Readiness::ESurface::Desktop;
	switch (Target.Route)
	{
	case ENativeOnboardingRoute::ClaudeCodeCLI: Key.Client = Readiness::EClient::Claude; Key.Surface = Readiness::ESurface::CLI; break;
	case ENativeOnboardingRoute::CodexCLI: Key.Client = Readiness::EClient::Codex; Key.Surface = Readiness::ESurface::CLI; break;
	case ENativeOnboardingRoute::CopilotCLI: Key.Client = Readiness::EClient::Copilot; Key.Surface = Readiness::ESurface::CLI; break;
	case ENativeOnboardingRoute::AntigravityCLI: Key.Client = Readiness::EClient::Antigravity; Key.Surface = Readiness::ESurface::CLI; break;
	case ENativeOnboardingRoute::CodexDesktop: Key.Client = Readiness::EClient::Codex; break;
	case ENativeOnboardingRoute::CopilotDesktop: Key.Client = Readiness::EClient::Copilot; break;
	case ENativeOnboardingRoute::AntigravityDesktop: Key.Client = Readiness::EClient::Antigravity; break;
	default: Key.Client = Readiness::EClient::Claude; break;
	}
	return Key;
}
namespace
{
bool SameProject(const NeoStackClientReadiness::FKey& A, const NeoStackClientReadiness::FKey& B)
{ return A.Environment == B.Environment && A.CanonicalProject.Equals(B.CanonicalProject, ESearchCase::CaseSensitive); }
bool BoundedProof(const FString& Value, int32 Max = 256)
{
	if (Value.IsEmpty() || Value.Len() > Max) return false;
	for (const TCHAR C : Value) if (C < 0x20 || C == 0x7f) return false;
	return true;
}
bool SameTarget(const FNativeOnboardingTarget& A, const FNativeOnboardingTarget& B)
{
	return A.JourneyIdentity == B.JourneyIdentity && A.Generation == B.Generation && A.Route == B.Route
		&& A.Project.ConfigurationRevision == B.Project.ConfigurationRevision && SameProject(A.Project, B.Project);
}
bool ValidConnection(const NeoStackGuidedCheck::FConnection& C, const FNativeOnboardingTarget& T)
{
	FGuid Session;
	return C.ServerGeneration.IsValid() && C.EditorInstanceId.IsValid() && C.ConnectionNonce.IsValid()
		&& FGuid::ParseExact(C.SessionId, EGuidFormats::Digits, Session) && Session.IsValid()
		&& C.CanonicalProject.Equals(T.Project.CanonicalProject, ESearchCase::CaseSensitive)
		&& C.Family != NeoStackGuidedCheck::EClientFamily::Unknown && C.Family == NativeOnboardingExpectedFamily(T.Route)
		&& C.ClientName.Len() <= 128 && C.ClientVersion.Len() <= 128 && BoundedProof(C.ClientName) && BoundedProof(C.ClientVersion);
}
}
FNativeOnboardingJourney::FNativeOnboardingJourney(const NeoStackClientReadiness::FKey& Identity) : Project(Identity)
{
	if (Project.CanonicalProject.IsEmpty() || Project.CanonicalProject.Len() > Readiness::MaxPathCharacters || FPaths::IsRelative(Project.CanonicalProject))
	{ Project.CanonicalProject.Reset(); Project.Environment = Readiness::EEnvironment::Unknown; }
}
FNativeOnboardingTarget FNativeOnboardingJourney::Target() const { return {Project, Current.Route, Generation, JourneyIdentity}; }
bool FNativeOnboardingJourney::IsCurrent(const FNativeOnboardingTarget& Expected) const
{ return Expected.JourneyIdentity == JourneyIdentity && !Current.bPaused && !Project.CanonicalProject.IsEmpty() && Expected.Generation == Generation && Expected.Route == Current.Route && Expected.Project.ConfigurationRevision == Project.ConfigurationRevision && SameProject(Expected.Project, Project); }
FNativeOnboardingView FNativeOnboardingJourney::View() const
{
	auto V = Current;
	V.bCanContinue = !V.bPending && !V.bPaused && ((V.Step == ENativeOnboardingStep::Connect && (V.bSetupPrepared || V.bProjectVerified))
		|| (V.Step == ENativeOnboardingStep::Verify && V.bProjectVerified)
		|| (NativeOnboardingCheckMode(V.Route) == ENativeOnboardingCheckMode::Manual
			&& (V.Step == ENativeOnboardingStep::Verify || V.Step == ENativeOnboardingStep::FirstTask)));
	return V;
}
void FNativeOnboardingJourney::RetireVisit(bool bPreserveVerifiedConnection)
{
	++Generation; Current.bPending = false; ReadinessGeneration = ReadinessConfiguration = 0;
	GuidedChallenge.Invalidate(); Current.Check = ENativeOnboardingCheck::Idle; Current.Failure = ENativeOnboardingFailure::None;
	Current.ManualCopy = ENativeOnboardingManualCopy::Ready;
	if (!bPreserveVerifiedConnection) ClearGuidedEvidence();
}
void FNativeOnboardingJourney::ClearGuidedEvidence()
{
	GuidedOwner.Invalidate(); GuidedChallenge.Invalidate(); ConnectionProof.Reset(); VerificationOrigin = {}; AuthorizedProofTarget = {};
	Current.bProjectVerified = Current.bFirstTaskSucceeded = false; Current.Check = ENativeOnboardingCheck::Idle; Current.Failure = ENativeOnboardingFailure::None;
	Current.ManualCopy = ENativeOnboardingManualCopy::Ready;
}
void FNativeOnboardingJourney::ClearEvidence()
{
	Current.bSetupPrepared = Current.bProjectVerified = Current.bFirstTaskSucceeded = false;
	Current.bNeedsRecovery = Current.bConflict = false; Current.Authentication = Readiness::EAuthEvidence::Unknown;
	Current.Status = FText(); Current.Detail = FText(); ClearGuidedEvidence();
}
void FNativeOnboardingJourney::SetSituation(ENativeOnboardingSituation Situation)
{
	if (Current.bPaused || Current.Step != ENativeOnboardingStep::Choose || Situation > ENativeOnboardingSituation::Unsure || Current.Situation == Situation) return;
	Current.Situation = Situation; PublishIntentChange();
}
bool FNativeOnboardingJourney::Choose(ENativeOnboardingRoute Route, const FNativeOnboardingTarget& Expected)
{
	if (!IsCurrent(Expected) || Route >= ENativeOnboardingRoute::Count) return false;
	const bool bSame = Current.bHasRoute && Current.Route == Route;
	RetireVisit(); if (!bSame) ClearEvidence();
	Current.Route = Route; Current.bHasRoute = true;
	Current.Step = Current.bProjectVerified ? ENativeOnboardingStep::FirstTask : Current.bSetupPrepared ? ENativeOnboardingStep::Verify : ENativeOnboardingStep::Connect;
	PublishIntentChange(); return true;
}
bool FNativeOnboardingJourney::Continue(const FNativeOnboardingTarget& Expected)
{
	if (!IsCurrent(Expected) || !View().bCanContinue) return false;
	if (NativeOnboardingCheckMode(Current.Route) == ENativeOnboardingCheckMode::Manual
		&& (Current.Step == ENativeOnboardingStep::Verify || Current.Step == ENativeOnboardingStep::FirstTask)) return Pause(Expected);
	const bool Carry = Current.Step == ENativeOnboardingStep::Verify && VerifiedConnection(Expected).IsSet();
	if (Current.Step == ENativeOnboardingStep::Verify && !Carry) return false;
	RetireVisit(Carry); Current.Step = Current.Step == ENativeOnboardingStep::Connect ? ENativeOnboardingStep::Verify : ENativeOnboardingStep::FirstTask;
	if (Carry) AuthorizedProofTarget = Target();
	PublishIntentChange(); return true;
}
bool FNativeOnboardingJourney::Back(const FNativeOnboardingTarget& Expected)
{
	if (!IsCurrent(Expected) || Current.Step == ENativeOnboardingStep::Choose) return false;
	RetireVisit(); Current.Step = static_cast<ENativeOnboardingStep>(static_cast<uint8>(Current.Step) - 1); PublishIntentChange(); return true;
}
bool FNativeOnboardingJourney::Skip(const FNativeOnboardingTarget& Expected)
{
	if (!IsCurrent(Expected)) return false;
	if (Current.Step == ENativeOnboardingStep::Choose || Current.Step == ENativeOnboardingStep::FirstTask) return Pause(Expected);
	if (Current.Step == ENativeOnboardingStep::Verify && NativeOnboardingCheckMode(Current.Route) == ENativeOnboardingCheckMode::Manual) return Pause(Expected);
	RetireVisit(); Current.Step = static_cast<ENativeOnboardingStep>(static_cast<uint8>(Current.Step) + 1); PublishIntentChange(); return true;
}
bool FNativeOnboardingJourney::Pause(const FNativeOnboardingTarget& Expected)
{
	if (!IsCurrent(Expected)) return false;
	RetireVisit(); Current.bPaused = true; PublishIntentChange(); return true;
}
void FNativeOnboardingJourney::PublishIntentChange()
{
	Current.bHasResumeIntent = true;
	const auto Intent = SaveIntent(); IntentChanged.Broadcast(Intent); Changed.Broadcast();
}
void FNativeOnboardingJourney::Resume()
{ if (Current.bPaused || !Current.bHasResumeIntent) { RetireVisit(); Current.bPaused = false; PublishIntentChange(); } }
void FNativeOnboardingJourney::Suspend()
{ RetireVisit(); Current.bPaused = true; Changed.Broadcast(); }
void FNativeOnboardingJourney::SetPersistenceNotice(const FText& Notice)
{
	if (!Current.PersistenceNotice.EqualTo(Notice))
	{ Current.PersistenceNotice = Notice; Changed.Broadcast(); }
}
FNativeOnboardingResume FNativeOnboardingJourney::SaveIntent() const
{ return {Current.Route, Current.Step, Current.Situation, Current.bHasRoute, Current.bPaused}; }
void FNativeOnboardingJourney::RestoreIntent(const FNativeOnboardingResume& Intent)
{
	RetireVisit(); ClearEvidence(); Observations.Reset(); Current.bPaused = Intent.bPaused; Current.bHasResumeIntent = true;
	Current.bHasRoute = Intent.bHasRoute && Intent.Route < ENativeOnboardingRoute::Count;
	Current.Route = Current.bHasRoute ? Intent.Route : ENativeOnboardingRoute::NativeChat;
	Current.Situation = Intent.Situation <= ENativeOnboardingSituation::Unsure ? Intent.Situation : ENativeOnboardingSituation::Unsure;
	// A reopened process rechecks actual setup. Previously requested work is not
	// persisted as verified configuration or successful client tool use.
	Current.Step = Current.bHasRoute && Intent.Step != ENativeOnboardingStep::Choose ? ENativeOnboardingStep::Connect : ENativeOnboardingStep::Choose;
	Changed.Broadcast();
}
bool FNativeOnboardingJourney::ObserveAvailableInstallation(const Readiness::FSnapshot& Snapshot)
{
	if (!SameProject(Snapshot.Key, Project) || Snapshot.Key.Client > Readiness::EClient::Antigravity || Snapshot.Key.Surface > Readiness::ESurface::CLI
		|| Snapshot.Key.CanonicalProject.Len() > Readiness::MaxPathCharacters || Snapshot.Installation.ExecutablePath.Len() > Readiness::MaxPathCharacters
		|| Snapshot.Version.Version.Len() > 128) return false;
	const int32 Existing = Observations.IndexOfByPredicate([&](const Readiness::FSnapshot& Item) { return Item.Key.Client == Snapshot.Key.Client && Item.Key.Surface == Snapshot.Key.Surface; });
	if (Existing != INDEX_NONE)
	{
		const auto& Prior = Observations[Existing];
		if (Prior.ObservedAtUtc && Snapshot.ObservedAtUtc && Snapshot.ObservedAtUtc.GetValue() < Prior.ObservedAtUtc.GetValue()) return false;
		Observations[Existing] = Snapshot;
	}
	else if (Observations.Num() < 8) Observations.Add(Snapshot);
	Changed.Broadcast(); return true;
}
bool FNativeOnboardingJourney::ObserveReadiness(const FNativeOnboardingTarget& Expected, const Readiness::FSnapshot& Snapshot)
{
	if (!IsCurrent(Expected) || Snapshot.Key.CanonicalProject.Len() > Readiness::MaxPathCharacters
		|| Snapshot.Installation.ExecutablePath.Len() > Readiness::MaxPathCharacters || Snapshot.Version.Version.Len() > 128) return false;
	const auto Key = NativeOnboardingDiscoveryKey(Expected);
	if (!SameProject(Snapshot.Key, Key) || Snapshot.Key.Client != Key.Client || Snapshot.Key.Surface != Key.Surface
		|| Snapshot.Key.ConfigurationRevision < Key.ConfigurationRevision || Snapshot.Key.ConfigurationRevision < ReadinessConfiguration
		|| (Snapshot.Key.ConfigurationRevision == ReadinessConfiguration && Snapshot.Generation < ReadinessGeneration)) return false;
	ReadinessConfiguration = Snapshot.Key.ConfigurationRevision; ReadinessGeneration = Snapshot.Generation;
	Current.Authentication = Snapshot.Authentication;
	// Deliberately do not consume Connection/Registration as project-use proof.
	Changed.Broadcast(); return true;
}
bool FNativeOnboardingJourney::ObserveSetup(const FNativeOnboardingTarget& Expected, const NeoStackClientConnection::FResult& R, bool bPending)
{
	if (!IsCurrent(Expected) || Current.Route == ENativeOnboardingRoute::NativeChat || Current.Route == ENativeOnboardingRoute::ClaudeDesktopChat) return false;
	const auto& I = R.Installation; Current.bPending = bPending;
	Current.bSetupPrepared = !bPending && R.bBundledArtifactAvailable && R.bDesiredArtifactCurrent && (I.State == NeoStackClientConnectionInstall::EState::Unchanged || I.State == NeoStackClientConnectionInstall::EState::Committed) && I.bEntryPresent && I.bOwnedEntryUnchanged && I.bArtifactVerified
		&& I.bOwnershipRecorded && (!R.bSkillsRequired || R.bSkillsReady);
	Current.bNeedsRecovery = I.State == NeoStackClientConnectionInstall::EState::RecoveryRequired;
	Current.bConflict = I.State == NeoStackClientConnectionInstall::EState::Conflict;
	if (bPending || !Current.bSetupPrepared) ClearGuidedEvidence();
	const bool BundleNeedsAttention = !bPending && !R.BundleMessage.IsEmpty()
		&& (I.State == NeoStackClientConnectionInstall::EState::Unchanged || I.State == NeoStackClientConnectionInstall::EState::Committed);
	Current.Status = bPending ? LOCTEXT("PreparingThisProjectSConnection5c809c", "Preparing this project's connection…") : Current.bSetupPrepared ? LOCTEXT("ProjectSetupIsPrepared011e6b", "Project setup is prepared")
		: BundleNeedsAttention ? R.BundleMessage : R.bSkillsRequired && !R.bSkillsReady ? R.SkillsMessage : I.Message;
	Current.Detail = Current.bSetupPrepared ? LOCTEXT("TheLocalSetupIsReadySignInHostApprovalAndActualClientToo289a5b", "The local setup is ready. Sign-in, host approval and actual client tool use still need checking.")
		: BundleNeedsAttention ? R.BundleMessage : R.bSkillsRequired && !R.bSkillsReady ? R.SkillsMessage : R.CatalogMessage;
	Changed.Broadcast(); return true;
}
bool FNativeOnboardingJourney::ObserveDesktopPackage(const FNativeOnboardingTarget& Expected, const NeoStackClaudeDesktop::FResult& R, bool bPending)
{
	if (!IsCurrent(Expected) || Current.Route != ENativeOnboardingRoute::ClaudeDesktopChat) return false;
	Current.bPending = bPending; Current.bSetupPrepared = !bPending && R.bPackageVerified;
	Current.Status = bPending ? LOCTEXT("PreparingTheClaudeExtensiona38e7c", "Preparing the Claude extension…") : Current.bSetupPrepared ? LOCTEXT("ExtensionPackageIsPrepared248062", "Extension package is prepared") : FText::FromString(R.Message.Left(2048));
	Current.Detail = Current.bSetupPrepared ? LOCTEXT("ClaudeStillNeedsToApproveAndInstallTheExtensionOpeningIt2fcab3", "Claude still needs to approve and install the extension. Opening its installer does not confirm that it is connected.") : FText();
	if (bPending || !Current.bSetupPrepared) ClearGuidedEvidence();
	Changed.Broadcast(); return true;
}
TOptional<NeoStackGuidedCheck::FConnection> FNativeOnboardingJourney::VerifiedConnection(const FNativeOnboardingTarget& Expected) const
{
	return IsCurrent(Expected) && Current.bProjectVerified && ConnectionProof && SameTarget(Expected, AuthorizedProofTarget)
		&& VerificationOrigin.JourneyIdentity == JourneyIdentity ? ConnectionProof : TOptional<NeoStackGuidedCheck::FConnection>();
}
bool FNativeOnboardingJourney::RestartVerification(const FNativeOnboardingTarget& Expected)
{
	if (!IsCurrent(Expected) || !Current.bHasRoute || NativeOnboardingCheckMode(Current.Route) != ENativeOnboardingCheckMode::Guided) return false;
	RetireVisit(); Current.Step = ENativeOnboardingStep::Verify; PublishIntentChange(); return true;
}
bool FNativeOnboardingJourney::BeginGuidedAttempt(const FNativeOnboardingTarget& Expected, const FGuid& Owner, const FGuid& Challenge, NeoStackGuidedCheck::EOperation Operation)
{
	using namespace NeoStackGuidedCheck;
	if (!IsCurrent(Expected) || !Owner.IsValid() || !Challenge.IsValid() || !Current.bHasRoute || Current.bPending
		|| NativeOnboardingCheckMode(Current.Route) != ENativeOnboardingCheckMode::Guided
		|| (Operation != EOperation::VerifyConnection && Operation != EOperation::InspectOpenLevel)) return false;
	if (Operation == EOperation::VerifyConnection)
	{ if (Current.Step != ENativeOnboardingStep::Verify) return false; ClearGuidedEvidence(); }
	else if (Current.Step != ENativeOnboardingStep::FirstTask || GuidedOwner != Owner || !VerifiedConnection(Expected)) return false;
	GuidedOwner = Owner; GuidedChallenge = Challenge; GuidedOperation = Operation;
	if (Operation == EOperation::InspectOpenLevel) Current.bFirstTaskSucceeded = false;
	Current.Failure = ENativeOnboardingFailure::None; Current.bPending = true; Current.Check = ENativeOnboardingCheck::Waiting;
	Current.Status = LOCTEXT("WaitingForYourApp29c16f", "Waiting for your app"); Current.Detail = LOCTEXT("PasteAndSendTheCopiedRequestInYourCurrentProjectChatce24bb", "Paste and send the copied request in your current project chat.");
	Changed.Broadcast(); return true;
}
bool FNativeOnboardingJourney::ObserveGuidedAttempt(const FNativeOnboardingTarget& Expected, const FGuid& Owner, const FGuid& Challenge, const NeoStackGuidedCheck::FStatus& Status, ENativeOnboardingFailure Failure, FText LocalDetail)
{
	using namespace NeoStackGuidedCheck;
	if (!IsCurrent(Expected) || GuidedOwner != Owner || GuidedChallenge != Challenge || !Challenge.IsValid()) return false;
	if (Status.State == EState::Waiting || Status.State == EState::Running)
	{
		Current.Failure = ENativeOnboardingFailure::None; Current.bPending = true; Current.Check = Status.State == EState::Running ? ENativeOnboardingCheck::Running : ENativeOnboardingCheck::Waiting;
		Current.Status = Status.State == EState::Running ? LOCTEXT("CheckingInUnreal12b7f0", "Checking in Unreal…") : LOCTEXT("WaitingForYourApp29c16f", "Waiting for your app");
		Current.Detail = Status.State == EState::Running ? LOCTEXT("KeepThisEditorAndYourAppOpen2636d0", "Keep this editor and your app open.") : LOCTEXT("PasteAndSendTheCopiedRequestInYourCurrentProjectChatce24bb", "Paste and send the copied request in your current project chat.");
		Changed.Broadcast(); return true;
	}
	Current.bPending = false;
	const auto P = Status.Proof;
	const bool Valid = Status.State == EState::Succeeded && P && P->ChallengeId == Challenge && P->RequestId.IsValid()
		&& P->Operation == GuidedOperation && ValidConnection(P->Connection, Expected);
	bool Accepted = false;
	if (Valid && GuidedOperation == EOperation::VerifyConnection && Current.Step == ENativeOnboardingStep::Verify
		&& BoundedProof(P->Checks.LuaVersion, MaxLuaVersionChars) && P->Checks.bHelpAvailable && P->Checks.bAssetReadAvailable)
	{
		ConnectionProof = P->Connection; VerificationOrigin = AuthorizedProofTarget = Expected; Current.bProjectVerified = true;
        Current.Status = FText::Format(LOCTEXT("ProjectCheckPassed", "Project check passed through {App}"),
            FFormatNamedArguments{{TEXT("App"), FText::AsCultureInvariant(P->Connection.Family == EClientFamily::Claude ? TEXT("Claude")
                : P->Connection.Family == EClientFamily::Codex ? TEXT("Codex") : P->Connection.Family == EClientFamily::Copilot ? TEXT("Copilot") : TEXT("Antigravity"))}});
		Current.Detail = LOCTEXT("ReviewTheResultInYourAppContinueHereToTryAReadOnlyLevelI69ece0", "Review the result in your app. Continue here to try a read-only level inspection."); Accepted = true;
	}
	else if (Valid && GuidedOperation == EOperation::InspectOpenLevel && Current.Step == ENativeOnboardingStep::FirstTask
		&& VerifiedConnection(Expected) && ConnectionProof->Matches(P->Connection)
		&& BoundedProof(P->WorldPackage, MaxPackageChars) && BoundedProof(P->CurrentLevelPackage, MaxPackageChars)
		&& P->SlotsScanned >= 0 && P->SlotsScanned <= MaxActorSlots && P->ValidActorsSeen >= 0 && P->ValidActorsSeen <= P->SlotsScanned)
	{
		Current.bFirstTaskSucceeded = true; Current.Status = LOCTEXT("TheEditorLevelInspectionSucceeded33cf59", "The editor level inspection succeeded");
		Current.Detail = LOCTEXT("ReviewTheLoadedLevelSampleInYourAppThisDidNotChangeTheLe4ade94", "Review the loaded-level sample in your app. This did not change the level."); Accepted = true;
	}
	GuidedChallenge.Invalidate();
	if (Accepted) { Current.Check = ENativeOnboardingCheck::Passed; Current.Failure = ENativeOnboardingFailure::None; }
	else
	{
		Current.Check = Status.State == EState::Expired ? ENativeOnboardingCheck::Expired : ENativeOnboardingCheck::Failed;
		Current.Failure = Status.State == EState::Expired ? ENativeOnboardingFailure::None : Failure;
		Current.Status = Status.State == EState::Expired ? LOCTEXT("ThisCheckExpirededb42d", "This check expired")
			: Failure == ENativeOnboardingFailure::Copy ? LOCTEXT("TheCheckCouldNotBeCopied266d31", "The check could not be copied")
			: Failure == ENativeOnboardingFailure::OpenApp ? LOCTEXT("TheAppCouldNotBeOpened3491eb", "The app could not be opened")
			: Failure == ENativeOnboardingFailure::Preparation ? LOCTEXT("TheCheckCouldNotStarta5c373", "The check could not start") : LOCTEXT("TheCheckDidNotPass92d063", "The check did not pass");
		Current.Detail = !LocalDetail.IsEmpty() ? LocalDetail : Status.Message.IsEmpty() ? LOCTEXT("CopyANewRequestAndTryAgainInTheSameProjectChate00e88", "Copy a new request and try again in the same project chat.") : FText::FromString(Status.Message.Left(512));
	}
	Changed.Broadcast(); return Accepted || Status.State != EState::Succeeded;
}
void FNativeOnboardingJourney::ReportGuidedUnavailable(const FNativeOnboardingTarget& Expected, const FGuid& Owner, const FText& Reason)
{
	if (!IsCurrent(Expected) || (GuidedOwner.IsValid() && GuidedOwner != Owner)) return;
	GuidedOwner = Owner; GuidedChallenge.Invalidate(); Current.bPending = false; Current.Check = ENativeOnboardingCheck::Failed;
	Current.Failure = ENativeOnboardingFailure::Preparation; Current.Status = LOCTEXT("TheCheckCouldNotStarta5c373", "The check could not start"); Current.Detail = Reason; Changed.Broadcast();
}
bool FNativeOnboardingJourney::RecordManualHandoff(const FNativeOnboardingTarget& Expected, bool bCopied)
{
	if (!IsCurrent(Expected) || NativeOnboardingCheckMode(Current.Route) != ENativeOnboardingCheckMode::Manual || Current.bPending
		|| (Current.Step != ENativeOnboardingStep::Verify && Current.Step != ENativeOnboardingStep::FirstTask)) return false;
	Current.ManualCopy = bCopied ? ENativeOnboardingManualCopy::Copied : ENativeOnboardingManualCopy::Failed;
	Changed.Broadcast(); return true; // Clipboard outcome only; all proof fields remain untouched.
}
void FNativeOnboardingJourney::RetireGuidedOwner(const FGuid& Owner)
{
	if (!Owner.IsValid() || Owner != GuidedOwner) return;
	ClearGuidedEvidence(); Current.bPending = false; Current.Status = FText(); Current.Detail = FText(); Changed.Broadcast();
}
TArray<ENativeOnboardingRoute> FNativeOnboardingJourney::InstalledChoices() const
{
	TArray<ENativeOnboardingRoute> Out;
	for (uint8 Index = 1; Index < static_cast<uint8>(ENativeOnboardingRoute::Count); ++Index)
	{
		const auto Route = static_cast<ENativeOnboardingRoute>(Index); auto T = Target(); T.Route = Route; const auto Key = NativeOnboardingDiscoveryKey(T);
		if (Observations.ContainsByPredicate([&](const Readiness::FSnapshot& S) { return SameProject(S.Key, Key) && S.Key.Client == Key.Client && S.Key.Surface == Key.Surface
			&& S.Status == Readiness::EStatus::Complete && S.Installation.State == Readiness::EFileEvidence::Found && S.ObservedAtUtc.IsSet(); })) Out.Add(Route);
	}
	return Out;
}
NeoStackClientReadiness::FKey CaptureNativeOnboardingProject()
{
	NeoStackClientReadiness::FKey Key; Key.Environment = Readiness::CurrentEnvironment();
	Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(Key.CanonicalProject); return Key;
}
TSharedRef<FNativeOnboardingJourney> CreateNativeOnboardingJourney(const NeoStackClientReadiness::FKey& ProjectIdentity)
{ return MakeShared<FNativeOnboardingJourney>(ProjectIdentity); }
}

#undef LOCTEXT_NAMESPACE
