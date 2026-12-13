// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/ClientReadiness.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include <atomic>

namespace NeoStackClientReadiness
{
namespace
{
FInput MakeInput(EClient Client = EClient::Codex, ESurface Surface = ESurface::Desktop)
{
	FInput Input;
	Input.Key.Client = Client; Input.Key.Surface = Surface; Input.Key.Environment = CurrentEnvironment();
	Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	FPaths::NormalizeDirectoryName(Input.Key.CanonicalProject);
	Input.Candidates.Add({Client, Surface, ECandidateSource::ExplicitPath, Input.Key.CanonicalProject / TEXT("fixture-client.exe")});
	return Input;
}
bool IndependentFactsUnknown(const FSnapshot& Snapshot)
{
	return Snapshot.Version.State == EVersionEvidence::Unknown && Snapshot.Version.Version.IsEmpty()
		&& Snapshot.Authentication == EAuthEvidence::Unknown
		&& Snapshot.Registration == ERegistrationEvidence::Unknown && Snapshot.Connection == EConnectionEvidence::Unknown;
}
struct FLookupGate
{
	FEventRef Started{EEventMode::ManualReset};
	FEventRef Release{EEventMode::ManualReset};
	std::atomic<bool> bOnGameThread{false}, bReturned{false};
	bool Lookup()
	{
		bOnGameThread.store(IsInGameThread()); Started->Trigger(); Release->Wait(5000);
		bReturned.store(true); return true;
	}
};
bool WaitOperation(FOperation& Operation, double Clock = 101.0)
{
	const double Deadline = FPlatformTime::Seconds() + 5.0;
	while (Operation.IsPending() && FPlatformTime::Seconds() < Deadline)
	{
		Operation.Poll(Clock); FPlatformProcess::Sleep(0.001f);
	}
	return !Operation.IsPending();
}
bool WaitJobs(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs)
{
	const double Deadline = FPlatformTime::Seconds() + 5.0;
	while (Jobs.GetOutstandingJobs() > 0 && FPlatformTime::Seconds() < Deadline) FPlatformProcess::Sleep(0.001f);
	return Jobs.GetOutstandingJobs() == 0;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientReadinessDiscoveryTest, "NeoStack.NativeChat.ClientReadiness.BoundedDiscovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientReadinessDiscoveryTest::RunTest(const FString&)
{
	auto NeverCancelled = [] { return false; };
	for (EClient Client : {EClient::Claude, EClient::Codex, EClient::Copilot, EClient::Antigravity})
	{
		for (ESurface Surface : {ESurface::Desktop, ESurface::CLI})
		{
			FInput Input = MakeInput(Client, Surface);
			FCandidate WrongSurface = Input.Candidates[0];
			WrongSurface.Surface = Surface == ESurface::Desktop ? ESurface::CLI : ESurface::Desktop;
			WrongSurface.ExecutablePath += TEXT(".other-surface"); Input.Candidates.Insert(WrongSurface, 0);
			FCandidate WrongClient = Input.Candidates[1];
			WrongClient.Client = Client == EClient::Claude ? EClient::Codex : EClient::Claude;
			WrongClient.ExecutablePath += TEXT(".other-client"); Input.Candidates.Insert(WrongClient, 0);
			int32 Calls = 0;
			const FString Expected = Input.Candidates.Last().ExecutablePath;
			const auto Result = DiscoverFiles(Input, NeverCancelled, [&Calls, Expected](const FString& Path)
			{ ++Calls; return Path == Expected; });
			TestEqual(TEXT("Only exact selected client and surface reaches filesystem"), Calls, 1);
			TestTrue(TEXT("All four clients support distinct desktop and CLI evidence"), Result.Status == EStatus::Complete
				&& Result.Installation.State == EFileEvidence::Found && Result.Installation.ExecutablePath == Expected);
			TestTrue(TEXT("File hit does not invent version, account, registration or connection"), IndependentFactsUnknown(Result));
		}
	}
	FInput Input = MakeInput();
	Input.Candidates[0].Surface = ESurface::CLI;
	int32 Calls = 0;
	auto Lookup = [&Calls](const FString&) { ++Calls; return false; };
	const auto Desktop = DiscoverFiles(Input, NeverCancelled, Lookup);
	TestTrue(TEXT("CLI-only candidates leave desktop installation unknown"), Desktop.Status == EStatus::NoCandidates
		&& Desktop.Reason == EReason::NoMatchingCandidates && Desktop.Installation.State == EFileEvidence::Unknown && Calls == 0);
	for (EEnvironment Environment : {EEnvironment::Unknown, EEnvironment::WSL, EEnvironment::Remote})
	{
		Input = MakeInput(); Input.Key.Environment = Environment;
		const auto Unsupported = DiscoverFiles(Input, NeverCancelled, Lookup);
		TestTrue(TEXT("Unsupported environment is not missing installation"), Unsupported.Status == EStatus::UnsupportedEnvironment
			&& Unsupported.Reason == EReason::EnvironmentNotLocal && Unsupported.Installation.State == EFileEvidence::Unknown && Calls == 0);
	}
	Input = MakeInput(); Input.Key.Environment = CurrentEnvironment() == EEnvironment::Windows ? EEnvironment::Mac : EEnvironment::Windows;
	TestTrue(TEXT("Native filesystem cannot inspect a different native OS"), DiscoverFiles(Input, NeverCancelled, Lookup).Status == EStatus::UnsupportedEnvironment && Calls == 0);
	Input = MakeInput();
	const FCandidate Candidate = Input.Candidates[0];
	Input.Candidates.Reset();
	for (int32 I = 0; I < MaxCandidates; ++I)
	{
		FCandidate Next = Candidate; Next.ExecutablePath += FString::FromInt(I); Input.Candidates.Add(MoveTemp(Next));
	}
	const auto AtLimit = DiscoverFiles(Input, NeverCancelled, Lookup);
	TestTrue(TEXT("Exact candidate cap completes a real bounded absence check"), AtLimit.Status == EStatus::Complete
		&& AtLimit.Installation.State == EFileEvidence::NotFound && AtLimit.Installation.CheckedCandidates == MaxCandidates && Calls == MaxCandidates);
	Input.Candidates.Add(Candidate); Calls = 0;
	const auto OverLimit = DiscoverFiles(Input, NeverCancelled, Lookup);
	TestTrue(TEXT("One over candidate cap fails before any lookup"), OverLimit.Status == EStatus::InvalidInput
		&& OverLimit.Reason == EReason::TooManyCandidates && Calls == 0);
	Input = MakeInput(); Input.Candidates[0].ExecutablePath = TEXT("relative/client.exe");
	TestTrue(TEXT("Relative paths refused before lookup"), DiscoverFiles(Input, NeverCancelled, Lookup).Reason == EReason::InvalidCandidate && Calls == 0);
	Input = MakeInput(); Input.Candidates[0].Source = ECandidateSource::CommandSearchPath;
	TestTrue(TEXT("Desktop cannot consume PATH provenance"), DiscoverFiles(Input, NeverCancelled, Lookup).Reason == EReason::InvalidCandidate && Calls == 0);
	Input = MakeInput();
	while (Input.Candidates[0].ExecutablePath.Len() < MaxPathCharacters) Input.Candidates[0].ExecutablePath += TEXT("x");
	TestTrue(TEXT("Exact path-size cap reaches lookup"), DiscoverFiles(Input, NeverCancelled, Lookup).Status == EStatus::Complete && Calls == 1);
	Input.Candidates[0].ExecutablePath += TEXT("x"); Calls = 0;
	TestTrue(TEXT("One over path-size cap refuses before lookup"), DiscoverFiles(Input, NeverCancelled, Lookup).Reason == EReason::InvalidCandidate && Calls == 0);
	Input = MakeInput();
	FCandidate Duplicate = Input.Candidates[0]; Input.Candidates.Add(MoveTemp(Duplicate));
	bool Cancelled = false;
	const auto CancelDuringLookup = DiscoverFiles(Input, [&Cancelled] { return Cancelled; }, [&Calls, &Cancelled](const FString&)
	{ ++Calls; Cancelled = true; return true; });
	TestTrue(TEXT("Cancellation during file lookup cannot publish the hit or continue scanning"), Calls == 1
		&& CancelDuringLookup.Status == EStatus::Cancelled && CancelDuringLookup.Installation.State == EFileEvidence::Unknown
		&& CancelDuringLookup.Installation.ExecutablePath.IsEmpty() && !CancelDuringLookup.ObservedAtUtc.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientReadinessFileEvidenceTest, "NeoStack.NativeChat.ClientReadiness.FileEvidence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientReadinessFileEvidenceTest::RunTest(const FString&)
{
	FInput Input = MakeInput();
	const FString Directory = Input.Key.CanonicalProject / TEXT("NativeChat/Tests");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = Directory / (FGuid::NewGuid().ToString() + TEXT(".txt"));
	if (!TestTrue(TEXT("Create inert owned fixture file, never executable"), FFileHelper::SaveStringToFile(TEXT("not an application"), *Path))) return false;
	Input.Candidates[0].ExecutablePath = Path;
	const auto Found = DiscoverFiles(Input, [] { return false; });
	TestTrue(TEXT("Production file lookup observes supplied file without running it"), Found.Status == EStatus::Complete
		&& Found.Installation.State == EFileEvidence::Found && Found.Installation.ExecutablePath == Path && Found.ObservedAtUtc.IsSet());
	TestTrue(TEXT("Inert file proves evidence is not verified installation or account readiness"), IndependentFactsUnknown(Found));
	TestTrue(TEXT("Remove owned fixture file"), IFileManager::Get().Delete(*Path));
	const auto Missing = DiscoverFiles(Input, [] { return false; });
	TestTrue(TEXT("Actual absent file has a completed observation, independent facts remain unknown"), Missing.Installation.State == EFileEvidence::NotFound
		&& Missing.ObservedAtUtc.IsSet() && Missing.Installation.ExecutablePath.IsEmpty() && IndependentFactsUnknown(Missing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientReadinessGenerationTest, "NeoStack.NativeChat.ClientReadiness.GenerationOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientReadinessGenerationTest::RunTest(const FString&)
{
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Two isolated bounded workers start"), Jobs.Start(2, 4))) return false;
	FOperation Operation;
	FInput Input = MakeInput(); Input.Key.CanonicalProject /= TEXT("project-a");
	Operation.SetInput(Input);
	const auto Old = MakeShared<FLookupGate, ESPMode::ThreadSafe>();
	Operation.Start(Jobs, 100.0, [Old](const FString&) { return Old->Lookup(); });
	if (!TestTrue(TEXT("Project A lookup reaches controlled worker gate"), Old->Started->Wait(5000)))
	{ Old->Release->Trigger(); Jobs.Shutdown(); return false; }
	const uint64 FirstGeneration = Operation.GetSnapshot().Generation;
	Input.Key.CanonicalProject = FPaths::GetPath(Input.Key.CanonicalProject) / TEXT("project-b");
	TestTrue(TEXT("Same client's different project invalidates old generation"), Operation.SetInput(Input));
	TestFalse(TEXT("Selection change does not wait for held filesystem lookup"), Old->bReturned.load());
	TestTrue(TEXT("Selection change clears previous evidence"), Operation.GetSnapshot().Installation.State == EFileEvidence::Unknown);
	TestTrue(TEXT("New project can check while old lookup is still held"), Operation.Start(Jobs, 100.0, [](const FString&) { return false; }));
	TestTrue(TEXT("Project B completes before A is released"), WaitOperation(Operation));
	TestTrue(TEXT("Newer missing result is admitted for project B"), Operation.GetSnapshot().Key == Input.Key
		&& Operation.GetSnapshot().Installation.State == EFileEvidence::NotFound && Operation.GetSnapshot().Generation > FirstGeneration);
	const uint64 CompletedGeneration = Operation.GetSnapshot().Generation;
	Old->Release->Trigger();
	TestTrue(TEXT("Old worker returns and retires"), WaitJobs(Jobs));
	TestFalse(TEXT("File lookup ran off game thread"), Old->bOnGameThread.load());
	TestFalse(TEXT("Late A cannot publish another result"), Operation.Poll(102.0));
	TestTrue(TEXT("Late found A preserves newer missing B"), Operation.GetSnapshot().Generation == CompletedGeneration
		&& Operation.GetSnapshot().Key == Input.Key && Operation.GetSnapshot().Installation.State == EFileEvidence::NotFound);
	TestFalse(TEXT("Exact unchanged input preserves completed check"), Operation.SetInput(Input));
	++Input.Key.ConfigurationRevision;
	TestTrue(TEXT("Configuration revision alone invalidates evidence"), Operation.SetInput(Input));
	TestTrue(TEXT("Revision change leaves version/account/connection unchecked"), Operation.GetSnapshot().Installation.State == EFileEvidence::Unknown
		&& IndependentFactsUnknown(Operation.GetSnapshot()));
	const auto Closing = MakeShared<FLookupGate, ESPMode::ThreadSafe>();
	Operation.Start(Jobs, 100.0, [Closing](const FString&) { return Closing->Lookup(); });
	const bool CloseStarted = Closing->Started->Wait(5000); TestTrue(TEXT("Close fixture reaches worker gate"), CloseStarted);
	Operation.Shutdown();
	TestFalse(TEXT("Close does not join running lookup"), Closing->bReturned.load());
	TestFalse(TEXT("Closed owner rejects new checks"), Operation.Start(Jobs, 100.0));
	Closing->Release->Trigger(); Jobs.Shutdown();
	TestFalse(TEXT("Close rejects late completion"), Operation.Poll(101.0));
	TestTrue(TEXT("Closed snapshot retains no successful evidence"), Operation.GetSnapshot().Status == EStatus::Cancelled
		&& Operation.GetSnapshot().Installation.State == EFileEvidence::Unknown && IndependentFactsUnknown(Operation.GetSnapshot()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientReadinessQueueDeadlineTest, "NeoStack.NativeChat.ClientReadiness.QueueAndDeadline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientReadinessQueueDeadlineTest::RunTest(const FString&)
{
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Single-slot isolated worker starts"), Jobs.Start(1, 1))) return false;
	FOperation Held, Rejected;
	const FInput Input = MakeInput(); Held.SetInput(Input); Rejected.SetInput(Input);
	const auto Gate = MakeShared<FLookupGate, ESPMode::ThreadSafe>();
	Held.Start(Jobs, 100.0, [Gate](const FString&) { return Gate->Lookup(); });
	if (!TestTrue(TEXT("First operation occupies the bounded slot"), Gate->Started->Wait(5000)))
	{ Gate->Release->Trigger(); Jobs.Shutdown(); return false; }
	const auto Calls = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(0);
	Rejected.Start(Jobs, 100.0, [Calls](const FString&) { Calls->fetch_add(1); return true; });
	TestTrue(TEXT("Full queue produces a consumable completion"), Rejected.Poll(101.0));
	TestTrue(TEXT("Queue rejection terminates pending state without synchronous fallback IO"), !Rejected.IsPending()
		&& Rejected.GetSnapshot().Status == EStatus::Unavailable && Calls->load() == 0 && IndependentFactsUnknown(Rejected.GetSnapshot()));
	TestTrue(TEXT("Exact deadline cancels held operation"), Held.Poll(100.0 + CheckTimeoutSeconds));
	TestFalse(TEXT("Deadline does not wait for filesystem call"), Gate->bReturned.load());
	TestTrue(TEXT("Timeout is explicit with no file/auth result"), Held.GetSnapshot().Status == EStatus::TimedOut
		&& Held.GetSnapshot().Reason == EReason::DeadlineExceeded && Held.GetSnapshot().Installation.State == EFileEvidence::Unknown);
	Gate->Release->Trigger(); Jobs.Shutdown();
	TestFalse(TEXT("Late completion cannot revive timed-out operation"), Held.Poll(116.0));
	Rejected.Start(Jobs, 100.0, [Calls](const FString&) { Calls->fetch_add(1); return true; });
	TestTrue(TEXT("Stopped queue is reported finitely"), Rejected.Poll(101.0)
		&& Rejected.GetSnapshot().Status == EStatus::Unavailable && Calls->load() == 0);
	FInput Invalid = Input; Invalid.Candidates.SetNum(MaxCandidates + 1);
	TestFalse(TEXT("Oversized input is refused"), Rejected.SetInput(Invalid));
	TestTrue(TEXT("Invalid input clears ownership and cannot start old request"), Rejected.GetSnapshot().Status == EStatus::InvalidInput
		&& Rejected.GetSnapshot().Reason == EReason::TooManyCandidates && !Rejected.Start(Jobs, 100.0));
	return true;
}
}
#endif
