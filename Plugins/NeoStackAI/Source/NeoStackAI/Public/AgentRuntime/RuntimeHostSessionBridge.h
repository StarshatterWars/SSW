// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "AgentRuntime/RuntimeToolTerminalState.h"
#include "AgentRuntime/RuntimeHostClient.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Templates/Atomic.h"

class FACPSessionManager;
class FReplayProjectionWorker;
struct FACPSessionMetadata;
struct FACPChatMessage;
struct FACPCustomAgentDraft;
class FAgentConfigurationApply;

/**
 * Routes agent sessions through the shared NeoStack runtime sidecar and
 * re-emits FACPAgentManager's session-scoped delegates from the incoming
 * runtime-host-v1 frames, so UI clients (and the gateway mirror, which also
 * subscribes at manager level) cannot tell the transport changed.
 *
 * This is the only ACP transport: every non-ChatGateway agent runs through
 * the sidecar, the same runtime the desktop app links in-process.
 * Game thread only.
 */
class NEOSTACKAI_API FRuntimeHostSessionBridge
{
public:
	~FRuntimeHostSessionBridge();
	static FRuntimeHostSessionBridge& Get();

	/** A sidecar executable is resolvable (settings/env override or the
	 *  binary bundled in the plugin's Binaries tree). */
	static bool IsEnabled();

	/** Resolved hostd path: settings override, then NEOSTACK_HOSTD_PATH,
	 *  then the bundled plugin binary. Empty when none exists. */
	static FString ResolveSidecarExecutablePath();

	/** One row of the runtime's chat catalog (session.list). */
	struct FRuntimeChatSummary
	{
		FString SessionId;
		/** Runtime provider id (e.g. "claude-code"). */
		FString ProviderId;
		/** Plugin agent display name resolved from ProviderId. */
		FString AgentName;
		FString Title;
		/** Provider-native session id, when the provider reported one. */
		FString ProviderSessionId;
		/** Working directory the chat was started in ("" = unscoped: made by
		 *  the desktop app or before the runtime's cwd index existed). */
		FString Cwd;
		uint64 UpdatedAtMs = 0;
		/** The runtime currently has this chat open (a detached daemon kept it
		 *  running); attach to it instead of starting it. */
		bool bLive = false;
		FString LiveRuntimeState;
		FString LiveTurnState;
		int32 AttachedClients = 0;
	};

	/**
	 * Runtime provider id for a plugin agent (what session.start's agentId
	 * takes): built-in registry agents map claude-acp -> claude-code and
	 * codex-acp -> codex; other registry agents use their registry id; an
	 * unknown name passes through (it is already a provider id).
	 */
	static FString ProviderIdForAgent(const FString& AgentName);
	/** Reverse of ProviderIdForAgent, falling back to the provider id. */
	static FString AgentNameForProvider(const FString& ProviderId);

	/** Lowercase [a-z0-9-_.] provider-id form of an arbitrary name. */
	static FString SanitizeProviderId(const FString& Value);

	// Pure record parsers, static so tests can feed JSON without a live
	// session. The bridge's record handler routes through these.

	/** elicitationRequest meta record -> id + raw ACP request. False when the
	 *  record is malformed (missing id or request object). */
	static bool ParseElicitationRequestRecord(const TSharedRef<FJsonObject>& Payload,
		FString& OutElicitationId, TSharedPtr<FJsonObject>& OutRequest);

	/** Goal carried on a raw update's _meta.codex.goal. Returns true for an
	 *  object or explicit null (cleared), false when absent/malformed. */
	static bool ExtractCodexGoal(const TSharedRef<FJsonObject>& RawUpdate,
		TSharedPtr<FJsonObject>& OutGoal);

	/** Goal carried by a claudeGoalRawUpdate meta record (OutGoal null =
	 *  cleared). Always "present" — the record itself is the signal. */
	static TSharedPtr<FJsonObject> ParseClaudeGoalRecord(const TSharedRef<FJsonObject>& Payload);

	/** The session a config RPC targets. An explicit live SessionId wins; a
	 *  named-but-dead one resolves to EMPTY (never a sibling chat — that
	 *  would read or write another chat's config); only an empty SessionId
	 *  uses the agent's fallback session. Shared by the UI and relay
	 *  resolvers so both transports keep identical semantics. */
	static FString ResolveChatTarget(const FString& SessionId, bool bSessionLive,
		const FString& AgentFallbackSession);

	/** Fired on the game thread whenever the cached chat list refreshes. */
	FSimpleMulticastDelegate OnChatListUpdated;

	/** The detached-runtime setting (UACPSettings::bDetachedRuntime), read at
	 *  every connection and session start. */
	static bool IsDetachedRuntimeEnabled();
	/** The state root whose daemon.json a detached daemon publishes (the shared DesktopV2 agents root). */
	static FString DaemonStateRoot();
	/** A detached daemon connection is up (or being established). */
	bool IsDaemonAttached() const;
	/** Sessions whose turn is open right now (prompting), for the close guard. */
	int32 CountActiveTurns() const;
	TArray<FString> GetPromptingSessions() const;
	/** Drains queued runtime frames on the game thread; for bounded waits outside the ticker. */
	void PumpClientFrames();
	/** The daemon's local chat page, "" until the daemon publishes one. Safe to show. */
	const FString& GetDaemonPageUrl() const { return DaemonPageUrl; }
	/** The same page with the admission token and an optional chat to select: only for
	 *  FPlatformProcess::LaunchURL, never for logs or UI. "" when there is no page. */
	FString GetDaemonPageLaunchUrl(const FString& SessionId = FString()) const;
	/** A newer bundled runtime is waiting for the daemon to go idle before it replaces it. */
	bool IsRuntimeUpdatePending() const { return bRuntimeUpdatePending; }
	/** Logs the connection mode, daemon identity, open sessions and, when a daemon is
	 *  attached, its `runtime.status` reply (NSAI.RuntimeStatus). Never logs the token. */
	void LogRuntimeStatus();
	/** Set by a daemon connect, consumed by the reattach coordinator on the next chat-list refresh. */
	bool ConsumeReattachPending();
	/** A daemon connection was (re)established; a chat-list refresh with live rows follows. */
	FSimpleMulticastDelegate OnRuntimeConnected;
	/** A session the daemon kept running is attached again and ready. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSessionReattached, const FString& /*SessionId*/);
	FOnSessionReattached OnSessionReattached;
	/** The runtime could not take an answer to a permission or form. The request
	 *  is still open, so its UI must let the user answer again. */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnInteractionResponseRejected, const FString& /*SessionId*/,
		const FString& /*RequestId*/, const FString& /*Message*/);
	FOnInteractionResponseRejected OnInteractionResponseRejected;

	bool CreateSession(const FString& SessionId, const FString& AgentName,
		const FString& WorkingDirectory, FString* OutError = nullptr, const FString& RequestedAuthMethod = FString());

	/**
	 * Resume with history, desktop-style: replay the runtime journal via
	 * session.load into the session manager (loading flag set so the mirror
	 * skips re-journaling), then start the runtime with resumeSessionId.
	 */
	bool ResumeSession(const FString& SessionId, const FString& AgentName,
		const FString& WorkingDirectory, FString* OutError = nullptr);

	/** Async refresh of the runtime chat list into the local cache. */
	void RefreshChatList();
	const TArray<FRuntimeChatSummary>& GetCachedChats() const { return CachedChats; }
	/** Current owned session identity; true with an empty ID means it is not yet known. */
	bool GetLiveSessionIdentity(const FString& SessionId, FString& AgentName, FString& ProviderSessionId) const;
	/** Why the last chat-list refresh failed: an error code
	 *  ("CATALOG_UNAVAILABLE", "NOT_CONNECTED", ...) plus a human-readable
	 *  message, both empty after a successful refresh. Set alongside every
	 *  OnChatListUpdated broadcast so the UI can show the reason for an
	 *  empty wall instead of quietly presenting "no sessions". */
	const FString& GetChatListErrorCode() const { return ChatListErrorCode; }
	const FString& GetChatListErrorMessage() const { return ChatListErrorMessage; }
	bool SendPrompt(const FString& SessionId, const FACPAgentPrompt& Prompt, FString* OutError = nullptr);
	bool CancelPrompt(const FString& SessionId);
	void CloseSession(const FString& SessionId);
	/** Retry only an idle failed/disconnected session. Completion acknowledges restart,
	 * never authentication or readiness; queued prompts remain owned until real ready. */
	bool BeginAuthenticationRetry(const FString& SessionId, const FString& RequestedAuthMethod, TFunction<bool()> IsCurrent,
		TFunction<void(bool, const FString&)> Completion, FString* OutError = nullptr);
	/** What a running terminal sign-in (for example Claude's `auth login`) shows:
	 *  the sign-in link, whether it waits for a pasted code, and its last lines. */
	struct FAuthProgress
	{
		FString MethodId;
		/** Always https://, or empty. */
		FString Url;
		bool bAwaitingInput = false;
		TArray<FString> Tail;
	};
	/** Unset when no sign-in is running for this chat. Game thread. */
	TOptional<FAuthProgress> GetAuthProgress(const FString& SessionId) const;
	/** Why the chat's last sign-in attempt failed; empty when it did not. */
	FString GetAuthFailure(const FString& SessionId) const;
	/** Send one line, such as a pasted authorization code, to the chat's running
	 *  sign-in. The text is never logged. Completion runs on the game thread. */
	bool SubmitAuthInput(const FString& SessionId, const FString& Text,
		TFunction<void(bool, const FString&)> Completion, FString* OutError = nullptr);
	/** Submit session.delete; use the completion overload to observe its result. */
	bool DeleteSession(const FString& SessionId);
	/** Completion reflects the server response, including enqueue/connection errors.
	 * Cached/live state is retained until the runtime acknowledges deletion.
	 * Matching hostd source acknowledges only after checked journal/catalog purge;
	 * an older sidecar may provide weaker acknowledgement semantics. Game thread. */
	bool DeleteSessionAsync(const FString& SessionId, TFunction<void(bool, const FString&)> Completion);
	/** Read one durable forward history page without replaying, attaching or starting an agent.
	 * Completion is called exactly once on the game thread; nullptr means failure. */
	bool LoadSessionPage(const FString& SessionId, const FString& Cursor, int32 MaxRecords,
		TFunction<void(TSharedPtr<FJsonObject>, const FString&)> Completion);
	bool HasLiveSession(const FString& SessionId) const;
	/** Requests acknowledged application of already-saved installed agents to a ready
	 * sidecar. True means admitted or saved for next start; inspect apply state for confirmation. */
	bool ReloadAgentConfiguration(FString* OutError = nullptr);
	enum class EAgentConfigurationApplyState : uint8 { Saved, Sending, Applied, Rejected, Unconfirmed, RestartRequired };
	struct FAgentConfigurationApplyState
	{
		EAgentConfigurationApplyState State = EAgentConfigurationApplyState::Saved;
		FString SavedRevision;
		FString SubmittedRevision;
		FString AppliedRevision;
		TArray<FString> AcceptedProviderIds;
		FString Message;
		bool IsPending() const { return State == EAgentConfigurationApplyState::Sending; }
	};
	const FAgentConfigurationApplyState& GetAgentConfigurationApplyState() const;
	FSimpleMulticastDelegate& OnAgentConfigurationApplyChanged();
	void NoteSavedAgentConfiguration(const FString& Revision);
	bool CanApplyAgentConfiguration() const;
	/** Observation only: never connects a host or starts a provider. Game thread. */
	TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> GetCurrentReadyClient() const;
	bool ApplySavedAgentConfiguration(const FACPCustomAgentDraft& Draft, const FString& Revision, FString& Error);
	/** Asynchronous, coalesced update status/check; never blocks the editor for downloads. */
	bool RequestAgentUpdates(bool bCheck, FString* OutError = nullptr);
	const TArray<TSharedPtr<FJsonValue>>& GetCachedAgentUpdates() const { return CachedAgentUpdates; }
	// A queued retry bit can survive a failed connection; it is not live work.
	bool AreAgentUpdatesPending() const { return bAgentUpdatesPending; }

	/** OutcomeMeta rides the selected outcome's `_meta` (AskUserQuestion
	 *  answers); ignored for the cancelled outcome (empty OptionId). */
	bool RespondToPermission(const FString& SessionId, const FString& PermissionId, const FString& OptionId,
		TSharedPtr<FJsonObject> OutcomeMeta = nullptr);
	/** Session owning a live permission request, "" when unknown. */
	FString FindSessionForPermission(const FString& PermissionId) const;
	/** Most recently started/resumed live session for an agent, "" if none. */
	FString FindSessionForAgent(const FString& AgentName) const;
	/** Parsed per-session state, for the synchronous UI getters. */
	FACPSessionModelState GetModelState(const FString& SessionId) const;
	FACPSessionModeState GetModeState(const FString& SessionId) const;
	TArray<TSharedPtr<FJsonValue>> GetConfigOptions(const FString& SessionId) const;
	/** Current advertised commands, including when a native tab opens after discovery. */
	TArray<FACPSlashCommand> GetCommands(const FString& SessionId) const;
	/** Last published runtime state; unset when this bridge no longer tracks the session. */
	TOptional<EACPClientState> GetSessionState(const FString& SessionId) const;
	/** Live provider authentication requirement only; replay does not set this signal. */
	bool SessionNeedsAuthentication(const FString& SessionId) const;
	/** Borrowed game-thread usage. Consume immediately; invalid after bridge mutation.
	 * No history read, connection, provider probe or per-model array copy. */
	const FACPUsageData* FindSessionUsage(const FString& SessionId) const;
	enum class EGoalControlState : uint8 { Idle, Sending, WaitingForAgent, Confirmed, Failed };
	struct FPlanGoalState
	{
		// Bounded presentation snapshot; the legacy delegate retains its original payload.
		static constexpr int32 MaxPlanEntries = 128;
		static constexpr int32 MaxPlanText = 1024;
		static constexpr int32 MaxGoalText = 4096;
		FACPPlan Plan;
		int32 TotalPlanEntries = 0;
		bool bPlanTruncated = false, bHasGoal = false, bGoalTextTruncated = false;
		bool bGoalFromHistory = false;
		FString Objective, Status, ControlMethod;
		TOptional<double> TokenBudget, TimeUsedSeconds, CreatedAt;
		EGoalControlState ControlState = EGoalControlState::Idle;
		FString ControlAction, ControlMessage;
		bool IsControlPending() const { return ControlState == EGoalControlState::Sending || ControlState == EGoalControlState::WaitingForAgent; }
	};
	/** Borrowed game-thread cache, no history load, provider request or hidden prompt. */
	const FPlanGoalState* FindSessionPlanGoal(const FString& SessionId) const;
	/** Actual runtime adapter routes. Unknown/legacy prompt methods remain display-only. */
	static bool IsGoalControlSupported(const FString& ProviderId, const FPlanGoalState& State, const FString& Action);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPlanGoalChanged, const FString& /*SessionId*/);
	FOnPlanGoalChanged OnPlanGoalChanged;
	bool SupportsReasoningControl(const FString& SessionId) const;
	FString GetReasoningEffort(const FString& SessionId) const;
	TArray<FString> GetReasoningEfforts(const FString& SessionId) const;
	bool SetReasoningEffort(const FString& SessionId, const FString& Value);
	bool SetSessionConfigValue(const FString& SessionId, const FString& ConfigId, const FString& Value);
	/** Boolean ACP values must remain JSON booleans; select values stay strings. */
	bool SetSessionConfigBoolean(const FString& SessionId, const FString& ConfigId, bool Value);

	/** Answer a structured form request. ResponseJson is the ACP elicitation
	 *  response object: {"action":"accept","content":{...}} / {"action":
	 *  "decline"} / {"action":"cancel"}. */
	bool RespondToElicitation(const FString& SessionId, const FString& ElicitationId, const FString& ResponseJson);
	/** Session owning a live elicitation id, "" when unknown. */
	FString FindSessionForElicitation(const FString& ElicitationId) const;
	struct FPendingPermissionRequest
	{
		FString SessionId, AgentName;
		FACPPermissionRequest Request;
	};
	struct FPendingElicitationRequest
	{
		FString SessionId, AgentName, RequestId;
		TSharedPtr<FJsonObject> Request;
	};
	/** Bounded snapshots for a UI opened after the live request event. Reading never responds. */
	TArray<FPendingPermissionRequest> GetPendingPermissionRequests(const FString& SessionId, int32 Limit = 64) const;
	TArray<FPendingElicitationRequest> GetPendingElicitationRequests(const FString& SessionId, int32 Limit = 64) const;

	/** Pause or clear the agent's active goal (session.goal_control). */
	bool SendGoalControl(const FString& SessionId, const FString& Action, FString* OutError = nullptr);
	/** Kill one client-owned terminal (session.kill_terminal). */
	bool KillTerminal(const FString& SessionId, const FString& TerminalId);

	/** Exact live ownership; these reads never connect a runtime or parse transcript text. */
	bool GetToolTerminal(const FString& SessionId, const FGuid& MessageId, const FString& ToolCallId, FRuntimeToolTerminalSnapshot& Out) const;
	bool StopToolTerminal(const FRuntimeToolTerminalSnapshot& Expected);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnToolTerminalChanged, const FString&);
	FOnToolTerminalChanged OnToolTerminalChanged;

	/** Stops the sidecar (editor shutdown / settings flip). */
	void Shutdown();

	/**
	 * The MCP server entry handed to adapters at session start. In detached
	 * mode this is the bundled NeoStack bridge as a stdio server: it finds
	 * this project's editor through Saved/NeoStackAI/runtime.json on every
	 * call, so editor tools survive an editor restart (new port, new token)
	 * and fail fast with a wait_for_editor hint while the editor is away.
	 * Otherwise, or when the bridge binary is not bundled, it is the
	 * editor's own HTTP endpoint. Null when neither is available.
	 */
	static TSharedPtr<FJsonObject> BuildEditorMcpServerEntry();

private:
	bool SendSessionConfigValue(const FString& SessionId, const FString& ConfigId, TSharedRef<FJsonValue> Value);
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNativeRuntimeConfigScalarTest;
	TFunction<bool(const TSharedPtr<FJsonObject>&)> ConfigRequestOverride;
	// Read-only refusal of preexisting/background ownership in the explicit diagnostic.
	friend class FNativeToolStopRuntimeAcceptance;
	// Detached-daemon seams: a fake listener instead of a spawned process, a
	// scratch state root, and the setting/identity without touching config.
	friend class FRuntimeDaemonSocketTest;
	friend class FRuntimeDaemonElectionTest;
	friend class FRuntimeDaemonReattachTest;
	friend class FRuntimeCloseGuardTest;
	TFunction<bool(const FString& /*StateRoot*/, const FString& /*Arguments*/, uint32& /*OutPid*/, FString* /*OutError*/)> SpawnOverride;
	TOptional<FString> StateRootOverride;
	TOptional<FString> BundledIdentityOverride;
public:
	static TOptional<bool> DetachedModeOverrideForTest;
private:
#endif
	FRuntimeHostSessionBridge();
	FRuntimeHostSessionBridge(const FRuntimeHostSessionBridge&) = delete;
	FRuntimeHostSessionBridge& operator=(const FRuntimeHostSessionBridge&) = delete;
	friend class FNativeRuntimeSessionActionsTest;
	friend class FNativeAgentAuthenticationRetryTest;
	friend class FNativeTerminalSignInBridgeTest;
	friend class FNativeExplicitAccountIntentTest;
	friend class FNativeRuntimePlanGoalTest;
	friend class FNativeRuntimeAgentApplyTest;
	friend class FNativePromptPresentationRuntimeTest;
	TSharedPtr<FAgentConfigurationApply> AgentConfigurationApply;
	bool bConfigurationApplyAllowed = true;

	struct FAuthenticationRetry
	{
		bool bCloseAcknowledged = false, bTerminalObserved = false, bStartPending = false;
		double Deadline = 0, NextAttempt = 0;
		TFunction<bool()> IsCurrent;
		TFunction<void(bool, const FString&)> Finish;
		TFunction<void()> Start;
	};
	bool TickAuthenticationRetries(float DeltaTime);
	FTSTicker::FDelegateHandle AuthenticationRetryTicker;
	bool bCatalogUnavailable = false;
	struct FBridgeSession
	{
		FString AgentName;
		FString WorkingDirectory;
		TSharedPtr<FAuthenticationRetry> AuthenticationRetryOwner;
		bool bRuntimeTerminalObserved = false;
		bool bNeedsAuthentication = false;
		bool bAuthenticationRestartSent = false;
		/** A sign-in started and has neither succeeded nor ended the session. */
		bool bAuthenticationInFlight = false;
		TOptional<FAuthProgress> AuthProgress;
		FString AuthFailure;
		/** The last prompt sent, and a copy (fresh ids) to resend once after a
		 *  prompt failed because the account was signed out. */
		TSharedPtr<FJsonObject> LastPromptParams;
		TSharedPtr<FJsonObject> AuthResendPrompt;
		bool bSignedInSinceAuthFailure = false;
		FString ProviderSessionId;
		EACPClientState LastState = EACPClientState::Connecting;
		FString LastStateMessage;
		/** Prompts accepted before the runtime reported ready; flushed on the
		 *  first ready session-state so an early send is never lost. */
		bool bRuntimeReady = false;
		bool bStartRejected = false;
		bool bFirstPromptSent = false;
		/** Last configOptions JSON applied from a session-state frame, so
		 *  repeated frames (every turn-state change resends them) don't
		 *  re-parse and re-broadcast identical config. */
		FString LastStateConfigJson;
		/** History replay in progress: permission/meta records are skipped
		 *  and prompt records become user messages instead of live events. */
		bool bReplaying = false;
		bool bPersistenceBarrierHeld = false;
		/** Cached history is replaced only once real transcript content arrives. */
		bool bReplayContentStarted = false;
		bool bReplayProjectionPending = false;
		bool bReplayFailed = false;
		uint64 ReplayGeneration = 0;
		// Ownership of a synchronous update drain, not a durable journal sequence.
		uint64 UpdateDispatchSerial = 0;
		TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> ReplayWriteAllowed;
		/** A tool call is mid-flight this turn (drives prompting_executing_tool). */
		bool bToolActive = false;
		FRuntimeToolTerminalCache ToolTerminals;
		/** From the acpInitialized meta record's promptCapabilities. Unknown is
		 *  not "unsupported": only a reported false refuses an image. */
		bool bSupportsImage = false;
		bool bImageSupportKnown = false;
		TArray<TSharedPtr<FJsonObject>> QueuedPrompts;
		// Caller-owned caches for the shared session-update parser.
		FACPSessionModelState ModelState;
		FACPSessionModeState ModeState;
		TArray<TSharedPtr<FJsonValue>> ConfigOptions;
		TArray<FACPSlashCommand> AvailableCommands;
		FACPUsageData Usage;
		FPlanGoalState PlanGoal;
		FGuid PlanGoalLifetime = FGuid::NewGuid(), GoalControlToken;
		double GoalControlDeadline = 0;
		FString RequestedGoalObjective;
		TOptional<double> RequestedGoalCreatedAt;
		TMap<FString, bool> BooleanOptions;
		bool bUsesConfigOptions = false;
		FString ReasoningOptionId;
		TArray<FString> ReasoningEfforts;
		FString ReasoningEffort;
		/** The daemon has this chat open: after replay, session.attach instead of session.start. */
		bool bAttachInsteadOfStart = false;
		/** Attached to a daemon-run chat (vs started by this connection). */
		bool bAttached = false;
		bool bReattachAnnounced = false;
		/** Waiting for the daemon connection to come back before attaching again. */
		bool bAwaitingReattach = false;
		/** Journal cursor of the last live record received, for gap-free reattach. */
		TOptional<uint64> LastLocalSeq;
		/** `endCursor` of the last replay page: where live delivery must continue. */
		FString LastLoadEndCursor;
	};

	bool EnsureConnected(FString* OutError);
	/** Detached mode: connect to the published daemon or spawn one and wait for it. */
	bool EnsureDaemonConnected(FString* OutError);
	void WireClientDelegates();
	void HandleDaemonConnected();
	void ContinueDaemonConnected();
	/** Subscribe to a chat the daemon has open; `AfterSeq` continues delivery gap-free. */
	void AttachSession(const FString& SessionId, TOptional<uint64> AfterSeq);
	void SendResumedSessionStart(const FString& SessionId);
	FString ResolvedStateRoot() const;
	bool bDaemonMode = false;
	bool bReattachPending = false;
	bool bRuntimeUpdatePending = false;
	FString DaemonPageUrl;
	FString DaemonPageToken;
	/** Shutdown() ran: deferred recovery work must not start a new runtime. */
	bool bShutdownRequested = false;
	uint32 ConnectedDaemonPid = 0;
	uint64 ConnectedDaemonStartedAtMs = 0;
	/** The sidecar died (fatal frame / process exit): fail every tracked
	 *  session over to Error and drop the client so the next action
	 *  respawns a fresh runtime. */
	void HandleClientLost(const FString& Reason);
	void HandleInstallProgress(const FString& AgentId, const FString& Phase,
		const FString& Label, uint64 Received, uint64 Total);
	void FailAllSessions(const FString& Reason);
	bool DispatchPrompt(const FString& SessionId, const TSharedPtr<FJsonObject>& Params, FString* OutError = nullptr);
	void HandleSessionEvent(const FString& SessionId, TSharedPtr<FJsonObject> Record);
	void HandleSessionState(const FString& SessionId, TSharedPtr<FJsonObject> Frame);
	void HandleUpdateRecord(const FString& SessionId, FBridgeSession& Session,
		const TSharedPtr<FJsonObject>& Payload);
	void BroadcastState(const FString& SessionId, FBridgeSession& Session,
		EACPClientState NewState, const FString& Message);

	void RequestHistoryPage(const FString& SessionId, const FString& Cursor);
	void HandleHistoryPageResponse(const FString& SessionId, const FGuid& Lifetime, uint64 Generation,
		bool bOk, const TSharedPtr<FJsonObject>& Payload);
	void FinishReplayAndStart(const FString& SessionId);
	void StartResumedSession(const FString& SessionId);
	void FailReplay(const FString& SessionId, const FString& Message);
	void ApplyReplayRecord(const FString& SessionId, FBridgeSession& Session,
		const TSharedPtr<FJsonObject>& Record);
	static void ApplyInitializeRecord(FBridgeSession& Session, const TSharedPtr<FJsonObject>& Payload);
	FRuntimeHostClient::FResponseCallback InteractionResponse(const FString& What, const FString& SessionId, const FString& RequestId);
	static FString ReadReplayPrompt(const TSharedPtr<FJsonObject>& Payload);
	static void DispatchReplayUpdate(FBridgeSession& Session, const FACPSessionUpdate& Update,
		TFunctionRef<void(const FACPSessionUpdate&)> Emit, TFunction<bool()> IsCurrent = nullptr);
	static void FinishReplayUpdates(FBridgeSession& Session,
		TFunctionRef<void(const FACPSessionUpdate&)> Emit);
	static void FailReplayUpdates(FBridgeSession& Session, FACPSessionManager& SessionManager,
		const FString& SessionId, const FString& Message, TFunctionRef<void(const FACPSessionUpdate&)> Emit,
		TFunction<bool()> IsCurrent = nullptr);
	friend class FRuntimeHistoryReplayOrderTest;
	friend class FRuntimeHistoryReplayFailureTest;
	friend class FRuntimeReasoningRestoreTest;
	friend class FRuntimeReplayReentryTest;
	friend class FRuntimeParserReentryTest;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<void(const FString&)> ReasoningWritebackForTest;
#endif
	friend class FRuntimeReplayWorkerShutdownTest;

	struct FReplayProjectionResult
	{
		bool bSucceeded = false;
		bool bNeedsWrite = false;
	};
	struct FReplayProjectionJob
	{
		FString SessionId;
		uint64 Generation = 0;
		bool bWriting = false;
		TFuture<FReplayProjectionResult> Future;
	};
	void CheckReplayProjection(const FString& SessionId, uint64 Generation, int32 MessageCount);
	void WriteReplayProjection(const FString& SessionId, uint64 Generation,
		const FACPSessionMetadata& Metadata, const TArray<FACPChatMessage>& Messages);
	void EnsureReplayProjectionTicker();
	void InvalidateReplayProjection(const FString& SessionId);
	bool TickReplayProjection(float DeltaTime);
	TArray<TUniquePtr<FReplayProjectionJob>> ReplayProjectionJobs;
	TSet<FString> PendingReplayBarrierReleases;
	TSharedPtr<bool> PersistenceCallbackLifetime = MakeShared<bool>(true);
	TUniquePtr<FReplayProjectionWorker> ReplayProjectionWorker;
	FTSTicker::FDelegateHandle ReplayProjectionTicker;
	uint64 NextReplayGeneration = 1;

	TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Client;
	TMap<FString, FBridgeSession> Sessions;
	TArray<FRuntimeChatSummary> CachedChats;
	TArray<TSharedPtr<FJsonValue>> CachedAgentUpdates;
	bool bAgentUpdatesPending = false;
	bool bAgentUpdateCheckQueued = false;
	double LastAgentUpdateRequest = -10.0;
	FString ChatListErrorCode;
	FString ChatListErrorMessage;
	/** Working directory for a resume, held until replay finishes. */
	TMap<FString, FString> PendingResumeCwd;
	/** Live permission id -> owning session, for agent-scoped responders. */
	TMap<FString, FString> PendingPermissionSessions;
	/** Live elicitation id -> owning session. */
	TMap<FString, FString> PendingElicitationSessions;
	TMap<FString, FPendingPermissionRequest> PendingPermissionRequests;
	TMap<FString, FPendingElicitationRequest> PendingElicitationRequests;
	void CachePermissionRequest(const FString& SessionId, const FString& AgentName, const FACPPermissionRequest& Request);
	void CacheElicitationRequest(const FString& SessionId, const FString& AgentName, const FString& RequestId, const TSharedPtr<FJsonObject>& Request);
	void ResolvePermissionRequest(const FString& RequestId);
	void ResolveElicitationRequest(const FString& RequestId);
	friend class FRuntimePendingRequestSnapshotTest;

	/** Drops this session's entries from both pending-request maps. */
	void DropPendingRequestsForSession(const FString& SessionId);
	void CachePlan(const FString& SessionId, FBridgeSession& Session, const FACPPlan& Plan);
	bool CacheGoal(const FString& SessionId, FBridgeSession& Session, const TSharedPtr<FJsonObject>& Goal);
	void HandleGoalControlResponse(const FString& SessionId, const FGuid& Lifetime, const FGuid& Token,
		bool bOk, const TSharedPtr<FJsonObject>& Payload);
	void HandleGoalControlRejected(const FString& SessionId, FBridgeSession& Session, const TSharedPtr<FJsonObject>& Payload);
	void EnsureGoalControlTicker();
	bool TickGoalControls(float DeltaTime);
	void RefreshGoalControlTicker();
	void ClearPlanGoals();
	FTSTicker::FDelegateHandle GoalControlTicker;
	/** Agent -> most recently started/resumed session. */
	TMap<FString, FString> LatestSessionForAgent;
};
