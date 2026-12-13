// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
struct FACPCustomAgentDraft;
class UACPSettings;

// Session-aware delegates: (SessionId, AgentName, ...)
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentMessageReceived, const FString& /*SessionId*/, const FString& /*AgentName*/, const FACPSessionUpdate&);
DECLARE_MULTICAST_DELEGATE_FourParams(FOnAgentStateChangedWithName, const FString& /*SessionId*/, const FString& /*AgentName*/, EACPClientState, const FString&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentModelsAvailable, const FString& /*SessionId*/, const FString& /*AgentName*/, const FACPSessionModelState&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentConfigOptionsAvailable, const FString& /*SessionId*/, const FString& /*AgentName*/, const TArray<TSharedPtr<FJsonValue>>& /*ConfigOptions*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentPermissionRequest, const FString& /*SessionId*/, const FString& /*AgentName*/, const FACPPermissionRequest&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentModesAvailable, const FString& /*SessionId*/, const FString& /*AgentName*/, const FACPSessionModeState&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentModeChanged, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*ModeId*/);
DECLARE_MULTICAST_DELEGATE_FourParams(FOnAgentError, const FString& /*SessionId*/, const FString& /*AgentName*/, int32, const FString&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentPlanUpdate, const FString& /*SessionId*/, const FString& /*AgentName*/, const FACPPlan&);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentCommandsAvailable, const FString& /*SessionId*/, const FString& /*AgentName*/, const TArray<FACPSlashCommand>&);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAgentSessionListReceived, const FString& /*AgentName*/, const TArray<FACPRemoteSessionEntry>& /*Sessions*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAgentSessionListError, const FString& /*Code*/, const FString& /*Message*/);
// Session-mirror taps: raw ACP JSON re-broadcast with the owning NeoStack
// session id (verbatim provider payloads, straight off the runtime wire).
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentRawSessionUpdate, const FString& /*SessionId*/, const FString& /*AgentName*/, const TSharedRef<FJsonObject>& /*Update*/);
DECLARE_MULTICAST_DELEGATE_FourParams(FOnAgentRawPermissionRequest, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*RequestId*/, const TSharedRef<FJsonObject>& /*Params*/);
DECLARE_MULTICAST_DELEGATE_FourParams(FOnAgentPermissionResolved, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*RequestId*/, const FString& /*OptionId — empty = cancelled*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentPromptComplete, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*StopReason*/);
// Cumulative session usage from the prompt response / usage_update, broadcast
// just before OnAgentPromptComplete (telemetry takes per-turn deltas from it).
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentPromptUsage, const FString& /*SessionId*/, const FString& /*AgentName*/, const FACPUsageData& /*CumulativeUsage*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentPromptSent, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*PromptText*/);
// Structured form request (ACP elicitation: AskUserQuestion, request_user_input,
// MCP forms). Raw ACP request object passed through for the UI to render,
// mirroring OnAgentRawPermissionRequest.
DECLARE_MULTICAST_DELEGATE_FourParams(FOnAgentElicitationRequest, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*ElicitationId*/, const TSharedRef<FJsonObject>& /*Request*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentElicitationResolved, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*ElicitationId*/);
// Active goal changed (codex/claude goal tracking). Goal object is null when
// the goal was cleared; pause/clear ride session.goal_control.
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAgentGoalChanged, const FString& /*SessionId*/, const FString& /*AgentName*/, const TSharedPtr<FJsonObject>& /*Goal — null = cleared*/);

/**
 * Session context for tracking parallel conversations
 */
struct FAgentSessionContext
{
	FString SessionId;
	FString AgentName;
	bool bIsStreaming = false;
};

/**
 * The agent hub: agent-config registry, session→agent routing, and the
 * delegate surface every consumer (UI, mirrors, telemetry, the relay)
 * subscribes to. Transport lives elsewhere — FRuntimeHostSessionBridge (the
 * shared runtime sidecar, every ACP agent) and FChatSessionManager (Chat
 * Gateway) — and both broadcast through this hub, so consumers cannot tell
 * which transport served a session.
 */
class NEOSTACKAI_API FACPAgentManager
{
public:
	static FACPAgentManager& Get();

	// Agent configuration management
	void AddAgentConfig(const FACPAgentConfig& Config);
	void RemoveAgentConfig(const FString& AgentName);
	TArray<FACPAgentConfig> GetAllAgentConfigs() const;
	/** Copy-out under the config lock — a pointer into the locked map would
	 *  outlive its lock's guarantee the moment this returned. */
	bool GetAgentConfig(const FString& AgentName, FACPAgentConfig& OutConfig) const;
	bool HasAgentConfig(const FString& AgentName) const;
	TArray<FString> GetAvailableAgentNames() const;

	// Initialize with default agents
	void InitializeDefaultAgents();
	// Snapshot and publish only the custom-config portion. Registry/gateway
	// entries and active session ownership remain untouched.
	bool PrepareCustomAgentConfigs(const FACPCustomAgentDraft& Draft, TArray<FACPAgentConfig>& Out,
		uint64& OutGeneration, FString& Error) const;
	bool PublishCustomAgentConfigs(const TArray<FACPAgentConfig>& CustomConfigs, uint64 ExpectedGeneration);
	uint64 GetConfigurationGeneration() const;
	FSimpleMulticastDelegate OnConfigurationChanged;

	// Check if agent uses the Chat Gateway client (not the shared runtime)
	bool IsChatGatewayAgent(const FString& AgentName) const;

	UE_DEPRECATED(5.7, "Use IsChatGatewayAgent instead")
	bool IsOpenRouterAgent(const FString& AgentName) const { return IsChatGatewayAgent(AgentName); }

	// Register/unregister session for an agent
	void RegisterSession(const FString& SessionId, const FString& AgentName);
	void UnregisterSession(const FString& SessionId);
	FString GetSessionAgent(const FString& SessionId) const;
	FString GetActiveSessionForAgent(const FString& AgentName) const;

	/** A live runtime session currently exists for this agent (Chat Gateway
	 *  agents are always considered connected — they need no process). */
	bool IsConnectedToAgent(const FString& AgentName) const;

	/** Editor shutdown: stops the shared runtime sidecar. */
	void DisconnectAll();

	// Per-agent state reads/writes, served from the shared runtime bridge's
	// per-session caches (resolved via the agent's latest live session).
	FACPSessionModelState GetAgentModelState(const FString& AgentName) const;
	TArray<FACPModelInfo> GetAgentFullModelList(const FString& AgentName) const;
	void SetAgentModel(const FString& AgentName, const FString& ModelId);
	FACPSessionModeState GetAgentModeState(const FString& AgentName) const;
	void SetAgentMode(const FString& AgentName, const FString& ModeId);

	// Respond to a permission request. RequestId is the runtime's permission
	// id; the bridge resolves which session owns it.
	void RespondToPermissionRequest(const FString& AgentName, const FString& RequestId, const FString& OptionId, TSharedPtr<FJsonObject> OutcomeMeta = nullptr);
	void RespondToPermissionRequestForSession(const FString& SessionId, const FString& AgentName, const FString& RequestId, const FString& OptionId, TSharedPtr<FJsonObject> OutcomeMeta = nullptr);

	// Chat listing from the runtime catalog (session.list), grouped by agent.
	// Rows are scoped to this Unreal project: a row whose cwd names another
	// directory belongs to a different project's wall and is filtered out;
	// rows without a cwd (desktop-made, or predating the runtime's cwd
	// index) stay visible rather than "losing" the user's chats.
	void RequestSessionList(const FString& AgentName);
	/** The per-project wall rule: true when a catalog chat belongs in THIS
	 *  editor's session list ("" = unscoped, always shown). Every surface
	 *  that lists catalog chats must apply this — filtering only one path
	 *  leaks foreign chats back in through the other. */
	static bool IsChatInCurrentProject(const FString& ChatCwd);
	TArray<FACPRemoteSessionEntry> GetCachedSessionList(const FString& AgentName) const;
	FOnAgentSessionListReceived OnAgentSessionListReceived;
	/** Fired after every chat-list refresh with the bridge's error state —
	 *  code + message when the list could not be served (CATALOG_UNAVAILABLE:
	 *  chats are open in the desktop app or a second editor; NOT_CONNECTED:
	 *  the sidecar is down), both empty on success. The UI shows this
	 *  instead of presenting a failed refresh as "no sessions". */
	FOnAgentSessionListError OnSessionListError;

	// Delegates
	FOnAgentMessageReceived OnAgentMessage;
	FOnAgentStateChangedWithName OnAgentStateChanged;
	FOnAgentModelsAvailable OnAgentModelsAvailable;
	FOnAgentConfigOptionsAvailable OnAgentConfigOptionsAvailable;
	FOnAgentPermissionRequest OnAgentPermissionRequest;
	FOnAgentModesAvailable OnAgentModesAvailable;
	FOnAgentModeChanged OnAgentModeChanged;
	FOnAgentError OnAgentError;
	FOnAgentPlanUpdate OnAgentPlanUpdate;
	FOnAgentCommandsAvailable OnAgentCommandsAvailable;

	// Session-mirror taps (game thread).
	FOnAgentRawSessionUpdate OnAgentRawSessionUpdate;
	FOnAgentRawPermissionRequest OnAgentRawPermissionRequest;
	FOnAgentPermissionResolved OnAgentPermissionResolved;
	FOnAgentPromptComplete OnAgentPromptComplete;
	FOnAgentPromptUsage OnAgentPromptUsage;
	/** Broadcast when a prompt enters the send path (write-ahead: before
	 *  transport, including prompts queued for a still-starting session). */
	FOnAgentPromptSent OnAgentPromptSent;

	// Structured form requests (ACP elicitation).
	FOnAgentElicitationRequest OnAgentElicitationRequest;
	FOnAgentElicitationResolved OnAgentElicitationResolved;
	// Active-goal changes (codex/claude goal tracking).
	FOnAgentGoalChanged OnAgentGoalChanged;

private:
	explicit FACPAgentManager(bool bInitialize = true, UACPSettings* ProviderSettingsOverride = nullptr);
	friend class FNativeRuntimeAgentApplyTest;
	friend class FNativeProviderAvailabilityTest;
	~FACPAgentManager();

	// Prevent copying
	FACPAgentManager(const FACPAgentManager&) = delete;
	FACPAgentManager& operator=(const FACPAgentManager&) = delete;

	/** Lazily subscribe to the bridge's chat-list refreshes so cached
	 *  per-agent lists rebuild and rebroadcast when session.list lands. */
	void EnsureChatListSubscription();
	void RebuildCachedSessionLists();

	// Observe only this settings instance; no startup/runtime work on provider changes.
	void RefreshLocalChatAgentConfig();
	TWeakObjectPtr<UACPSettings> ObservedProviderSettings;
	FDelegateHandle ProviderSettingsChangedHandle;

	// Agent configurations
	TMap<FString, FACPAgentConfig> AgentConfigs;
	TSet<FString> ConfiguredCustomNames;
	uint64 ConfigurationGeneration = 0;

	// Session tracking for parallel chat support: SessionId -> context
	TMap<FString, FAgentSessionContext> ActiveSessions;
	mutable FCriticalSection SessionLock;
	mutable FCriticalSection ConfigLock;

	// Runtime catalog rows grouped by plugin agent name.
	TMap<FString, TArray<FACPRemoteSessionEntry>> CachedSessionLists;
	bool bChatListSubscribed = false;
};
