// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Containers/Ticker.h"

class FACPSessionManager;
struct FACPActiveSession;
struct FNeoStackAgentRuntimeResumeResult;

/**
 * FAgentService — Headless service layer for AI agent orchestration.
 *
 * This singleton owns orchestration independently of the native workspace:
 *
 *   1. Message persistence — subscribes to FACPAgentManager delegates and
 *      persists streaming chunks to FACPSessionManager in real-time.
 *   2. Prompt/session-config surface — CreateSession/SendPrompt/CancelPrompt
 *      and generic ACP config option read/write, consumed by the native workspace and
 *      the session mirror/remote-control path.
 *
 * Session resume is shared by native and remote clients, preserving the original
 * provider/cwd binding. Bounded local history reads live in FNeoStackChatStore;
 * model/mode and permission operations use the existing typed agent services.
 *
 * Any frontend (native workspace, relay, IDE, code review tool) subscribes to
 * this service's delegates and calls its API. The service is initialized at
 * module startup and runs for the lifetime of the editor process.
 *
 * FAgentService does NOT depend on any UI.
 */

DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnServiceConfigOptionsAvailable, const FString& /*SessionId*/, const FString& /*AgentName*/, const FString& /*ConfigOptionsJson*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnServiceCommandsAvailable, const FString& /*SessionId*/, const FString& /*CommandsJson*/);
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnServiceSessionListUpdated, const FString& /*AgentName*/, const FString& /*SessionsJson*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnServiceUsageUpdated, const FString& /*UsageJson*/);

class NEOSTACKAI_API FAgentService
{
public:
	static FAgentService& Get();

	/** Initialize the service — binds delegates, connects agents, fetches session lists.
	 *  Called once at module startup. Safe to call multiple times (no-op after first). */
	void Initialize();

	/** Shutdown — unbind delegates, clean up. */
	void Shutdown();

	/** Whether Initialize() has been called. */
	bool IsInitialized() const { return bInitialized; }

	// ── Session Lifecycle ───────────────────────────────────────────

	/** Create a new session. Returns JSON { sessionId, agentName }. */
	FString CreateSession(const FString& AgentName, const FString& RequestedAuthMethod = FString());

	/** Resume or select a known chat without constructing a UI bridge.
	 * Returns {success, loading?, agentName?, error?}. Preserves original runtime cwd. */
	FString ResumeSession(const FString& SessionId);

	/** Send a prompt. Returns JSON {accepted, requestId, errorCode?, message?}. */
	FString SendPrompt(const FString& SessionId, const FString& Text, const FString& RequestId = FString());

	/** Cancel current prompt. Returns JSON {accepted, requestId, errorCode?, message?}. */
	FString CancelPrompt(const FString& SessionId, const FString& RequestId = FString());

	// ── Models & Modes ──────────────────────────────────────────────

	/** Get all generic ACP config options for a live session. Returns a JSON array. */
	FString GetSessionConfigOptions(const FString& SessionId) const;

	/** Set a string or boolean generic ACP config option. Returns {accepted,...}. */
	FString SetSessionConfigOption(const FString& SessionId, const FString& ConfigId, const FString& ValueJson);

	// ── Delegates (for any frontend to subscribe) ───────────────────

	/** Fired with the complete, current generic config option array for a session. */
	FOnServiceConfigOptionsAvailable OnConfigOptionsAvailable;

	/** Fired when slash commands become available */
	FOnServiceCommandsAvailable OnCommandsAvailable;

	/** Fired when an agent's session list is received (from ACP or local history) */
	FOnServiceSessionListUpdated OnSessionListUpdated;

	/** Fired when usage/rate limit data updates */
	FOnServiceUsageUpdated OnUsageUpdated;

private:
	friend class FNativeChatResumeRetryTest;
	friend class FNativeChatPendingAttachmentTest;
	friend class FRuntimeHistoryReplayOrderTest;
	friend class FNativeTranscriptReducerParityTest;
	friend class FRuntimeHistoryReplayFailureTest;
	void ApplySessionUpdate(FACPSessionManager& Sessions, const FString& SessionId, const FACPSessionUpdate& Update);
	void FinalizeStreamingMessage(FACPSessionManager& Sessions, const FString& SessionId);
	static bool ShouldSelectActiveSession(const FACPActiveSession& Session, bool bHasRuntimeSession);
	static FNeoStackAgentRuntimeResumeResult RunResumeAttempt(FACPSessionManager& Sessions, const FString& SessionId,
		TFunctionRef<FNeoStackAgentRuntimeResumeResult()> StartRuntime);

	FAgentService() = default;
	~FAgentService();

	FAgentService(const FAgentService&) = delete;
	FAgentService& operator=(const FAgentService&) = delete;

	/** Subscribe to all FACPAgentManager delegates. */
	void BindDelegates();
	void UnbindDelegates();

	/** Finalize any in-progress streaming message for a session. */
	void FinalizeStreamingMessage(const FString& SessionId);

	/** Current accepted prompt request, used to correlate asynchronous errors. */
	TMap<FString, FString> ActivePromptRequestIds;

	// ── JSON Helpers ────────────────────────────────────────────────

	static FString JsonToCompactString(const TSharedRef<FJsonObject>& Obj);
	static FString JsonArrayToCompactString(const TArray<TSharedPtr<FJsonValue>>& Arr);

private:
	bool bInitialized = false;

	/** Per-session streaming message index — tracks which assistant message is being streamed. */
	TMap<FString, int32> StreamingMessageIndices;

	/** Per-session previous state — used to detect transitions. */
	TMap<FString, EACPClientState> PreviousSessionStates;

	/** Sessions whose session/load replay is for agent context only; keep cached UI/persistence. */
	TSet<FString> PreserveCachedReplaySessions;

	/** Delegate handles for cleanup. */
	FDelegateHandle AgentMessageHandle;
	FDelegateHandle AgentStateHandle;
	FDelegateHandle AgentErrorHandle;
	FDelegateHandle ConfigOptionsAvailableHandle;
	FDelegateHandle CommandsAvailableHandle;
	FDelegateHandle AuthCompleteHandle;
	FDelegateHandle SessionListHandle;
};
