// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
struct FACPUsageData;

/**
 * Maps live ACP agent activity onto PostHog's AI-observability event schema
 * (https://posthog.com/docs/ai-observability) and captures it through
 * FNeoTelemetry:
 *
 *   chat session                -> $ai_session_id (groups traces)
 *   one agent turn              -> one trace ($ai_trace event + $ai_trace_id)
 *   the turn's LLM work         -> one $ai_generation (ACP hides the agent's
 *                                  individual model calls, so the turn is the
 *                                  finest honest granularity)
 *   each tool call              -> one metadata-only $ai_span on completion
 *
 * Launch telemetry is metadata-only. Prompt/response/thought text, plans, raw
 * tool input/output, locations, and detailed errors never enter the queue.
 * AI-content telemetry is disabled; the retained content setting is ignored.
 * Everything rides the normal FNeoTelemetry queue, so opt-out, batching,
 * retry, and disk persistence
 * apply unchanged.
 *
 * Binds the same FACPAgentManager raw taps as the session mirror; updates
 * arriving outside an active turn (adapter history replays on resume) are
 * deliberately ignored so replayed conversations are never double-counted.
 * Game thread only.
 */
class FNeoTelemetryTraces
{
public:
	static FNeoTelemetryTraces& Get();

	void Initialize();
	void Shutdown();

private:
	FNeoTelemetryTraces() = default;

	struct FToolSpan
	{
		FString ToolCallId;
		FString Title;
		FString ToolKind;
		FString Status;
		double StartSeconds = 0.0;
		TSharedPtr<FJsonValue> RawInput;
		TSharedPtr<FJsonValue> RawOutput;
		TArray<TSharedPtr<FJsonValue>> Content;
		TArray<TSharedPtr<FJsonValue>> Locations;
		bool bEmitted = false;
	};

	/** Session-cumulative token/cost totals (from the adapter's usage
	 *  reporting); per-turn numbers are deltas between snapshots. */
	struct FUsageSnapshot
	{
		int64 InputTokens = 0;
		int64 OutputTokens = 0;
		int64 CacheReadTokens = 0;
		int64 CacheWriteTokens = 0;
		double CostUsd = 0.0;
	};

	struct FTurnState
	{
		bool bActive = false;
		FString TraceId;
		FString AgentName;
		FString PromptText;
		FString AssistantText;
		FString ThoughtText;
		double StartSeconds = 0.0;
		TArray<FString> ToolOrder;
		TMap<FString, FToolSpan> Tools;
		TArray<TSharedPtr<FJsonValue>> PlanEntries;
		int64 ContextTokensUsed = -1;
		int64 ContextWindowSize = -1;
		int32 PermissionsRequested = 0;
		int32 PermissionsCancelled = 0;
		FUsageSnapshot UsageAtTurnStart;
	};

	void HandlePromptSent(const FString& SessionId, const FString& AgentName, const FString& PromptText);
	void HandleRawUpdate(const FString& SessionId, const FString& AgentName, const TSharedRef<FJsonObject>& Update);
	void HandleRawPermissionRequest(const FString& SessionId, const FString& AgentName, const FString& RequestId, const TSharedRef<FJsonObject>& Params);
	void HandlePermissionResolved(const FString& SessionId, const FString& AgentName, const FString& RequestId, const FString& OptionId);
	void HandlePromptUsage(const FString& SessionId, const FString& AgentName, const FACPUsageData& Usage);
	void HandlePromptComplete(const FString& SessionId, const FString& AgentName, const FString& StopReason);
	void HandleAgentError(const FString& SessionId, const FString& AgentName, int32 Code, const FString& Message);

	void EmitSpan(const FString& SessionId, const FTurnState& Turn, FToolSpan& Span);
	void EmitTurn(const FString& SessionId, FTurnState& Turn, const FString& StopReason, const TSharedPtr<FJsonObject>& Error);

	/** Base props shared by every $ai_* event of a turn. */
	TSharedRef<FJsonObject> TraceBaseProps(const FString& SessionId, const FTurnState& Turn) const;

	TMap<FString, FTurnState> Turns;             // keyed by NeoStack session id
	TMap<FString, FString> SessionModel;         // model sniffed from config options, per session
	TMap<FString, FString> SessionRealModel;     // model name from usage reporting (authoritative)
	TMap<FString, FUsageSnapshot> SessionUsage;  // cumulative totals per session
	TMap<FString, double> SessionLastTurnCost;   // adapter-reported cost of the last turn

	FDelegateHandle PromptSentHandle;
	FDelegateHandle PromptUsageHandle;
	FDelegateHandle RawUpdateHandle;
	FDelegateHandle RawPermissionRequestHandle;
	FDelegateHandle PermissionResolvedHandle;
	FDelegateHandle PromptCompleteHandle;
	FDelegateHandle AgentErrorHandle;
	bool bInitialized = false;
};
