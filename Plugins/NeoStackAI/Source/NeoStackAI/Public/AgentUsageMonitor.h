// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Containers/Ticker.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

class FAgentUsageCredentialWorker;
struct FAgentUsageCredentialJob;

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAgentUsageDataUpdated, const FString& /*AgentName*/, const FAgentRateLimitData& /*Data*/);

/**
 * Singleton service that reads OAuth credentials from CLI config files on disk
 * and polls usage/rate-limit APIs for Claude Code and Codex.
 *
 * Does NOT perform token refresh — the CLI tools own their tokens.
 * If a token is expired, we surface a "re-authenticate" message.
 */
class NEOSTACKAI_API FAgentUsageMonitor
{
public:
	static FAgentUsageMonitor& Get();

	/** Start periodic polling (call once from module startup) */
	void Initialize();

	/** Stop polling and clean up (call from module shutdown) */
	void Shutdown();

	/** Trigger an immediate usage fetch for the given agent (e.g. on agent switch) */
	void RequestUsageUpdate(const FString& AgentName);

	/** Explicit single fetch. Does not select an agent for periodic polling. */
	bool RequestUsageOnce(const FString& AgentName);

	/** A visible meter keeps its agent polled. Counted per agent: two chat panes on
	 *  different agents are both polled, and closing one never stops the other. */
	void WatchUsage(const FString& AgentName);
	void UnwatchUsage(const FString& AgentName);

	/** Get the most recently cached usage data for an agent */
	const FAgentRateLimitData& GetCachedUsage(const FString& AgentName) const;

	/** Returns true if we support usage monitoring for this agent name */
	static bool IsAgentSupported(const FString& AgentName);

	/** Broadcast when usage data changes (UI subscribes to this) */
	FOnAgentUsageDataUpdated OnUsageDataUpdated;

private:
	FAgentUsageMonitor();
	~FAgentUsageMonitor();

	// Non-copyable
	FAgentUsageMonitor(const FAgentUsageMonitor&) = delete;
	FAgentUsageMonitor& operator=(const FAgentUsageMonitor&) = delete;

	// ---- Owned background credential reading ----
	TUniquePtr<FAgentUsageCredentialWorker> CredentialWorker;
	TArray<TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>> CredentialJobs;
	void DrainCredentials();
	void CompleteCredentials(const TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>& Job);

	// ---- HTTP fetching ----

	struct FRequestIdentity
	{
		FString AgentName, ClaudeTier;
		FHttpRequestPtr Http;
		double Deadline = 0;
		bool bClaude = false;
	};
	bool RequestUsage(const FString& AgentName);
	uint64 BeginRequest(const FString& AgentName, bool bClaude);
	bool AttachRequest(uint64 Ticket, const FHttpRequestRef& Request);
	void FinishRequest(uint64 Ticket, TOptional<FAgentRateLimitData> Parsed, FString Error);
	void FetchClaudeUsage(uint64 Ticket, const FString& AccessToken);
	void FetchCodexUsage(uint64 Ticket, const FString& AccessToken, const FString& AccountId);
	void HandleResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bSuccess, uint64 Ticket);
	FAgentRateLimitData ParseClaudeUsageResponse(const TSharedPtr<FJsonObject>& Json, const FRequestIdentity& Identity) const;
	FAgentRateLimitData ParseCodexUsageResponse(const TSharedPtr<FJsonObject>& Json, const FRequestIdentity& Identity) const;
	TMap<uint64, FRequestIdentity> Requests;
	uint64 NextRequest = 0;
	static constexpr int32 MaxRequests = 4;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNativeRateLimitProducerTest;
	friend class FNativeClaudeUsageLimitsTest;
	friend class FNativeRateLimitCredentialWorkerTest;
#endif

	/** Infer plan name from rateLimitTier credential field */
	static FString InferPlanFromTier(const FString& Tier);

	// ---- Polling ----

	bool Tick(float DeltaTime);
	FTSTicker::FDelegateHandle TickerHandle;

	/** Currently monitored agent name (set by RequestUsageUpdate) */
	FString ActiveAgentName;

	struct FWatch { int32 Count = 0; double LastFetchSeconds = 0.0; };
	/** Agents kept polled by visible meters. */
	TMap<FString, FWatch> Watched;

	/** Cached usage data per agent */
	TMap<FString, FAgentRateLimitData> CachedData;

	/** Default empty data for GetCachedUsage when no data exists */
	static const FAgentRateLimitData EmptyData;

	/** Time of last fetch attempt */
	double LastFetchTimeSeconds = 0.0;

	/** Polling interval in seconds */
	static constexpr double PollIntervalSeconds = 90.0;

	/** Retry interval after error */
	static constexpr double RetryIntervalSeconds = 30.0;


	bool bInitialized = false;

};
