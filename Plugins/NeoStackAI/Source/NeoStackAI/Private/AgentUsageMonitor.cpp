// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AgentUsageMonitor.h"
#include "AgentUsageCredentials.h"
#include "NativeChat/NativeChatJson.h"
#include "NeoStackAIModule.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

const FAgentRateLimitData FAgentUsageMonitor::EmptyData;

FAgentUsageMonitor::FAgentUsageMonitor() = default;
FAgentUsageMonitor::~FAgentUsageMonitor() = default;

FAgentUsageMonitor& FAgentUsageMonitor::Get()
{
	static FAgentUsageMonitor Instance;
	return Instance;
}

void FAgentUsageMonitor::Initialize()
{
	if (bInitialized)
	{
		return;
	}
	bInitialized = true;

	// 1.173s interval reduces overlap with engine's 1.0s stat flush cycle
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FAgentUsageMonitor::Tick), 1.173f);
}

void FAgentUsageMonitor::Shutdown()
{
	check(IsInGameThread());
	bInitialized = false;
	if (TickerHandle.IsValid()) FTSTicker::RemoveTicker(TickerHandle);
	TickerHandle.Reset();
	TArray<FHttpRequestPtr> Detached;
	for (auto& Pair : Requests) if (Pair.Value.Http) { Pair.Value.Http->OnProcessRequestComplete().Unbind(); Detached.Add(Pair.Value.Http); }
	for (auto& Job : CredentialJobs) Job->Control->Cancelled.store(true);
	Requests.Empty(); CachedData.Empty(); ActiveAgentName.Empty(); Watched.Empty();
	for (auto& Request : Detached) Request->CancelRequest();
	// The module cannot unload while credential worker code is still executing.
	if (CredentialWorker) CredentialWorker->Shutdown();
	CredentialWorker.Reset(); CredentialJobs.Empty();
}

bool FAgentUsageMonitor::IsAgentSupported(const FString& AgentName)
{
	return ACPAgentIdentity::IsClaudeName(AgentName) || ACPAgentIdentity::IsCodexName(AgentName);
}

void FAgentUsageMonitor::RequestUsageUpdate(const FString& AgentName)
{
	check(IsInGameThread());
	if (!bInitialized) return;
	ActiveAgentName = AgentName;
	RequestUsage(AgentName);
}

void FAgentUsageMonitor::WatchUsage(const FString& AgentName)
{
	check(IsInGameThread());
	if (!bInitialized || !IsAgentSupported(AgentName)) return;
	const FString Agent = AgentName; // The fetch can broadcast and re-enter.
	if (++Watched.FindOrAdd(Agent).Count == 1) RequestUsage(Agent);
}

void FAgentUsageMonitor::UnwatchUsage(const FString& AgentName)
{
	check(IsInGameThread());
	FWatch* Watch = Watched.Find(AgentName);
	if (Watch && --Watch->Count <= 0) Watched.Remove(AgentName);
}

bool FAgentUsageMonitor::RequestUsageOnce(const FString& AgentName)
{
	check(IsInGameThread());
	return RequestUsage(AgentName);
}

uint64 FAgentUsageMonitor::BeginRequest(const FString& AgentName, bool bClaude)
{
	if (!bInitialized || !IsAgentSupported(AgentName) || Requests.Num() >= MaxRequests || CredentialJobs.Num() >= MaxRequests) return 0;
	for (const auto& Pair : Requests) if (Pair.Value.AgentName == AgentName) return 0;
	FRequestIdentity Identity; Identity.AgentName = AgentName; Identity.bClaude = bClaude;
	Identity.Deadline = FPlatformTime::Seconds() + 40;
	const uint64 Ticket = ++NextRequest; Requests.Add(Ticket, MoveTemp(Identity));
	FAgentRateLimitData& Data = CachedData.FindOrAdd(AgentName);
	Data.AgentName = AgentName; Data.bIsLoading = true; Data.ErrorMessage.Reset();
	// Broadcast a value snapshot: reentrant callbacks can change the cache/map.
	const auto Snapshot = Data;
	OnUsageDataUpdated.Broadcast(Snapshot.AgentName, Snapshot);
	return Requests.Contains(Ticket) ? Ticket : 0;
}

bool FAgentUsageMonitor::RequestUsage(const FString& AgentName)
{
	const FString RequestedAgent = AgentName; // Callers may pass ActiveAgentName by reference.
	if (!bInitialized || !IsAgentSupported(RequestedAgent)) return false;
	for (const auto& Pair : Requests) if (Pair.Value.AgentName == RequestedAgent) return true;
	const bool bClaude = ACPAgentIdentity::IsClaudeName(RequestedAgent);
	const uint64 Ticket = BeginRequest(RequestedAgent, bClaude);
	if (!Ticket) return false;
	if (ActiveAgentName == RequestedAgent) LastFetchTimeSeconds = FPlatformTime::Seconds();
	if (FWatch* Watch = Watched.Find(RequestedAgent)) Watch->LastFetchSeconds = FPlatformTime::Seconds();
	if (!CredentialWorker) CredentialWorker = MakeUnique<FAgentUsageCredentialWorker>();
	const auto Job = MakeShared<FAgentUsageCredentialJob, ESPMode::ThreadSafe>();
	Job->Ticket = Ticket; Job->bClaude = bClaude;
	Job->Control->Deadline = FPlatformTime::Seconds() + FAgentUsageCredentialWorker::CredentialTimeoutSeconds;
	CredentialJobs.Add(Job);
	if (!CredentialWorker->Enqueue(Job))
	{
		CredentialJobs.Remove(Job);
		FinishRequest(Ticket, {}, TEXT("Usage credential worker is unavailable. Refresh to try again."));
	}
	return true;
}

bool FAgentUsageMonitor::AttachRequest(uint64 Ticket, const FHttpRequestRef& Request)
{
	auto* Identity = Requests.Find(Ticket);
	if (!Identity || Identity->Http) return false;
	Identity->Http = Request;
	Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
	Request->SetTimeout(30);
	Request->OnProcessRequestComplete().BindRaw(this, &FAgentUsageMonitor::HandleResponse, Ticket);
	return true;
}

void FAgentUsageMonitor::FinishRequest(uint64 Ticket, TOptional<FAgentRateLimitData> Parsed, FString Error)
{
	check(IsInGameThread());
	FRequestIdentity Identity;
	if (!Requests.RemoveAndCopyValue(Ticket, Identity)) return;
	if (Identity.Http) Identity.Http->OnProcessRequestComplete().Unbind();
	for (auto& Job : CredentialJobs) if (Job->Ticket == Ticket) Job->Control->Cancelled.store(true);
	if (!bInitialized) return;
	FAgentRateLimitData& Data = CachedData.FindOrAdd(Identity.AgentName);
	if (Parsed) Data = MoveTemp(*Parsed);
	Data.AgentName = Identity.AgentName; Data.bIsLoading = false; Data.ErrorMessage = MoveTemp(Error);
	const FAgentRateLimitData Snapshot = Data;
	OnUsageDataUpdated.Broadcast(Identity.AgentName, Snapshot);
}

const FAgentRateLimitData& FAgentUsageMonitor::GetCachedUsage(const FString& AgentName) const
{
	const FAgentRateLimitData* Found = CachedData.Find(AgentName);
	return Found ? *Found : EmptyData;
}

// ============================================================================
// Ticker
// ============================================================================

bool FAgentUsageMonitor::Tick(float DeltaTime)
{
	DrainCredentials();
	if (!bInitialized) return false;
	double Now = FPlatformTime::Seconds();
	TArray<uint64> Expired;
	for (const auto& Pair : Requests) if (Now >= Pair.Value.Deadline) Expired.Add(Pair.Key);
	for (uint64 Ticket : Expired)
	{
		const auto* Identity = Requests.Find(Ticket);
		const FHttpRequestPtr Http = Identity ? Identity->Http : FHttpRequestPtr();
		FinishRequest(Ticket, {}, TEXT("Usage request timed out. Refresh to try again."));
		if (Http) Http->CancelRequest();
	}
	if (!bInitialized) return false;
	// ── Agent usage polling ──
	if (!ActiveAgentName.IsEmpty() && IsAgentSupported(ActiveAgentName) && Requests.IsEmpty())
	{
		const FAgentRateLimitData& Data = GetCachedUsage(ActiveAgentName);
		double Interval = Data.ErrorMessage.IsEmpty() ? PollIntervalSeconds : RetryIntervalSeconds;

		if ((Now - LastFetchTimeSeconds) >= Interval)
		{
			RequestUsageUpdate(ActiveAgentName);
		}
	}
	// Every watched agent polls on its own clock. Collect first: a fetch
	// broadcasts, and a listener may watch or unwatch while it runs.
	TArray<FString> Due;
	for (const TPair<FString, FWatch>& Pair : Watched)
	{
		bool bInFlight = false;
		for (const TPair<uint64, FRequestIdentity>& Request : Requests) bInFlight |= Request.Value.AgentName == Pair.Key;
		const double Interval = GetCachedUsage(Pair.Key).ErrorMessage.IsEmpty() ? PollIntervalSeconds : RetryIntervalSeconds;
		if (!bInFlight && (Now - Pair.Value.LastFetchSeconds) >= Interval) Due.Add(Pair.Key);
	}
	for (const FString& Agent : Due) if (Watched.Contains(Agent)) RequestUsage(Agent);

	return true;
}

// ============================================================================
// Credential results (only the existing game-thread ticker touches the monitor)
// ============================================================================

void FAgentUsageMonitor::DrainCredentials()
{
	check(IsInGameThread());
	if (!CredentialWorker) return;
	const auto Completed = CredentialWorker->TakeCompleted();
	for (const auto& Job : Completed) CredentialJobs.Remove(Job);
	TArray<uint64> Expired;
	for (const auto& Job : CredentialJobs)
	{
		if (Job->Control->IsStopped()) { Job->Control->Cancelled.store(true); Expired.Add(Job->Ticket); }
	}
	for (uint64 Ticket : Expired) FinishRequest(Ticket, {}, TEXT("Usage credential read timed out. Refresh to try again."));
	// All jobs remain retained until the worker has actually drained them, even
	// when their request already timed out. Reentrant shutdown can reject this batch.
	for (const auto& Job : Completed) CompleteCredentials(Job);
}

void FAgentUsageMonitor::CompleteCredentials(const TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>& Job)
{
	check(IsInGameThread());
	auto* Identity = Requests.Find(Job->Ticket);
	if (!bInitialized || !Identity || Identity->bClaude != Job->bClaude) return;
	if (Job->Control->IsStopped())
	{ FinishRequest(Job->Ticket, {}, TEXT("Usage credential read timed out. Refresh to try again.")); return; }
	const auto& Creds = Job->Result;
	if (!Creds.bIsValid) { FinishRequest(Job->Ticket, {}, Creds.ErrorMessage); return; }
	if (Identity->bClaude)
	{
		if (Creds.ExpiresAtEpochMs > 0 && FDateTime::UtcNow().ToUnixTimestamp() * 1000.0 >= Creds.ExpiresAtEpochMs)
		{ FinishRequest(Job->Ticket, {}, TEXT("Claude Code credentials expired. Sign in again in Claude Code, then refresh usage.")); return; }
		Identity->ClaudeTier = Creds.RateLimitTier;
		FetchClaudeUsage(Job->Ticket, Creds.AccessToken);
	}
	else FetchCodexUsage(Job->Ticket, Creds.AccessToken, Creds.AccountId);
}

// ============================================================================
// HTTP Fetching
// ============================================================================

void FAgentUsageMonitor::FetchClaudeUsage(uint64 Ticket, const FString& AccessToken)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(TEXT("https://api.anthropic.com/api/oauth/usage"));
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *AccessToken));
	Request->SetHeader(TEXT("anthropic-beta"), TEXT("oauth-2025-04-20"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("User-Agent"), TEXT("NeoStackAI"));
	if (AttachRequest(Ticket, Request) && !Request->ProcessRequest()) FinishRequest(Ticket, {}, TEXT("Usage request could not start."));
}

void FAgentUsageMonitor::FetchCodexUsage(uint64 Ticket, const FString& AccessToken, const FString& AccountId)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(TEXT("https://chatgpt.com/backend-api/wham/usage"));
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *AccessToken));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("User-Agent"), TEXT("codex-cli"));

	if (!AccountId.IsEmpty())
	{
		Request->SetHeader(TEXT("ChatGPT-Account-Id"), AccountId);
	}

	if (AttachRequest(Ticket, Request) && !Request->ProcessRequest()) FinishRequest(Ticket, {}, TEXT("Usage request could not start."));
}

void FAgentUsageMonitor::HandleResponse(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bSuccess, uint64 Ticket)
{
	check(IsInGameThread());
	const auto* Pending = Requests.Find(Ticket);
	if (!bInitialized || !Pending || Pending->Http != Request) return;
	const FRequestIdentity Identity = *Pending;
	const TCHAR* Provider = Identity.bClaude ? TEXT("Anthropic") : TEXT("OpenAI");
	FString Error;
	if (!bSuccess || !Response) Error = FString::Printf(TEXT("Unable to reach %s API. Check your network connection."), Provider);
	else if (Response->GetResponseCode() == 401 || Response->GetResponseCode() == 403)
		Error = FString::Printf(TEXT("Usage authentication failed. Sign in again in %s, then refresh usage."), Identity.bClaude ? TEXT("Claude Code") : TEXT("Codex"));
	else if (Response->GetResponseCode() != 200) Error = FString::Printf(TEXT("%s API returned HTTP %d. Refresh to try again."), Provider, Response->GetResponseCode());
	else if (Response->GetContent().Num() > 128 * 1024) Error = TEXT("Usage response exceeded the 128 KiB parsing limit.");
	if (!Error.IsEmpty()) { FinishRequest(Ticket, {}, MoveTemp(Error)); return; }
	TSharedPtr<FJsonObject> Json;
	const FString Body = Response->GetContentAsString();
	// A byte limit alone does not bound recursive destruction of nested JSON.
	if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Body, 128 * 1024))
	{ FinishRequest(Ticket, {}, TEXT("Usage response exceeded the supported JSON structure. Refresh to try again.")); return; }
	const auto Reader = TJsonReaderFactory<>::Create(Body);
	if (!FJsonSerializer::Deserialize(Reader, Json) || !Json)
	{ FinishRequest(Ticket, {}, FString::Printf(TEXT("Invalid response from %s API."), Provider)); return; }
	FinishRequest(Ticket, Identity.bClaude ? ParseClaudeUsageResponse(Json, Identity) : ParseCodexUsageResponse(Json, Identity), {});
}

// ============================================================================
// Response Parsing
// ============================================================================
namespace
{
bool ReadUsageNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double& Value)
{
	const auto* Field = Object->Values.Find(Key);
	return Field && Field->IsValid() && (*Field)->Type == EJson::Number && (*Field)->TryGetNumber(Value);
}
}

FAgentRateLimitData FAgentUsageMonitor::ParseClaudeUsageResponse(const TSharedPtr<FJsonObject>& Json, const FRequestIdentity& Identity) const
{
	FAgentRateLimitData Data;
	Data.bHasData = true;
	// Mirror whichever variant the caller used ("Claude Agent" or "Claude Code").
	Data.AgentName = Identity.AgentName;
	Data.LastUpdated = FDateTime::UtcNow();

	// Helper: parse a usage window object (utilization + resets_at)
	auto ParseWindow = [](const TSharedPtr<FJsonObject>& WindowObj, int32 DurationMinutes) -> FAgentRateLimitWindow
	{
		FAgentRateLimitWindow Window;
		Window.WindowDurationMinutes = DurationMinutes;

		double Utilization = 0.0;
		if (ReadUsageNumber(WindowObj, TEXT("utilization"), Utilization) && FMath::IsFinite(Utilization) && Utilization >= 0 && Utilization <= 100)
		{
			Window.bHasUsedPercent = true; Window.UsedPercent = Utilization; // Already 0-100 percentage
		}

		FString ResetsAtStr;
		if (WindowObj->TryGetStringField(TEXT("resets_at"), ResetsAtStr) && !ResetsAtStr.IsEmpty() && ResetsAtStr.Len() <= 64)
		{
			FDateTime ParsedTime;
			if (FDateTime::ParseIso8601(*ResetsAtStr, ParsedTime))
			{
				Window.ResetsAt = ParsedTime;
			}
		}

		return Window;
	};

	// Parse five_hour (session) window
	const TSharedPtr<FJsonObject>* FiveHourObj = nullptr;
	if (Json->TryGetObjectField(TEXT("five_hour"), FiveHourObj) && FiveHourObj && (*FiveHourObj).IsValid())
	{
		Data.Primary = ParseWindow(*FiveHourObj, 300);
	}

	// Parse seven_day (all models weekly) window
	const TSharedPtr<FJsonObject>* SevenDayObj = nullptr;
	if (Json->TryGetObjectField(TEXT("seven_day"), SevenDayObj) && SevenDayObj && (*SevenDayObj).IsValid())
	{
		Data.Secondary = ParseWindow(*SevenDayObj, 10080);
	}

	// Parse model-specific weekly windows (Sonnet preferred over Opus)
	const TSharedPtr<FJsonObject>* SonnetObj = nullptr;
	const TSharedPtr<FJsonObject>* OpusObj = nullptr;
	if (Json->TryGetObjectField(TEXT("seven_day_sonnet"), SonnetObj) && SonnetObj && (*SonnetObj).IsValid())
	{
		Data.ModelSpecific = ParseWindow(*SonnetObj, 10080);
		Data.ModelSpecificLabel = TEXT("Sonnet");
	}
	else if (Json->TryGetObjectField(TEXT("seven_day_opus"), OpusObj) && OpusObj && (*OpusObj).IsValid())
	{
		Data.ModelSpecific = ParseWindow(*OpusObj, 10080);
		Data.ModelSpecificLabel = TEXT("Opus");
	}

	// Claude's generic `limits` list is the complete, current report: it carries
	// every meter, including scoped weekly limits (one model, e.g. "Fable only")
	// that have no named field above. Prefer it when it parses.
	const TArray<TSharedPtr<FJsonValue>>* Limits = nullptr;
	if (Json->TryGetArrayField(TEXT("limits"), Limits) && Limits && Limits->Num() <= 32)
	{
		TArray<FAgentScopedRateLimit> Scoped;
		bool bAny = false;
		for (const TSharedPtr<FJsonValue>& Entry : *Limits)
		{
			const TSharedPtr<FJsonObject>* Limit = nullptr;
			if (!Entry || !Entry->TryGetObject(Limit) || !Limit || !Limit->IsValid()) continue;
			FString Kind, Group;
			(*Limit)->TryGetStringField(TEXT("kind"), Kind);
			(*Limit)->TryGetStringField(TEXT("group"), Group);
			FAgentRateLimitWindow Window;
			Window.WindowDurationMinutes = Group == TEXT("session") || Kind == TEXT("session") ? 300 : 10080;
			double Percent = 0.0;
			if (ReadUsageNumber(*Limit, TEXT("percent"), Percent) && FMath::IsFinite(Percent) && Percent >= 0 && Percent <= 100)
			{
				Window.bHasUsedPercent = true; Window.UsedPercent = Percent;
			}
			FString ResetsAt; FDateTime Parsed;
			if ((*Limit)->TryGetStringField(TEXT("resets_at"), ResetsAt) && ResetsAt.Len() <= 64 && FDateTime::ParseIso8601(*ResetsAt, Parsed))
			{
				Window.ResetsAt = Parsed;
			}
			if (!Window.bHasUsedPercent) continue;
			bAny = true;
			if (Kind == TEXT("session")) Data.Primary = Window;
			else if (Kind == TEXT("weekly_all")) Data.Secondary = Window;
			else if (Kind == TEXT("weekly_scoped"))
			{
				FAgentScopedRateLimit Row;
				Row.Window = Window;
				const TSharedPtr<FJsonObject>* Scope = nullptr;
				if ((*Limit)->TryGetObjectField(TEXT("scope"), Scope) && Scope && Scope->IsValid())
				{
					const TSharedPtr<FJsonObject>* Model = nullptr;
					const TSharedPtr<FJsonObject>* Surface = nullptr;
					if ((*Scope)->TryGetObjectField(TEXT("model"), Model) && Model && Model->IsValid())
						(*Model)->TryGetStringField(TEXT("display_name"), Row.Label);
					if (Row.Label.IsEmpty() && (*Scope)->TryGetObjectField(TEXT("surface"), Surface) && Surface && Surface->IsValid())
						(*Surface)->TryGetStringField(TEXT("display_name"), Row.Label);
					if (Row.Label.IsEmpty()) (*Scope)->TryGetStringField(TEXT("surface"), Row.Label);
				}
				Row.Label = Row.Label.TrimStartAndEnd().Left(64);
				if (Row.Label.IsEmpty()) Row.Label = TEXT("Scoped");
				Scoped.Add(MoveTemp(Row));
			}
		}
		if (bAny)
		{
			// The named model fields describe the same meters; never show both.
			Data.ModelSpecific = FAgentRateLimitWindow();
			Data.ModelSpecificLabel.Reset();
			Data.Scoped = MoveTemp(Scoped);
		}
	}

	// Parse extra_usage (Claude Extra cost tracking)
	const TSharedPtr<FJsonObject>* ExtraObj = nullptr;
	if (Json->TryGetObjectField(TEXT("extra_usage"), ExtraObj) && ExtraObj && (*ExtraObj).IsValid())
	{
		bool bEnabled = false;
		if ((*ExtraObj)->TryGetBoolField(TEXT("is_enabled"), bEnabled))
		{
			Data.ExtraUsage.bIsEnabled = bEnabled;
		}

		// API returns amounts in cents (minor units) — convert to dollars
		double MonthlyLimit = 0.0;
		if ((*ExtraObj)->TryGetNumberField(TEXT("monthly_limit"), MonthlyLimit))
		{
			Data.ExtraUsage.LimitAmount = MonthlyLimit / 100.0;
		}

		double UsedCredits = 0.0;
		if ((*ExtraObj)->TryGetNumberField(TEXT("used_credits"), UsedCredits))
		{
			Data.ExtraUsage.UsedAmount = UsedCredits / 100.0;
		}

		FString Currency;
		if ((*ExtraObj)->TryGetStringField(TEXT("currency"), Currency) && !Currency.IsEmpty())
		{
			Data.ExtraUsage.CurrencyCode = Currency;
		}
	}

	// Infer plan type from cached rateLimitTier credential field
	Data.PlanType = InferPlanFromTier(Identity.ClaudeTier);

	return Data;
}

FString FAgentUsageMonitor::InferPlanFromTier(const FString& Tier)
{
	if (Tier.IsEmpty())
	{
		return TEXT("Pro");
	}

	FString Lower = Tier.ToLower();
	if (Lower.Contains(TEXT("max")))
	{
		return TEXT("Max");
	}
	if (Lower.Contains(TEXT("pro")))
	{
		return TEXT("Pro");
	}
	if (Lower.Contains(TEXT("team")))
	{
		return TEXT("Team");
	}
	if (Lower.Contains(TEXT("enterprise")))
	{
		return TEXT("Enterprise");
	}

	return TEXT("Pro");
}

FAgentRateLimitData FAgentUsageMonitor::ParseCodexUsageResponse(const TSharedPtr<FJsonObject>& Json, const FRequestIdentity& Identity) const
{
	FAgentRateLimitData Data;
	Data.bHasData = true;
	// Mirror whichever variant the caller used ("Codex CLI" or "Codex").
	Data.AgentName = Identity.AgentName;
	Data.LastUpdated = FDateTime::UtcNow();

	// Plan type
	FString PlanType;
	if (Json->TryGetStringField(TEXT("plan_type"), PlanType))
	{
		// Capitalize first letter for display
		if (!PlanType.IsEmpty())
		{
			Data.PlanType = PlanType.Left(1).ToUpper() + PlanType.Mid(1);
		}
	}

	// Parse rate_limit object
	const TSharedPtr<FJsonObject>* RateLimitObj = nullptr;
	if (Json->TryGetObjectField(TEXT("rate_limit"), RateLimitObj) && RateLimitObj && (*RateLimitObj).IsValid())
	{
		// Primary window
		const TSharedPtr<FJsonObject>* PrimaryObj = nullptr;
		if ((*RateLimitObj)->TryGetObjectField(TEXT("primary_window"), PrimaryObj) && PrimaryObj && (*PrimaryObj).IsValid())
		{
			double UsedPercent = 0.0;
			if (ReadUsageNumber(*PrimaryObj, TEXT("used_percent"), UsedPercent) && FMath::IsFinite(UsedPercent) && UsedPercent >= 0 && UsedPercent <= 100)
			{
				Data.Primary.bHasUsedPercent = true; Data.Primary.UsedPercent = UsedPercent;
			}

			double ResetAt = 0.0;
			if (ReadUsageNumber(*PrimaryObj, TEXT("reset_at"), ResetAt) && FMath::IsFinite(ResetAt) && ResetAt > 0.0 && ResetAt <= double(FDateTime::MaxValue().ToUnixTimestamp()))
			{
				Data.Primary.ResetsAt = FDateTime::FromUnixTimestamp(static_cast<int64>(ResetAt));
			}

			double WindowSeconds = 0.0;
			if (ReadUsageNumber(*PrimaryObj, TEXT("limit_window_seconds"), WindowSeconds) && FMath::IsFinite(WindowSeconds) && WindowSeconds >= 60.0 && WindowSeconds / 60.0 <= MAX_int32)
			{
				Data.Primary.WindowDurationMinutes = static_cast<int32>(WindowSeconds / 60.0);
			}
		}

		// Secondary window
		const TSharedPtr<FJsonObject>* SecondaryObj = nullptr;
		if ((*RateLimitObj)->TryGetObjectField(TEXT("secondary_window"), SecondaryObj) && SecondaryObj && (*SecondaryObj).IsValid())
		{
			double UsedPercent = 0.0;
			if (ReadUsageNumber(*SecondaryObj, TEXT("used_percent"), UsedPercent) && FMath::IsFinite(UsedPercent) && UsedPercent >= 0 && UsedPercent <= 100)
			{
				Data.Secondary.bHasUsedPercent = true; Data.Secondary.UsedPercent = UsedPercent;
			}

			double ResetAt = 0.0;
			if (ReadUsageNumber(*SecondaryObj, TEXT("reset_at"), ResetAt) && FMath::IsFinite(ResetAt) && ResetAt > 0.0 && ResetAt <= double(FDateTime::MaxValue().ToUnixTimestamp()))
			{
				Data.Secondary.ResetsAt = FDateTime::FromUnixTimestamp(static_cast<int64>(ResetAt));
			}

			double WindowSeconds = 0.0;
			if (ReadUsageNumber(*SecondaryObj, TEXT("limit_window_seconds"), WindowSeconds) && FMath::IsFinite(WindowSeconds) && WindowSeconds >= 60.0 && WindowSeconds / 60.0 <= MAX_int32)
			{
				Data.Secondary.WindowDurationMinutes = static_cast<int32>(WindowSeconds / 60.0);
			}
		}
	}

	return Data;
}
