// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatAgentSetupProbe.h"
class SWidget;
struct FACPAgentSettingsEntry;
namespace NeoStackNativeChat
{
struct FNativeAgentSetupTarget
{
	FString AgentName, RegistryId;
	bool IsSet() const { return !AgentName.IsEmpty(); }
};
enum class ENativeAgentSetupFamily : uint8 { Cloud, LocalByok, Registry, CustomExecutable };
struct FNativeAgentSetupSnapshot
{
	FString Id, Name, AgentName, RegistryId, AuthProviderId, Website, Repository;
	FText Distribution;
	FString StoredOnlyFields;
	FNativeAgentProbeInput Files;
	ENativeAgentSetupFamily Family = ENativeAgentSetupFamily::Registry;
	bool bSettingsAvailable = true, bEnabled = false, bSupported = true, bCatalogKnown = true;
	bool bSignedIn = false, bAccountUnreachable = false, bMcpRunning = false;
	bool bHasExecutableOverride = false;
	// A source install whose runtime is not downloaded yet, or no longer
	// verifies. The chat page owns the install; this page only says so.
	bool bRuntimeNeedsInstall = false;
	int32 ConfiguredProviders = 0, McpPort = 0;
};
struct FNativeAgentSetupView
{
	FText Configuration, Runtime, Authentication, ProjectTools;
	bool bCanCheckFiles = false;
	FName RecoverySection;
};
bool IsNativeAgentDocumentationUrl(const FString& Url);
FNativeAgentSetupSnapshot CaptureNativeCustomAgentSetup(const FACPAgentSettingsEntry& Entry, int32 Index, const FString& RuntimePath);
TArray<FNativeAgentSetupSnapshot> CaptureNativeAgentSetup();
FNativeAgentSetupView FormatNativeAgentSetup(const FNativeAgentSetupSnapshot& Snapshot, const TOptional<FNativeAgentProbeResult>& Probe);
// A supplied target must match exactly one row. Missing/ambiguous targets never
// select another agent, and auth metadata is read only after an explicit click.
int32 FindNativeAgentSetupTarget(const FNativeAgentSetupTarget& Target, const TArray<FNativeAgentSetupSnapshot>& Rows);
TSharedRef<SWidget> BuildNativeAgentSetupSettings(FSimpleDelegate Back, TFunction<void(FName)> NavigateSection,
	FNativeAgentSetupTarget Target = {}, TFunction<bool()> IsCurrent = {});
void ShutdownNativeAgentSetupSettings(const TSharedRef<SWidget>& Widget);
#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<SWidget> BuildNativeAgentSetupSettingsForTest(TArray<FNativeAgentSetupSnapshot> Snapshots,
	FNativeAgentSetupTarget Target = {}, TFunction<bool()> IsCurrent = {},
	TFunction<TSharedRef<SWidget>(const FString&, TFunction<bool()>)> BuildAuth = {});
FString NativeAgentSetupSelectedIdForTest(const TSharedRef<SWidget>& Widget);
void RefreshNativeAgentSetupTargetForTest(const TSharedRef<SWidget>& Widget);
void SetNativeAgentSetupSnapshotsForTest(const TSharedRef<SWidget>& Widget, TArray<FNativeAgentSetupSnapshot> Snapshots);
bool NativeAgentSetupPendingForTest(const TSharedRef<SWidget>& Widget);
void ShutdownNativeAgentSetupForTest(const TSharedRef<SWidget>& Widget);
#endif
}
