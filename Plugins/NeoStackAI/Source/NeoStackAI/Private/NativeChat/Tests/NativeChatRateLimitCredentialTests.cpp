// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentUsageMonitor.h"
#include "AgentUsageCredentials.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"

namespace
{
class FUsageWorkerCheck final : public IAutomationLatentCommand
{
public:
	explicit FUsageWorkerCheck(TFunction<bool()> InUpdate) : UpdateFunction(MoveTemp(InUpdate)) {}
	virtual bool Update() override { return UpdateFunction(); }
private:
	TFunction<bool()> UpdateFunction;
};
struct FUsageWorkerGate
{
	std::atomic<bool> Started{false}, OnGameThread{false}, SawCancellation{false};
	int32 Stage = 0;
	double Deadline = FPlatformTime::Seconds() + 5;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRateLimitCredentialWorkerTest, "NeoStack.NativeChat.Usage.RateLimitCredentialWorker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRateLimitCredentialWorkerTest::RunTest(const FString&)
{
	// No user paths, credentials, HTTP dispatch, Keychain or provider calls.
	FAgentUsageMonitor Reentrant; Reentrant.bInitialized = true;
	Reentrant.OnUsageDataUpdated.AddLambda([&](const FString&, const FAgentRateLimitData&) { Reentrant.Shutdown(); });
	TestFalse(TEXT("Loading observer shutdown rejects before launching a worker"), Reentrant.RequestUsageOnce(TEXT("Claude Agent")));
	TestFalse(TEXT("Reentrant shutdown launched no credential worker"), bool(Reentrant.CredentialWorker));
	const TSharedRef<FAgentUsageMonitor> Monitor = MakeShareable(new FAgentUsageMonitor(), [](FAgentUsageMonitor* Value) { Value->Shutdown(); delete Value; });
	Monitor->bInitialized = true;
	const auto Gate = MakeShared<FUsageWorkerGate>();
	Monitor->CredentialWorker = MakeUnique<FAgentUsageCredentialWorker>([Gate](bool, const FAgentUsageCredentialControl& Control)
	{
		Gate->OnGameThread.store(IsInGameThread()); Gate->Started.store(true);
		while (!Control.IsStopped()) FPlatformProcess::Sleep(0.005f);
		Gate->SawCancellation.store(Control.Cancelled.load());
		// The worker must suppress even a result prepared at the cancellation edge.
		FAgentUsageCredentialResult Result; Result.bIsValid = true; Result.AccessToken = TEXT("synthetic-never-dispatched"); return Result;
	});
	for (const TCHAR* Name : {TEXT("Claude Agent"), TEXT("Claude Code"), TEXT("Codex CLI"), TEXT("Codex")})
		TestTrue(TEXT("Refresh returns while its owned reader remains held"), Monitor->RequestUsageOnce(Name));
	TestEqual(TEXT("Four admitted identities retain four worker slots"), Monitor->CredentialJobs.Num(), 4);
	TestTrue(TEXT("Explicit refresh does not enable periodic polling"), Monitor->ActiveAgentName.IsEmpty());
	ADD_LATENT_AUTOMATION_COMMAND(FUsageWorkerCheck([this, Monitor, Gate]()
	{
		if (FPlatformTime::Seconds() >= Gate->Deadline)
		{ AddError(TEXT("Synthetic usage credential worker exceeded its finite fixture deadline.")); Monitor->Shutdown(); return true; }
		if (Gate->Stage == 0)
		{
			if (!Gate->Started.load()) return false;
			TestFalse(TEXT("Credential reader never executes on the game thread"), Gate->OnGameThread.load());
			TestTrue(TEXT("Automation advances while credential work is held"), Monitor->GetCachedUsage(TEXT("Claude Agent")).bIsLoading);
			TArray<uint64> Tickets; Monitor->Requests.GetKeys(Tickets);
			for (uint64 Ticket : Tickets) Monitor->FinishRequest(Ticket, {}, TEXT("Synthetic request retired."));
			TestEqual(TEXT("Retired requests cannot release undrained worker capacity"), Monitor->CredentialJobs.Num(), 4);
			TestFalse(TEXT("A fifth refresh cannot replace undrained cancelled work"), Monitor->RequestUsageOnce(TEXT("Claude Agent")));
			Gate->Stage = 1; return false;
		}
		if (Gate->Stage == 1)
		{
			Monitor->Tick(0);
			if (!Monitor->CredentialJobs.IsEmpty()) return false;
			TestTrue(TEXT("Active reader observes cancellation"), Gate->SawCancellation.load());
			TestTrue(TEXT("Late credential completion preserves retired identity outcome"), Monitor->Requests.IsEmpty()
				&& Monitor->GetCachedUsage(TEXT("Claude Agent")).ErrorMessage == TEXT("Synthetic request retired."));
			Gate->Started.store(false); Gate->SawCancellation.store(false);
			TestTrue(TEXT("Draining makes one new refresh admissible"), Monitor->RequestUsageOnce(TEXT("Claude Agent")));
			Gate->Stage = 2; return false;
		}
		if (!Gate->Started.load()) return false;
		Monitor->Shutdown();
		TestTrue(TEXT("Shutdown cancels and joins the active worker"), Gate->SawCancellation.load() && !Monitor->CredentialWorker);
		TestTrue(TEXT("Shutdown drops queued results and all request state"), Monitor->CredentialJobs.IsEmpty() && Monitor->Requests.IsEmpty()
			&& !Monitor->GetCachedUsage(TEXT("Claude Agent")).bHasData);
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRateLimitCredentialBoundsTest, "NeoStack.NativeChat.Usage.RateLimitCredentialBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRateLimitCredentialBoundsTest::RunTest(const FString&)
{
	const FString Base = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NativeChat"), TEXT("UsageCredentialFixture_")) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Small = Base + TEXT(".json"), Large = Base + TEXT("-large.json");
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Base), true);
	const FString Json = TEXT("{\"tokens\":{\"access_token\":\"synthetic-token\",\"account_id\":\"synthetic-account\"}}");
	TArray<uint8> Oversized; Oversized.SetNumZeroed(FAgentUsageCredentialWorker::MaxCredentialBytes + 1);
	if (!TestTrue(TEXT("Synthetic credential fixture created"), FFileHelper::SaveStringToFile(Json, *Small, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		|| !TestTrue(TEXT("Oversize fixture created"), FFileHelper::SaveArrayToFile(Oversized, *Large)))
	{ IFileManager::Get().Delete(*Small); IFileManager::Get().Delete(*Large); return false; }
	const auto Worker = MakeShared<FAgentUsageCredentialWorker>([Small, Large](bool, const FAgentUsageCredentialControl& Control)
	{
		FAgentUsageCredentialResult Result;
		FString Read, Error;
		if (!FAgentUsageCredentialWorker::ReadFile(Small, Control, Read, Error)) { Result.ErrorMessage = TEXT("Small file read failed."); return Result; }
		Result = FAgentUsageCredentialWorker::Parse(false, Read);
		if (!Result.bIsValid || Result.AccessToken != TEXT("synthetic-token") || Result.AccountId != TEXT("synthetic-account"))
		{ Result.bIsValid = false; Result.ErrorMessage = TEXT("Token/account parsing changed."); return Result; }
		if (FAgentUsageCredentialWorker::ReadFile(Large, Control, Read, Error) || !Read.IsEmpty() || !Error.Contains(TEXT("256 KiB")))
		{ Result.bIsValid = false; Result.ErrorMessage = TEXT("Oversize file was not refused before decoding."); return Result; }
		FAgentUsageCredentialControl Cancelled; Cancelled.Deadline = FPlatformTime::Seconds() + 10; Cancelled.Cancelled.store(true);
		if (FAgentUsageCredentialWorker::ReadFile(Small, Cancelled, Read, Error) || !Error.Contains(TEXT("cancelled")))
		{ Result.bIsValid = false; Result.ErrorMessage = TEXT("Cancelled read was admitted."); }
		return Result;
	});
	const auto Job = MakeShared<FAgentUsageCredentialJob, ESPMode::ThreadSafe>(); Job->Ticket = 1;
	Job->Control->Deadline = FPlatformTime::Seconds() + 5;
	TestTrue(TEXT("Synthetic bounded file reader queues"), Worker->Enqueue(Job));
	ADD_LATENT_AUTOMATION_COMMAND(FUsageWorkerCheck([this, Worker, Job, Small, Large]()
	{
		const auto Completed = Worker->TakeCompleted();
		if (Completed.IsEmpty() && !Job->Control->IsStopped()) return false;
		Worker->Shutdown();
		TestTrue(TEXT("Bounded read, parsing and cancellation complete off-thread"), Completed.Num() == 1 && Job->Result.bIsValid && Job->Result.ErrorMessage.IsEmpty());
		if (!Job->Result.ErrorMessage.IsEmpty()) AddError(Job->Result.ErrorMessage);
		IFileManager::Get().Delete(*Small); IFileManager::Get().Delete(*Large); return true;
	}));
	const auto ApiKey = FAgentUsageCredentialWorker::Parse(false, TEXT("{\"OPENAI_API_KEY\":\"synthetic-key\",\"tokens\":{\"access_token\":\"other\"}}"));
	TestTrue(TEXT("Existing direct-key priority remains intact"), ApiKey.bIsValid && ApiKey.AccessToken == TEXT("synthetic-key"));
	const auto Claude = FAgentUsageCredentialWorker::Parse(true, TEXT("{\"claudeAiOauth\":{\"accessToken\":\"synthetic-claude\",\"expiresAt\":1234,\"rateLimitTier\":\"max\"}}"));
	TestTrue(TEXT("Existing Claude OAuth, expiry and tier parsing remains intact"), Claude.bIsValid && Claude.ExpiresAtEpochMs == 1234 && Claude.RateLimitTier == TEXT("max"));
	TestFalse(TEXT("Corrupt synthetic credentials remain unavailable"), FAgentUsageCredentialWorker::Parse(false, TEXT("{" )).bIsValid);
	const FString Deep = TEXT("{\"unused\":") + FString::ChrN(33, TEXT('[')) + TEXT("0") + FString::ChrN(33, TEXT(']')) + TEXT(",\"OPENAI_API_KEY\":\"synthetic\"}");
	TestFalse(TEXT("Credential nesting is bounded before JSON ownership is built"), FAgentUsageCredentialWorker::Parse(false, Deep).bIsValid);
	TestTrue(TEXT("JSON delimiter characters inside token strings do not count as nesting"), FAgentUsageCredentialWorker::Parse(false,
		TEXT("{\"OPENAI_API_KEY\":\"synthetic[{\\\"}]\"}")).bIsValid);
	return true;
}
#endif
