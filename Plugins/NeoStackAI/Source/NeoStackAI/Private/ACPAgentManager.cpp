// Copyright 2026 Betide Studio. All Rights Reserved.

#include "ACPAgentManager.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/CustomAgentConfiguration.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "AgentRuntime/CustomAgentDraftPersistence.h"
#include "ACPCustomAgentDraft.h"
#include "NeoStackAIModule.h"
#include "ACPSettings.h"
#include "ACPAgentQuirks.h"
#include "ACPRegistryClient.h"
#include "ACPAttachmentManager.h"
#include "Misc/Paths.h"

FACPAgentManager& FACPAgentManager::Get()
{
	static FACPAgentManager Instance;
	return Instance;
}

FACPAgentManager::FACPAgentManager(bool bInitialize, UACPSettings* ProviderSettingsOverride)
{
	if (bInitialize) InitializeDefaultAgents();
	UACPSettings* Settings = ProviderSettingsOverride ? ProviderSettingsOverride : (bInitialize ? UACPSettings::Get() : nullptr);
	if (Settings)
	{
		ObservedProviderSettings = Settings;
		ProviderSettingsChangedHandle = Settings->OnChatProviderConfigurationChanged.AddRaw(this, &FACPAgentManager::RefreshLocalChatAgentConfig);
	}
}

FACPAgentManager::~FACPAgentManager()
{
	if (UObjectInitialized())
		if (UACPSettings* Settings = ObservedProviderSettings.Get())
			Settings->OnChatProviderConfigurationChanged.Remove(ProviderSettingsChangedHandle);
}

void FACPAgentManager::RefreshLocalChatAgentConfig()
{
	check(IsInGameThread());
	const UACPSettings* Settings = ObservedProviderSettings.Get();
	if (!Settings) return;
	FACPAgentConfig Config = Settings->GetLocalChatAgentConfig();
	{
		FScopeLock Lock(&ConfigLock);
		const FACPAgentConfig* Existing = AgentConfigs.Find(Config.AgentName);
		// Model/catalog edits that do not change local readiness or its legacy key
		// must not invalidate a pending custom-agent configuration generation.
		if (Existing && Existing->Status == Config.Status && Existing->StatusMessage == Config.StatusMessage
			&& Existing->ApiKey == Config.ApiKey) return;
		AgentConfigs.Add(Config.AgentName, MoveTemp(Config));
		++ConfigurationGeneration;
	}
	// Native consumers re-read the manager here. Never broadcast under ConfigLock.
	OnConfigurationChanged.Broadcast();
}

void FACPAgentManager::InitializeDefaultAgents()
{
	// Clear existing configs to avoid duplicates on re-initialization
	{
		FScopeLock Lock(&ConfigLock);
		AgentConfigs.Empty();
		ConfiguredCustomNames.Reset(); ++ConfigurationGeneration;
	}

	// Built-in agents (Chat Gateway) — not runtime-spawned, always present
	if (UACPSettings* Settings = UACPSettings::Get())
	{
		TArray<FACPAgentConfig> BuiltInConfigs = Settings->GetAgentConfigs();
		for (const FACPAgentConfig& Config : BuiltInConfigs)
		{
			if (Config.bIsBuiltIn)
			{
				AddAgentConfig(Config);
			}
		}
	}

	// Registry agents the user has installed. The config is identity/display
	// data only — the shared runtime resolves and launches every adapter.
	int32 RegistryAgentCount = 0;
	if (const UACPSettings* Settings = UACPSettings::Get())
	{
		const FACPRegistryClient& Registry = FACPRegistryClient::Get();
		TSet<FString> ReservedNames;
		for (const auto& Existing : GetAllAgentConfigs()) ReservedNames.Add(Existing.AgentName);
		for (const auto& Custom : Settings->CustomAgents)
			if (!Custom.AgentName.IsEmpty() && !Custom.ExecutablePath.FilePath.IsEmpty()) ReservedNames.Add(Custom.AgentName);
		const auto Configs = NeoStackAgentSetup::BuildSelectedRegistryAgentConfigs(Settings->InstalledAgentIds,
			[&Registry](const FString& Id) { return Registry.FindAgent(Id); }, FPaths::ProjectDir(), ReservedNames);
		for (const FACPAgentConfig& Config : Configs)
		{
			AddAgentConfig(Config);
			++RegistryAgentCount;
		}
	}

	// User-defined agents: copy explicit launch arguments/environment into an
	// owned config snapshot handed to the runtime as an extra agent spec.
	if (UACPSettings* Settings = UACPSettings::Get())
	{
		for (const FACPAgentSettingsEntry& Entry : Settings->CustomAgents)
		{
			if (Entry.AgentName.IsEmpty() || Entry.ExecutablePath.FilePath.IsEmpty())
			{
				continue;
			}
			// Don't overwrite a registry agent with the same name
			if (HasAgentConfig(Entry.AgentName))
			{
				continue;
			}
			FACPAgentConfig Config;
			if (NeoStackCustomAgents::BuildRuntimeConfig(Entry, FPaths::ProjectDir(), Config))
			{
				AddAgentConfig(Config);
				FScopeLock Lock(&ConfigLock);
				ConfiguredCustomNames.Add(Config.AgentName);
			}
		}
	}

	UE_LOG(LogNeoStackAI, Log, TEXT("ACPAgentManager: Loaded %d registry agents"), RegistryAgentCount);
}

void FACPAgentManager::AddAgentConfig(const FACPAgentConfig& Config)
{
	FScopeLock Lock(&ConfigLock);
	AgentConfigs.Add(Config.AgentName, Config);
	++ConfigurationGeneration;
}

void FACPAgentManager::RemoveAgentConfig(const FString& AgentName)
{
	FScopeLock Lock(&ConfigLock);
	AgentConfigs.Remove(AgentName);
	ConfiguredCustomNames.Remove(AgentName); ++ConfigurationGeneration;
}

uint64 FACPAgentManager::GetConfigurationGeneration() const
{
	FScopeLock Lock(&ConfigLock); return ConfigurationGeneration;
}

bool FACPAgentManager::PrepareCustomAgentConfigs(const FACPCustomAgentDraft& Draft, TArray<FACPAgentConfig>& Out,
	uint64& OutGeneration, FString& Error) const
{
	Out.Reset();
	if (!NeoStackCustomAgents::ValidateDraft(Draft, Error)) return false;
	TSet<FString> Names;
	{
		FScopeLock Lock(&ConfigLock);
		if (AgentConfigs.Num() > 128) { Error = TEXT("Too many current agent configurations to apply safely."); return false; }
		OutGeneration = ConfigurationGeneration;
		for (const auto& Pair : AgentConfigs)
			if (!ConfiguredCustomNames.Contains(Pair.Key)) { Out.Add(Pair.Value); Names.Add(Pair.Key); }
	}
	for (const auto& Entry : Draft.CustomAgents)
	{
		if (Names.Contains(Entry.AgentName)) { Error = TEXT("A custom adapter name conflicts with an existing registry or built-in agent."); return false; }
		FACPAgentConfig Config;
		if (!NeoStackCustomAgents::BuildRuntimeConfig(Entry, FPaths::ProjectDir(), Config))
		{ Error = TEXT("A custom adapter is incomplete."); return false; }
		Out.Add(MoveTemp(Config)); Names.Add(Entry.AgentName);
	}
	return true;
}

bool FACPAgentManager::PublishCustomAgentConfigs(const TArray<FACPAgentConfig>& CustomConfigs, uint64 ExpectedGeneration)
{
	check(IsInGameThread());
	{
		FScopeLock Lock(&ConfigLock);
		if (ConfigurationGeneration != ExpectedGeneration) return false;
		for (const FString& Name : ConfiguredCustomNames) AgentConfigs.Remove(Name);
		ConfiguredCustomNames.Reset();
		for (const auto& Config : CustomConfigs)
		{
			AgentConfigs.Add(Config.AgentName, Config); ConfiguredCustomNames.Add(Config.AgentName);
		}
		++ConfigurationGeneration;
	}
	OnConfigurationChanged.Broadcast();
	return true;
}

TArray<FACPAgentConfig> FACPAgentManager::GetAllAgentConfigs() const
{
	FScopeLock Lock(&ConfigLock);

	TArray<FACPAgentConfig> Configs;
	for (const auto& Pair : AgentConfigs)
	{
		Configs.Add(Pair.Value);
	}
	return Configs;
}

bool FACPAgentManager::GetAgentConfig(const FString& AgentName, FACPAgentConfig& OutConfig) const
{
	FScopeLock Lock(&ConfigLock);
	if (const FACPAgentConfig* Found = AgentConfigs.Find(AgentName))
	{
		OutConfig = *Found;
		return true;
	}
	return false;
}

bool FACPAgentManager::HasAgentConfig(const FString& AgentName) const
{
	FScopeLock Lock(&ConfigLock);
	return AgentConfigs.Contains(AgentName);
}

TArray<FString> FACPAgentManager::GetAvailableAgentNames() const
{
	FScopeLock Lock(&ConfigLock);

	TArray<FString> Names;
	for (const auto& Pair : AgentConfigs)
	{
		Names.Add(Pair.Key);
	}
	return Names;
}

bool FACPAgentManager::IsChatGatewayAgent(const FString& AgentName) const
{
	// Check by registry ID first (quirks-driven)
	FString RegistryId;
	{
		FScopeLock Lock(&ConfigLock);
		if (const FACPAgentConfig* Config = AgentConfigs.Find(AgentName))
		{
			RegistryId = Config->RegistryId;
		}
	}
	if (!RegistryId.IsEmpty())
	{
		const FACPAgentQuirks& Quirks = FACPAgentQuirksMap::GetQuirks(RegistryId);
		return Quirks.Transport == EAgentTransport::ChatGateway;
	}
	// Fallback for agents without a registry ID. The OpenRouter display name
	// stays as an alias so older saved sessions still route.
	return AgentName == TEXT("Local & BYOK Chat") || AgentName == TEXT("OpenRouter");
}

void FACPAgentManager::RegisterSession(const FString& SessionId, const FString& AgentName)
{
	FScopeLock Lock(&SessionLock);

	FAgentSessionContext Context;
	Context.SessionId = SessionId;
	Context.AgentName = AgentName;
	Context.bIsStreaming = false;

	ActiveSessions.Add(SessionId, Context);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAgentManager: Registered session %s for agent %s"), *SessionId, *AgentName);
}

void FACPAgentManager::UnregisterSession(const FString& SessionId)
{
	FACPAttachmentManager::Get().ClearAllAttachments(SessionId);

	{
		FScopeLock Lock(&SessionLock);
		ActiveSessions.Remove(SessionId);
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPAgentManager: Unregistered session %s"), *SessionId);
}

FString FACPAgentManager::GetSessionAgent(const FString& SessionId) const
{
	FScopeLock Lock(&SessionLock);

	if (const FAgentSessionContext* Context = ActiveSessions.Find(SessionId))
	{
		return Context->AgentName;
	}
	return FString();
}

FString FACPAgentManager::GetActiveSessionForAgent(const FString& AgentName) const
{
	FScopeLock Lock(&SessionLock);

	// Find a session that's currently streaming for this agent, or return the first one
	FString FirstSession;
	for (const auto& Pair : ActiveSessions)
	{
		if (Pair.Value.AgentName == AgentName)
		{
			if (Pair.Value.bIsStreaming)
			{
				return Pair.Key;
			}
			if (FirstSession.IsEmpty())
			{
				FirstSession = Pair.Key;
			}
		}
	}
	return FirstSession;
}

bool FACPAgentManager::IsConnectedToAgent(const FString& AgentName) const
{
	if (IsChatGatewayAgent(AgentName))
	{
		return true;
	}
	return !FRuntimeHostSessionBridge::Get().FindSessionForAgent(AgentName).IsEmpty();
}

void FACPAgentManager::DisconnectAll()
{
	FRuntimeHostSessionBridge::Get().Shutdown();
}

FACPSessionModelState FACPAgentManager::GetAgentModelState(const FString& AgentName) const
{
	// Built-in chat: model state lives in FChatModelRegistry. Callers that care
	// should query it directly via the model registry.
	if (IsChatGatewayAgent(AgentName))
	{
		return FACPSessionModelState();
	}

	const FString BridgeSession = FRuntimeHostSessionBridge::Get().FindSessionForAgent(AgentName);
	if (!BridgeSession.IsEmpty())
	{
		return FRuntimeHostSessionBridge::Get().GetModelState(BridgeSession);
	}
	return FACPSessionModelState();
}

TArray<FACPModelInfo> FACPAgentManager::GetAgentFullModelList(const FString& AgentName) const
{
	return GetAgentModelState(AgentName).AvailableModels;
}

void FACPAgentManager::SetAgentModel(const FString& AgentName, const FString& ModelId)
{
	// Built-in chat: model selection is owned by FChatModelRegistry and reached
	// through the agent service.
	if (IsChatGatewayAgent(AgentName))
	{
		return;
	}

	const FString BridgeSession = FRuntimeHostSessionBridge::Get().FindSessionForAgent(AgentName);
	if (BridgeSession.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAgentManager: Cannot set model - no live session for %s"), *AgentName);
		return;
	}
	FRuntimeHostSessionBridge::Get().SetSessionConfigValue(BridgeSession, TEXT("model"), ModelId);
}

FACPSessionModeState FACPAgentManager::GetAgentModeState(const FString& AgentName) const
{
	const FString BridgeSession = FRuntimeHostSessionBridge::Get().FindSessionForAgent(AgentName);
	if (!BridgeSession.IsEmpty())
	{
		return FRuntimeHostSessionBridge::Get().GetModeState(BridgeSession);
	}
	return FACPSessionModeState();
}

void FACPAgentManager::SetAgentMode(const FString& AgentName, const FString& ModeId)
{
	const FString BridgeSession = FRuntimeHostSessionBridge::Get().FindSessionForAgent(AgentName);
	if (BridgeSession.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAgentManager: Cannot set mode - no live session for %s"), *AgentName);
		return;
	}
	FRuntimeHostSessionBridge::Get().SetSessionConfigValue(BridgeSession, TEXT("mode"), ModeId);
}

void FACPAgentManager::RespondToPermissionRequest(const FString& AgentName, const FString& RequestId, const FString& OptionId, TSharedPtr<FJsonObject> OutcomeMeta)
{
	// The bridge knows which session owns this permission id.
	const FString BridgeSession =
		FRuntimeHostSessionBridge::Get().FindSessionForPermission(RequestId);
	if (!BridgeSession.IsEmpty())
	{
		FRuntimeHostSessionBridge::Get().RespondToPermission(BridgeSession, RequestId, OptionId, OutcomeMeta);
		return;
	}

	const FString SessionId = GetActiveSessionForAgent(AgentName);
	if (!SessionId.IsEmpty())
	{
		RespondToPermissionRequestForSession(SessionId, AgentName, RequestId, OptionId, OutcomeMeta);
		return;
	}

	UE_LOG(LogNeoStackAI, Warning, TEXT("ACPAgentManager: Cannot respond to permission - no live session for %s"), *AgentName);
}

void FACPAgentManager::RespondToPermissionRequestForSession(
	const FString& SessionId,
	const FString& AgentName,
	const FString& RequestId,
	const FString& OptionId,
	TSharedPtr<FJsonObject> OutcomeMeta)
{
	if (FRuntimeHostSessionBridge::Get().HasLiveSession(SessionId))
	{
		FRuntimeHostSessionBridge::Get().RespondToPermission(SessionId, RequestId, OptionId, OutcomeMeta);
		return;
	}

	UE_LOG(LogNeoStackAI, Warning,
		TEXT("ACPAgentManager: Cannot respond to permission - no live runtime session: %s (%s)"),
		*SessionId, *AgentName);
}

void FACPAgentManager::EnsureChatListSubscription()
{
	if (bChatListSubscribed)
	{
		return;
	}
	bChatListSubscribed = true;
	FRuntimeHostSessionBridge::Get().OnChatListUpdated.AddLambda([]()
	{
		FACPAgentManager::Get().RebuildCachedSessionLists();
	});
}

bool FACPAgentManager::IsChatInCurrentProject(const FString& ChatCwd)
{
	// The wall of sessions is per project: a chat stamped with another
	// project's cwd belongs to that project's editor. Unstamped chats —
	// desktop-made, or predating the runtime's cwd index — stay visible:
	// hiding them would "lose" the user's chats, and they self-scope the
	// first time they are resumed here. EVERY chat-listing surface must
	// apply this same rule (cached rebuild AND the WebUI's direct fetch),
	// or foreign chats leak back into the wall through the unfiltered path.
	if (ChatCwd.IsEmpty())
	{
		return true;
	}
	// Slash- and case-tolerant directory equality (Windows paths arrive in
	// either slash form; project folders differing only by case are the
	// same folder on the platforms UE editors run on).
	FString NormalizedChat = ChatCwd;
	FString NormalizedProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(NormalizedChat);
	FPaths::NormalizeDirectoryName(NormalizedProject);
	return NormalizedChat.Equals(NormalizedProject, ESearchCase::IgnoreCase);
}

void FACPAgentManager::RebuildCachedSessionLists()
{
	TMap<FString, TArray<FACPRemoteSessionEntry>> Fresh;
	for (const FRuntimeHostSessionBridge::FRuntimeChatSummary& Chat :
		FRuntimeHostSessionBridge::Get().GetCachedChats())
	{
		if (!IsChatInCurrentProject(Chat.Cwd))
		{
			continue;
		}
		FACPRemoteSessionEntry Entry;
		Entry.SessionId = Chat.SessionId;
		Entry.Title = Chat.Title;
		Entry.Cwd = Chat.Cwd;
		Entry.UpdatedAt = FDateTime::FromUnixTimestamp(
			static_cast<int64>(Chat.UpdatedAtMs / 1000));
		Fresh.FindOrAdd(Chat.AgentName).Add(MoveTemp(Entry));
	}
	CachedSessionLists = MoveTemp(Fresh);
	for (const auto& Pair : CachedSessionLists)
	{
		OnAgentSessionListReceived.Broadcast(Pair.Key, Pair.Value);
	}
	// Always rebroadcast the error state — including the empty/cleared case,
	// so a banner raised by a failed refresh comes down on the next good one.
	OnSessionListError.Broadcast(
		FRuntimeHostSessionBridge::Get().GetChatListErrorCode(),
		FRuntimeHostSessionBridge::Get().GetChatListErrorMessage());
}

void FACPAgentManager::RequestSessionList(const FString& AgentName)
{
	if (IsChatGatewayAgent(AgentName))
	{
		return; // Chat Gateway sessions live in the local chat store
	}
	EnsureChatListSubscription();
	FRuntimeHostSessionBridge::Get().RefreshChatList();
}

TArray<FACPRemoteSessionEntry> FACPAgentManager::GetCachedSessionList(const FString& AgentName) const
{
	if (const TArray<FACPRemoteSessionEntry>* List = CachedSessionLists.Find(AgentName))
	{
		return *List;
	}
	return TArray<FACPRemoteSessionEntry>();
}
