// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/EngineVersionComparison.h"
#include "Misc/AutomationTest.h"
#include "Runtime/Launch/Resources/Version.h"
#include "AgentUsageMonitor.h"
#include "HttpModule.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "NativeChat/NativeChatRateLimits.h"
#include "Framework/Application/SlateApplication.h"
#include <limits>

namespace
{
class FUsageResponse final : public IHttpResponse
{
public:
	explicit FUsageResponse(FString InBody, int32 InCode = 200) : Body(MoveTemp(InBody)), Code(InCode)
	{ const FTCHARToUTF8 Utf8(*Body); Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()); }
#if UE_VERSION_OLDER_THAN(5, 6, 0)
	virtual FString GetURL() const override { return Empty; }
#else
	virtual const FString& GetURL() const override { return Empty; }
#endif
	virtual const FString& GetEffectiveURL() const override { return Empty; }
	virtual EHttpRequestStatus::Type GetStatus() const override { return EHttpRequestStatus::Succeeded; }
	virtual EHttpFailureReason GetFailureReason() const override { return EHttpFailureReason::None; }
	virtual FString GetURLParameter(const FString&) const override { return {}; }
	virtual FString GetHeader(const FString&) const override { return {}; }
	virtual TArray<FString> GetAllHeaders() const override { return {}; }
	virtual FString GetContentType() const override { return TEXT("application/json"); }
	virtual uint64 GetContentLength() const override { return Bytes.Num(); }
	virtual const TArray<uint8>& GetContent() const override { return Bytes; }
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
	virtual TArray<uint8> TakeContent() override { return MoveTemp(Bytes); }
#endif
	virtual int32 GetResponseCode() const override { return Code; }
	virtual FString GetContentAsString() const override { return Body; }
#if !UE_VERSION_OLDER_THAN(5, 6, 0)
	virtual FUtf8StringView GetContentAsUtf8StringView() const override
	{ return FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num()); }
#endif
	FString Body, Empty; TArray<uint8> Bytes; int32 Code;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRateLimitProducerTest, "NeoStack.NativeChat.Usage.RateLimitProducerOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRateLimitProducerTest::RunTest(const FString&)
{
	// Isolated monitor and inert engine requests. No Initialize, credentials,
	// request dispatch, auth, global cache mutation or provider calls.
	FAgentUsageMonitor Monitor; Monitor.bInitialized = true;
	int32 Events = 0;
	Monitor.OnUsageDataUpdated.AddLambda([&](const FString& Agent, const FAgentRateLimitData& Data)
	{ ++Events; TestEqual(TEXT("Every event retains its exact cache owner"), Agent, Data.AgentName); });
	auto Attach = [&](const FString& Agent, bool Claude)
	{
		const uint64 Ticket = Monitor.BeginRequest(Agent, Claude);
		const auto Http = FHttpModule::Get().CreateRequest();
		TestTrue(TEXT("Inert request attaches before any dispatch"), Ticket != 0 && Monitor.AttachRequest(Ticket, Http));
		return TPair<uint64, FHttpRequestRef>(Ticket, Http);
	};
	const auto Claude = Attach(TEXT("Claude Agent"), true);
	const auto Codex = Attach(TEXT("Codex CLI"), false);
	// Review of #183: meters in two chat panes share this monitor. Both requests are
	// already in flight, so watching coalesces and reads no credentials here.
	Monitor.WatchUsage(TEXT("Claude Agent")); Monitor.WatchUsage(TEXT("Claude Agent")); Monitor.WatchUsage(TEXT("Codex CLI"));
	Monitor.WatchUsage(TEXT("Local & BYOK"));
	TestTrue(TEXT("Two panes on different agents are both polled; an unsupported agent is not"), Monitor.Watched.Num() == 2
		&& Monitor.Watched.FindChecked(TEXT("Claude Agent")).Count == 2 && Monitor.Watched.FindChecked(TEXT("Codex CLI")).Count == 1);
	TestEqual(TEXT("Watching an agent with a fetch in flight starts no second request"), Monitor.Requests.Num(), 2);
	Monitor.UnwatchUsage(TEXT("Claude Agent"));
	TestTrue(TEXT("Closing one pane leaves the other pane's agent polled"), Monitor.Watched.Contains(TEXT("Claude Agent")) && Monitor.Watched.Contains(TEXT("Codex CLI")));
	Monitor.UnwatchUsage(TEXT("Claude Agent")); Monitor.UnwatchUsage(TEXT("Claude Agent")); Monitor.UnwatchUsage(TEXT("Never watched"));
	TestTrue(TEXT("The last watcher stops polling; extra releases are harmless"), !Monitor.Watched.Contains(TEXT("Claude Agent")) && Monitor.Watched.Num() == 1);
	Monitor.UnwatchUsage(TEXT("Codex CLI"));
	TestTrue(TEXT("No meter, no polling"), Monitor.Watched.IsEmpty());
	Monitor.ActiveAgentName = TEXT("Codex CLI");
	TestTrue(TEXT("Explicit duplicate coalesces without reading credentials"), Monitor.RequestUsageOnce(TEXT("Claude Agent")));
	TestEqual(TEXT("Explicit request never changes periodic polling selection"), Monitor.ActiveAgentName, FString(TEXT("Codex CLI")));
	const auto ClaudeJson = MakeShared<FUsageResponse>(TEXT("{\"five_hour\":{\"utilization\":73},\"seven_day\":{}}"));
	Claude.Value->OnProcessRequestComplete().ExecuteIfBound(Claude.Value, ClaudeJson, true);
	TestEqual(TEXT("Late Claude response stays under Claude after Codex selection"), Monitor.GetCachedUsage(TEXT("Claude Agent")).Primary.UsedPercent, 73.0);
	TestTrue(TEXT("Codex remains pending and contains no Claude window"), Monitor.GetCachedUsage(TEXT("Codex CLI")).bIsLoading && !Monitor.GetCachedUsage(TEXT("Codex CLI")).Primary.HasData());
	TestFalse(TEXT("Omitted Claude utilization does not invent zero"), Monitor.GetCachedUsage(TEXT("Claude Agent")).Secondary.HasData());
	const auto CodexJson = MakeShared<FUsageResponse>(TEXT("{\"rate_limit\":{\"primary_window\":{\"used_percent\":0,\"limit_window_seconds\":18000},\"secondary_window\":{\"limit_window_seconds\":604800}}}"));
	Codex.Value->OnProcessRequestComplete().ExecuteIfBound(Codex.Value, CodexJson, true);
	TestTrue(TEXT("Explicit Codex zero remains a reported value"), Monitor.GetCachedUsage(TEXT("Codex CLI")).Primary.HasData());
	TestEqual(TEXT("Reported Codex zero is preserved"), Monitor.GetCachedUsage(TEXT("Codex CLI")).Primary.UsedPercent, 0.0);
	TestFalse(TEXT("Duration alone does not manufacture Codex utilization"), Monitor.GetCachedUsage(TEXT("Codex CLI")).Secondary.HasData());
	TestEqual(TEXT("Both completions retire their own request"), Monitor.Requests.Num(), 0);
	TestFalse(TEXT("Successful response delegate is detached"), Claude.Value->OnProcessRequestComplete().IsBound());
	const auto NewClaude = Attach(TEXT("Claude Agent"), true);
	const int32 BeforeStale = Events;
	Monitor.HandleResponse(Claude.Value, ClaudeJson, true, Claude.Key);
	TestEqual(TEXT("Retired old response cannot complete a newer same-provider request"), Events, BeforeStale);
	TestTrue(TEXT("New request still pending after old callback"), Monitor.GetCachedUsage(TEXT("Claude Agent")).bIsLoading);
	NewClaude.Value->OnProcessRequestComplete().ExecuteIfBound(NewClaude.Value, MakeShared<FUsageResponse>(TEXT("{\"five_hour\":{\"utilization\":0}}")), true);
	TestTrue(TEXT("Explicit Claude zero is preserved separately from omitted field"), Monitor.GetCachedUsage(TEXT("Claude Agent")).Primary.HasData() && Monitor.GetCachedUsage(TEXT("Claude Agent")).Primary.UsedPercent == 0);
	const auto Failure = Attach(TEXT("Codex CLI"), false);
	Failure.Value->OnProcessRequestComplete().ExecuteIfBound(Failure.Value, MakeShared<FUsageResponse>(TEXT("{}"), 401), true);
	TestTrue(TEXT("Auth failure retains last known values and names its own provider"), Monitor.GetCachedUsage(TEXT("Codex CLI")).Primary.HasData() && Monitor.GetCachedUsage(TEXT("Codex CLI")).ErrorMessage.Contains(TEXT("codex")));
	FAgentUsageMonitor::FRequestIdentity Identity; Identity.AgentName = TEXT("Codex CLI");
	TSharedPtr<FJsonObject> Invalid;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"rate_limit\":{\"primary_window\":{\"used_percent\":101,\"reset_at\":1e99,\"limit_window_seconds\":1e99},\"secondary_window\":{\"used_percent\":-1}}}")), Invalid);
	const auto Bad = Monitor.ParseCodexUsageResponse(Invalid, Identity);
	TestFalse(TEXT("Out-of-range utilization is unavailable"), Bad.Primary.HasData() || Bad.Secondary.HasData());
	TestTrue(TEXT("Out-of-range reset/duration is unavailable without unsafe casts"), Bad.Primary.ResetsAt == FDateTime() && Bad.Primary.WindowDurationMinutes == 0);
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"rate_limit\":{\"primary_window\":{\"used_percent\":\"0\",\"limit_window_seconds\":\"18000\"}}}")), Invalid);
	const auto StringNumbers = Monitor.ParseCodexUsageResponse(Invalid, Identity);
	TestFalse(TEXT("Numeric strings are not admitted as typed percentage observations"), StringNumbers.Primary.HasData());
	TestEqual(TEXT("Numeric string duration is not admitted"), StringNumbers.Primary.WindowDurationMinutes, 0);
	const auto DeepResponse = Attach(TEXT("Codex CLI"), false);
	const FString DeepBody = TEXT("{\"unused\":") + FString::ChrN(32, TEXT('[')) + TEXT("0")
		+ FString::ChrN(32, TEXT(']')) + TEXT("}");
	DeepResponse.Value->OnProcessRequestComplete().ExecuteIfBound(DeepResponse.Value, MakeShared<FUsageResponse>(DeepBody), true);
	TestTrue(TEXT("Deep JSON is refused before DOM construction and retains the previous report"),
		Monitor.GetCachedUsage(TEXT("Codex CLI")).ErrorMessage.Contains(TEXT("JSON structure"))
		&& Monitor.GetCachedUsage(TEXT("Codex CLI")).Primary.HasData());
	const auto OversizedResponse = Attach(TEXT("Codex CLI"), false);
	OversizedResponse.Value->OnProcessRequestComplete().ExecuteIfBound(OversizedResponse.Value,
		MakeShared<FUsageResponse>(FString::ChrN(128 * 1024 + 1, TEXT(' '))), true);
	TestTrue(TEXT("Oversized response is refused before JSON decoding"),
		Monitor.GetCachedUsage(TEXT("Codex CLI")).ErrorMessage.Contains(TEXT("128 KiB")));
	FAgentUsageMonitor Aliased; Aliased.bInitialized = true; Aliased.ActiveAgentName = TEXT("Claude Agent");
	int32 AliasEvents = 0;
	Aliased.OnUsageDataUpdated.AddLambda([&](const FString& Agent, const FAgentRateLimitData& Data)
	{
		++AliasEvents; Aliased.ActiveAgentName = TEXT("Codex CLI"); Aliased.Shutdown();
		TestEqual(TEXT("Reentrant shutdown/switch cannot mutate the broadcast argument"), Agent, FString(TEXT("Claude Agent")));
		TestEqual(TEXT("Reentrant broadcast retains snapshot owner"), Agent, Data.AgentName);
	});
	Aliased.OnUsageDataUpdated.AddLambda([&](const FString& Agent, const FAgentRateLimitData& Data)
	{ ++AliasEvents; TestEqual(TEXT("Every listener receives one immutable owner"), Agent, Data.AgentName); });
	TestEqual(TEXT("Aliased loading observer can stop admission before credentials"), Aliased.BeginRequest(Aliased.ActiveAgentName, true), uint64(0));
	TestEqual(TEXT("Both multicast listeners see the immutable snapshot"), AliasEvents, 2);
	const auto Pending = Attach(TEXT("Claude Agent"), true);
	const auto SecondPending = Attach(TEXT("Claude Code"), true);
	Attach(TEXT("Codex CLI"), false);
	Attach(TEXT("Codex"), false);
	TestEqual(TEXT("Admission caps simultaneous requests at four"), Monitor.Requests.Num(), 4);
	TestEqual(TEXT("A fifth alias cannot grow the request set"), Monitor.BeginRequest(TEXT("CODEX"), false), uint64(0));
	Monitor.ActiveAgentName.Reset(); // The local timeout check must not enable polling.
	Monitor.Requests.FindChecked(SecondPending.Key).Deadline = FPlatformTime::Seconds() - 1;
	Monitor.Tick(0);
	TestTrue(TEXT("Finite deadline retires and reports its exact request"), !Monitor.Requests.Contains(SecondPending.Key)
		&& Monitor.GetCachedUsage(TEXT("Claude Code")).ErrorMessage.Contains(TEXT("timed out")));
	const auto SavedCompletion = Pending.Value->OnProcessRequestComplete();
	Monitor.Shutdown();
	const int32 BeforeShutdown = Events;
	SavedCompletion.ExecuteIfBound(Pending.Value, ClaudeJson, true);
	TestEqual(TEXT("Shutdown refuses copied late completion"), Events, BeforeShutdown);
	TestTrue(TEXT("Shutdown detaches HTTP and clears cache"), !Pending.Value->OnProcessRequestComplete().IsBound() && Monitor.Requests.IsEmpty() && !Monitor.GetCachedUsage(TEXT("Claude Agent")).bHasData);
	TestFalse(TEXT("Stopped explicit request cannot read credentials"), Monitor.RequestUsageOnce(TEXT("Claude Agent")));
	return true;
}

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRateLimitViewTest, "NeoStack.NativeChat.Usage.RateLimitValuesAndIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRateLimitViewTest::RunTest(const FString&)
{
	const FDateTime Now(2026, 9, 8, 12, 0, 0);
	FAgentRateLimitData Data; Data.AgentName = TEXT("Claude Agent"); Data.bHasData = true; Data.LastUpdated = Now;
	Data.Primary.WindowDurationMinutes = 300;
	TestTrue(TEXT("Missing scalar cannot become zero from a duration"), FormatNativeRateLimits(Data.AgentName, Data, Now).Windows.IsEmpty());
	Data.Primary.bHasUsedPercent = true; Data.Primary.UsedPercent = 0;
	auto View = FormatNativeRateLimits(Data.AgentName, Data, Now);
	TestTrue(TEXT("Explicit zero is displayed"), View.Windows.Num() == 1 && View.Windows[0].ToString().Contains(TEXT("0.0% used")));
	TestTrue(TEXT("Absent reset is explicit, never inferred from duration"), View.Windows[0].ToString().Contains(TEXT("Reset time not reported")));
	TestTrue(TEXT("Foreign provider snapshot is rejected"), FormatNativeRateLimits(TEXT("Codex CLI"), Data, Now).Windows.IsEmpty());
	Data.Primary.UsedPercent = std::numeric_limits<double>::infinity();
	TestTrue(TEXT("Non-finite percentages do not become meters"), FormatNativeRateLimits(Data.AgentName, Data, Now).Windows.IsEmpty());
	Data.Primary.UsedPercent = 65; Data.Primary.ResetsAt = Now - FTimespan::FromMinutes(1);
	View = FormatNativeRateLimits(Data.AgentName, Data, Now);
	TestTrue(TEXT("Passed reset never claims refreshed balance"), View.bStale && View.Windows[0].ToString().Contains(TEXT("passed; refresh")));
	Data.Primary.ResetsAt = Now + FTimespan::FromHours(2); Data.LastUpdated = Now - FTimespan::FromMinutes(4);
	TestTrue(TEXT("Aged snapshot is explicitly stale"), FormatNativeRateLimits(Data.AgentName, Data, Now).bStale);
	Data.ErrorMessage = TEXT("Authentication unavailable"); Data.bIsLoading = true;
	View = FormatNativeRateLimits(Data.AgentName, Data, Now);
	TestTrue(TEXT("Loading retains last report and prevents duplicate refresh"), View.Windows.Num() == 1 && !View.bCanRefresh && View.Status.ToString().Contains(TEXT("Previous report")));
	TestFalse(TEXT("Unsupported provider cannot refresh another provider's account"), FormatNativeRateLimits(TEXT("Local & BYOK"), Data, Now).bCanRefresh);
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	FOnAgentUsageDataUpdated Signal; bool Current = true; int32 Reads = 0, Refreshes = 0;
	Data.bIsLoading = false;
	FNativeRateLimitSource Source;
	Source.Read = [&](const FString& Agent) { ++Reads; TestEqual(TEXT("Cache read is exactly keyed"), Agent, FString(TEXT("Claude Agent"))); return Data; };
	Source.Refresh = [&](const FString&) { ++Refreshes; return true; }; Source.Changed = &Signal;
	const auto Widget = BuildNativeRateLimits(TEXT("Claude Agent"), [&] { return Current; }, Source);
	TestEqual(TEXT("Opening reads cache only"), Refreshes, 0);
	const int32 BeforeOther = Reads;
	Signal.Broadcast(TEXT("Codex CLI"), Data);
	TestEqual(TEXT("Other provider event does not alter or reread selected data"), Reads, BeforeOther);
	Data.AgentName = TEXT("Codex CLI"); Signal.Broadcast(TEXT("Claude Agent"), Data);
	TestTrue(TEXT("An inconsistent event/cache cannot display foreign windows"), NativeRateLimitViewForTest(Widget).Windows.IsEmpty());
	Current = false; Signal.Broadcast(TEXT("Claude Agent"), Data);
	TestFalse(TEXT("Invalid owner retires its event subscription"), Signal.IsBound());
	ShutdownNativeRateLimits(Widget);
	return true;
}
}
#endif
