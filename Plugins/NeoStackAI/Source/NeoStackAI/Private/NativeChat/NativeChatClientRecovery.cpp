// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatClientRecovery.h"
#include "NativeChat/NativeChatClientConnectionsSettings.h"

#define LOCTEXT_NAMESPACE "NeoStack.NativeClientRecovery"

namespace NeoStackNativeChat
{
namespace Readiness = NeoStackClientReadiness;
FNativeClientRecoveryView FormatNativeClientRecovery(const NeoStackClientReadiness::FKey& Selection,
	const Readiness::FSnapshot& Snapshot, bool bProjectSetupAvailable)
{
	FNativeClientRecoveryView View;
	if (Selection.Surface != Readiness::ESurface::Desktop && Selection.Surface != Readiness::ESurface::CLI) return View;
	const bool Desktop = Selection.Surface == Readiness::ESurface::Desktop;
	const FText App = NativeClientName(Selection.Client, Selection.Surface);
	// Official landing pages only. Keep downloads and any host sign-in/install/trust decisions in the provider's supported flow.
	switch (Selection.Client)
	{
	case Readiness::EClient::Claude:
		View.OfficialUrl = Desktop ? TEXT("https://claude.com/download") : TEXT("https://code.claude.com/docs/en/installation"); break;
	case Readiness::EClient::Codex:
		View.OfficialUrl = Desktop ? TEXT("https://learn.chatgpt.com/docs/app") : TEXT("https://learn.chatgpt.com/docs/codex/cli"); break;
	case Readiness::EClient::Copilot:
		View.OfficialUrl = Desktop ? TEXT("https://docs.github.com/en/copilot/get-started/quickstart-copilot-app")
			: TEXT("https://docs.github.com/en/copilot/get-started/cli-quickstart"); break;
	case Readiness::EClient::Antigravity:
		View.OfficialUrl = Desktop ? TEXT("https://antigravity.google/download") : TEXT("https://antigravity.google/docs/cli/install/"); break;
	default: return View;
	}
	// Never use a prior selection's evidence to recommend the current action.
	const bool Current = Snapshot.Key == Selection;
	const bool Found = Current && Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::Found;
	const bool Missing = Current && Snapshot.Status == Readiness::EStatus::Complete && Snapshot.Installation.State == Readiness::EFileEvidence::NotFound;
	const bool Checking = Current && Snapshot.Status == Readiness::EStatus::Checking;
	const bool Local = Selection.Environment == Readiness::EEnvironment::Windows || Selection.Environment == Readiness::EEnvironment::Mac || Selection.Environment == Readiness::EEnvironment::Linux;
	View.bShowOfficialAction = !Checking && (!Found || !bProjectSetupAvailable);
	View.ActionLabel = Missing && Local ? FText::Format(Desktop ? LOCTEXT("GetApp", "Get {App}") : LOCTEXT("InstallApp", "Install {App}"), FFormatNamedArguments{{TEXT("App"), App}}) : LOCTEXT("Recoverya00c2a8a99", "Official setup guide");
	// OpenAI's published desktop setup covers its combined app. Avoid
	// promising a separately named installer or a compatible existing account.
	if (Selection.Client == Readiness::EClient::Codex && Desktop) View.ActionLabel = LOCTEXT("Recovery68bc90a0f9", "OpenAI app setup");
	View.Handoff = LOCTEXT("Recovery6ea40cf8b4", "Opens the official website. You choose any download and installation; the app handles sign-in and trust prompts.");
	if (!Local)
		View.NextStep = LOCTEXT("Recovery26e56aab7d", "Use the guide for the computer where this app runs. This editor has not checked that environment.");
	else if (Checking)
		View.NextStep = LOCTEXT("Recovery914a64051e", "Checking the selected app. You can also chat in NeoStack or change your choice.");
	else if (!bProjectSetupAvailable)
		View.NextStep = FText::Format(LOCTEXT("SetupUnavailable", "NeoStack setup for {App} is not available here yet. The official guide covers the app; you can chat in NeoStack now."), FFormatNamedArguments{{TEXT("App"), App}});
	else if (Found)
		View.NextStep = FText::Format(LOCTEXT("ContinueSetup", "Continue with project setup below, then open this Unreal project in {App} and follow its trust or sign-in prompts."), FFormatNamedArguments{{TEXT("App"), App}});
	else if (Missing)
		View.NextStep = LOCTEXT("Recoverye259484851", "Locate an existing installation or get the app from its official page. After installing, return here and Recheck.");
	else
		View.NextStep = LOCTEXT("Recovery3f439175a1", "Use Locate app or Recheck to confirm this installation. The official guide can help with setup.");
	return View;
}
}

#undef LOCTEXT_NAMESPACE
