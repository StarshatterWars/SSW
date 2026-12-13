// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatClientGuidance.h"
#include "AgentRuntime/ClientReadiness.h"
#include "AgentRuntime/ClientConnectionOperation.h"
#include "AgentRuntime/ClaudeDesktopPackage.h"
class SWidget;

namespace NeoStackNativeChat
{
struct FNativeClientReadinessView
{
	FString File;
	FText Status, Detail, Version, Account, Connection;
	bool bChecking = false;
};
// Pure presentation: a file observation never establishes auth or a connection.
FNativeClientReadinessView FormatNativeClientReadiness(const NeoStackClientReadiness::FSnapshot& Snapshot);
FText NativeClientName(NeoStackClientReadiness::EClient Client, NeoStackClientReadiness::ESurface Surface);
// Shape-only route admission. No app, account, Git, environment or disk lookup.
// Claude Code and Copilot intentionally share one existing receipt and skill.
bool ConfigureNativeClientProjectRoute(const NeoStackClientReadiness::FKey& Key, NeoStackClientConnection::FContext& Context);
TSharedRef<SWidget> BuildNativeClientConnectionsSettings(FSimpleDelegate UseNativeChat = FSimpleDelegate(), FNativeClientGuidance Guidance = {});
// A fixed selected-client step for guided onboarding, using the same discovery,
// setup jobs, recovery and management actions as advanced connection settings.
TSharedRef<SWidget> BuildNativeGuidedClientConnection(const NeoStackClientReadiness::FKey& Key, FNativeClientGuidance Guidance);
void ShutdownNativeClientConnections(const TSharedRef<SWidget>& Panel);

#if WITH_DEV_AUTOMATION_TESTS
// The real panel with owned fixture inputs. Never reads environment, registry,
// app configuration or project state; the caller keeps Jobs alive until close.
struct FNativeClientConnectionsFixture
{
	NeoStackClientReadiness::FInput Input;
	FNativeChatBackgroundJobs* Jobs = nullptr;
	NeoStackClientReadiness::FFileLookup FileExists;
	FSimpleDelegate UseNativeChat;
	// Explicit clicks are captured; omitted sink is a no-op, never LaunchURL.
	TFunction<void(const FString&)> OpenOfficialPage;
	bool bProjectSetupAvailable = false;
	// Optional routed subpanel uses captured fixture paths and a mandatory worker;
	// omission never falls through to real environment or file operations.
	TOptional<NeoStackClientConnection::FContext> ProjectSetup;
	NeoStackClientConnection::FWorker SetupWorker;
	TOptional<NeoStackClaudeDesktop::FContext> DesktopChatSetup;
	NeoStackClaudeDesktop::FWorker DesktopChatWorker;
};
TSharedRef<SWidget> BuildNativeClientConnectionsForTest(FNativeClientConnectionsFixture Fixture, FNativeClientGuidance Guidance = {});
void SelectNativeClientForTest(const TSharedRef<SWidget>& Panel, NeoStackClientReadiness::EClient Client,
	NeoStackClientReadiness::ESurface Surface);
void CancelNativeClientCheckForTest(const TSharedRef<SWidget>& Panel);
bool PollNativeClientCheckForTest(const TSharedRef<SWidget>& Panel);
bool NativeClientCheckPendingForTest(const TSharedRef<SWidget>& Panel);
void ShutdownNativeClientConnectionsForTest(const TSharedRef<SWidget>& Panel);
#endif
}
