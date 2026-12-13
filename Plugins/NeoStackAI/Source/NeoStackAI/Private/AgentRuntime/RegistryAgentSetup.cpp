// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RegistryAgentSetup.h"
#include "ACPRegistryClient.h"
#include "ACPAgentManager.h"
#include "ACPSettings.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"

namespace NeoStackAgentSetup
{
namespace
{
bool IsManagedRegistryId(const FString& Id) { return Id == TEXT("claude-acp") || Id == TEXT("codex-acp"); }
}
bool IsRegistryAgentLaunchable(const FString& Id, const FACPRegistryAgent* Agent, const FString& Platform)
{
	return IsManagedRegistryId(Id)
		|| (Agent && (Agent->Distribution.HasNpx() || Agent->Distribution.HasBinaryForPlatform(Platform)));
}

TArray<FACPAgentConfig> BuildSelectedRegistryAgentConfigs(const TArray<FString>& SelectedIds,
 TFunctionRef<const FACPRegistryAgent*(const FString&)> FindAgent, const FString& ProjectDirectory,
 const TSet<FString>& ReservedNames)
{
	TArray<FACPAgentConfig> Configs;
	TArray<FString> MissingManaged;
	TSet<FString> Names = ReservedNames, Seen;
	for (const FString& Id : SelectedIds)
	{
		if (Seen.Contains(Id)) continue;
		Seen.Add(Id);
		const FACPRegistryAgent* Agent = FindAgent(Id);
		if (!Agent)
		{
			if (IsManagedRegistryId(Id)) MissingManaged.Add(Id);
			continue;
		}
		if (Agent->Id != Id) continue;
		FACPAgentConfig Config;
		Config.AgentName = Agent->Name; Config.RegistryId = Id; Config.IconUrl = Agent->IconUrl;
		Config.WorkingDirectory = ProjectDirectory; Config.Status = EACPAgentStatus::Available;
		Names.Add(Config.AgentName); Configs.Add(MoveTemp(Config));
	}
	// Known catalog and custom names take precedence. A newly visible fallback
	// must never take over an existing session name and route it to another agent.
	for (const FString& Id : MissingManaged)
	{
		FACPAgentConfig Config;
		Config.AgentName = Id;
		if (Names.Contains(Config.AgentName)) Config.AgentName = Id + TEXT(" (saved selection)");
		for (int32 Suffix = 2; Names.Contains(Config.AgentName); ++Suffix)
			Config.AgentName = FString::Printf(TEXT("%s (saved selection %d)"), *Id, Suffix);
		Config.RegistryId = Id; Config.WorkingDirectory = ProjectDirectory;
		// Available is the existing New chat admission gate. These exact IDs have
		// built-in runtime specs; only an explicit start checks local prerequisites.
		Config.Status = EACPAgentStatus::Available;
		Config.StatusMessage = TEXT("Saved managed selection; catalog details are unavailable. Start a chat to use the managed adapter, or open Settings > Agents. Runtime installation, sign-in, and connectivity have not been checked.");
		Names.Add(Config.AgentName); Configs.Add(MoveTemp(Config));
	}
	return Configs;
}

bool SetRegistryAgentEnabled(const FString& Id, bool bEnabled, FString& Error)
{
	check(IsInGameThread());
	Error.Reset();
	if (FRuntimeHostSessionBridge::Get().GetAgentConfigurationApplyState().IsPending())
	{ Error = TEXT("An agent configuration apply is awaiting confirmation. Try this selection change after it finishes."); return false; }
	UACPSettings* Settings = UACPSettings::Get();
	if (!Settings) { Error = TEXT("Plugin settings are unavailable."); return false; }
	if (bEnabled && !IsRegistryAgentLaunchable(Id, FACPRegistryClient::Get().FindAgent(Id), FACPRegistryClient::GetCurrentPlatformKey()))
	{
		Error = TEXT("This agent has no npx package or binary for this platform."); return false;
	}
	const auto PreviousIds = Settings->InstalledAgentIds;
	if (bEnabled) Settings->InstalledAgentIds.AddUnique(Id);
	else Settings->InstalledAgentIds.Remove(Id);
	if (!Settings->SavePreferencesChecked(Error)) { Settings->InstalledAgentIds = PreviousIds; return false; }
	FACPAgentManager::Get().InitializeDefaultAgents();
	FString ReloadError;
	if (!FRuntimeHostSessionBridge::Get().ReloadAgentConfiguration(&ReloadError))
	{
		Error = TEXT("Selection saved, but runtime refresh could not be queued: ") + ReloadError;
		return false;
	}
	return true;
}

}
