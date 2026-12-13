// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/ClientCandidateDiscovery.h"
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
FLocalDiscoveryInputs FixtureInputs(ESurface Surface = ESurface::Desktop)
{
	FLocalDiscoveryInputs Input;
	Input.Key.Client = EClient::Codex; Input.Key.Surface = Surface; Input.Key.Environment = CurrentEnvironment();
	Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	FPaths::NormalizeDirectoryName(Input.Key.CanonicalProject);
	return Input;
}
bool UnknownAccount(const FSnapshot& Snapshot)
{
	return Snapshot.Authentication == EAuthEvidence::Unknown && Snapshot.Registration == ERegistrationEvidence::Unknown
		&& Snapshot.Connection == EConnectionEvidence::Unknown;
}
class FDiscoveryFixtureIO final : public IClientDiscoveryIO
{
public:
	FRegisteredDesktopCandidates Registered;
	TFunction<FExecutableInspection(const FString&)> Inspect;
	std::atomic<int32> RegistrationCalls{0}, FileCalls{0};
	std::atomic<bool> OnGameThread{false};
	virtual FRegisteredDesktopCandidates FindRegisteredDesktop(EClient, TFunctionRef<bool()>) override
	{ RegistrationCalls.fetch_add(1); OnGameThread.store(IsInGameThread()); return Registered; }
	virtual FExecutableInspection InspectExecutable(const FString& Path, TFunctionRef<bool()>) override
	{ FileCalls.fetch_add(1); OnGameThread.store(IsInGameThread()); return Inspect ? Inspect(Path) : FExecutableInspection{}; }
};
FExecutableInspection Native(bool Gui = true)
{
	FExecutableInspection File; File.bExists = true; File.bNativeExecutable = true; File.bGraphicalExecutable = Gui;
	File.FileVersion = TEXT("1.2.3.4"); return File;
}
bool WaitDiscovery(FOperation& Operation)
{
	const double End = FPlatformTime::Seconds() + 5.0;
	while (Operation.IsPending() && FPlatformTime::Seconds() < End) { Operation.Poll(101.0); FPlatformProcess::Sleep(0.001f); }
	return !Operation.IsPending();
}
struct FDiscoveryGate
{
	FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<bool> Returned{false};
	FExecutableInspection Wait()
	{ Started->Trigger(); Release->Wait(5000); Returned.store(true); return Native(); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientCandidatesTest, "NeoStack.NativeChat.ClientReadiness.AutomaticCandidates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientCandidatesTest::RunTest(const FString&)
{
#if PLATFORM_WINDOWS
	const auto IO = MakeShared<FDiscoveryFixtureIO, ESPMode::ThreadSafe>();
	FLocalDiscoveryInputs Input = FixtureInputs();
	Input.ExecutableSearchPath = Input.Key.CanonicalProject / TEXT("cli-only");
	IO->Inspect = [](const FString&) { return Native(false); };
	const auto NoDesktop = DiscoverLocalClient(Input, [] { return false; }, IO);
	TestTrue(TEXT("Desktop does not search CLI PATH"), NoDesktop.Status == EStatus::NoCandidates && IO->FileCalls.load() == 0);
	for (EClient Client : {EClient::Claude, EClient::Codex, EClient::Copilot, EClient::Antigravity})
	{
		Input.Key.Client = Client;
		IO->Registered.Candidates = {{Client, ESurface::Desktop, ECandidateSource::InstalledPackage,
			Input.Key.CanonicalProject / TEXT("registered/app.exe")}};
		IO->Inspect = [](const FString&) { return Native(); };
		const auto Desktop = DiscoverLocalClient(Input, [] { return false; }, IO);
		TestTrue(TEXT("Registered GUI evidence and observed version remain independent of account/connection"), Desktop.Status == EStatus::Complete
			&& Desktop.Installation.State == EFileEvidence::Found && Desktop.Installation.Source == ECandidateSource::InstalledPackage
			&& Desktop.Version.State == EVersionEvidence::Observed && Desktop.Version.Version == TEXT("1.2.3.4") && UnknownAccount(Desktop));
		Input.Key.Surface = ESurface::CLI;
		const int32 Before = IO->RegistrationCalls.load();
		const auto CLI = DiscoverLocalClient(Input, [] { return false; }, IO);
		TestTrue(TEXT("CLI uses its own fixed command name and never asks desktop registration"), CLI.Installation.State == EFileEvidence::Found
			&& CLI.Installation.Source == ECandidateSource::CommandSearchPath && IO->RegistrationCalls.load() == Before);
		const TCHAR* Command = Client == EClient::Claude ? TEXT("claude.exe") : Client == EClient::Codex ? TEXT("codex.exe")
			: Client == EClient::Copilot ? TEXT("copilot.exe") : TEXT("agy.exe");
		TestTrue(TEXT("Exact selected CLI basename"), CLI.Installation.ExecutablePath.EndsWith(Command));
		Input.Key.Surface = ESurface::Desktop;
	}
	Input = FixtureInputs(ESurface::CLI); IO->Inspect = {}; IO->FileCalls.store(0);
	for (int32 I = 0; I < 80; ++I) Input.ExecutableSearchPath += Input.Key.CanonicalProject / FString::FromInt(I) + TEXT(";");
	const auto Capped = DiscoverLocalClient(Input, [] { return false; }, IO);
	TestTrue(TEXT("Oversubscribed PATH performs at most 48 exact checks and cannot claim complete absence"), IO->FileCalls.load() == MaxCandidates
		&& Capped.Status == EStatus::Unavailable && Capped.Reason == EReason::DiscoveryIncomplete && Capped.Installation.State == EFileEvidence::Unknown);
	Input.ExecutableSearchPath = Input.Key.CanonicalProject + TEXT(";") + Input.Key.CanonicalProject;
	IO->FileCalls.store(0);
	const auto Duplicate = DiscoverLocalClient(Input, [] { return false; }, IO);
	TestTrue(TEXT("Duplicate PATH roots do not repeat IO"), IO->FileCalls.load() == 2 && Duplicate.Status == EStatus::Complete);
	Input.ExecutableSearchPath = FString::ChrN(MaxCapturedPathCharacters + 1, TEXT('x')); IO->FileCalls.store(0);
	TestTrue(TEXT("Oversized capture refused before any lookup"), DiscoverLocalClient(Input, [] { return false; }, IO).Status == EStatus::InvalidInput
		&& IO->FileCalls.load() == 0);
	Input = FixtureInputs(); IO->Registered = {}; IO->Registered.bSupported = false;
	TestTrue(TEXT("Unsupported automatic desktop remains explicitly unknown"), DiscoverLocalClient(Input, [] { return false; }, IO).Reason == EReason::AutomaticDiscoveryUnsupported);
	Input.Key.Environment = EEnvironment::WSL;
	TestTrue(TEXT("Unsupported environment is separate from unsupported app discovery"), DiscoverLocalClient(Input, [] { return false; }, IO).Reason == EReason::EnvironmentNotLocal);
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientExplicitCandidateTest, "NeoStack.NativeChat.ClientReadiness.ExplicitExecutable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientExplicitCandidateTest::RunTest(const FString&)
{
#if PLATFORM_WINDOWS
	FLocalDiscoveryInputs Input = FixtureInputs();
	Input.ExplicitExecutablePath = Input.Key.CanonicalProject / TEXT("manual.exe"); Input.bCaptureTruncated = true;
	const auto IO = MakeShared<FDiscoveryFixtureIO, ESPMode::ThreadSafe>();
	auto Missing = DiscoverLocalClient(Input, [] { return false; }, IO);
	TestTrue(TEXT("Explicit missing file is one exact lookup without registry, even with truncated unused PATH"), Missing.Installation.State == EFileEvidence::NotFound
		&& IO->FileCalls.load() == 1 && IO->RegistrationCalls.load() == 0);
	IO->Inspect = [](const FString&) { FExecutableInspection File; File.bExists = true; return File; };
	const auto Plain = DiscoverLocalClient(Input, [] { return false; }, IO);
	TestTrue(TEXT("Existing non-executable is distinct from file absence"), Plain.Reason == EReason::CandidateNotExecutable
		&& Plain.Installation.State == EFileEvidence::Unknown && UnknownAccount(Plain));
	IO->Inspect = [](const FString&) { FExecutableInspection File; File.bInspectionFailed = true; return File; };
	TestTrue(TEXT("Access/read failure is unknown, never an absent application"), DiscoverLocalClient(Input, [] { return false; }, IO).Reason == EReason::DiscoveryIncomplete);
	IO->Inspect = [](const FString&) { return Native(false); };
	TestTrue(TEXT("Console CLI cannot prove chosen desktop app"), DiscoverLocalClient(Input, [] { return false; }, IO).Reason == EReason::CandidateNotExecutable);
	Input.Key.Surface = ESurface::CLI;
	TestTrue(TEXT("Same native console file is accepted as CLI file evidence"), DiscoverLocalClient(Input, [] { return false; }, IO).Installation.State == EFileEvidence::Found);
	bool Cancelled = false;
	IO->Inspect = [&Cancelled](const FString&) { Cancelled = true; return Native(); };
	const auto Cancel = DiscoverLocalClient(Input, [&Cancelled] { return Cancelled; }, IO);
	TestTrue(TEXT("Cancellation during exact inspection cannot publish evidence"), Cancel.Status == EStatus::Cancelled
		&& Cancel.Installation.State == EFileEvidence::Unknown && Cancel.Version.State == EVersionEvidence::Unknown && !Cancel.ObservedAtUtc.IsSet());
	// Exercise the real bounded inspector, using only inert test-owned files. No
	// application launch, registry, environment capture or personal configuration.
	const FString Directory = Input.Key.CanonicalProject / TEXT("ClientCandidates");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Base = Directory / FGuid::NewGuid().ToString();
	Input.ExplicitExecutablePath = Base + TEXT(".txt");
	if (!TestTrue(TEXT("Write owned inert file"), FFileHelper::SaveStringToFile(TEXT("not executable"), *Input.ExplicitExecutablePath))) return false;
	TestTrue(TEXT("Real file contents do not become executable evidence"), DiscoverLocalClient(Input, [] { return false; }).Reason == EReason::CandidateNotExecutable);
	IFileManager::Get().Delete(*Input.ExplicitExecutablePath);
	// Minimal inert PE header fixtures exercise the actual bounded header reader.
	// They are never loaded; evidence here is explicitly a file-format observation.
	Input.ExplicitExecutablePath = Base + TEXT(".exe");
	Input.Key.Surface = ESurface::Desktop;
	TArray<uint8> PE; PE.SetNumZeroed(64 + 94);
	PE[0] = 'M'; PE[1] = 'Z'; PE[60] = 64; PE[64] = 'P'; PE[65] = 'E';
	PE[64 + 20] = 70; PE[64 + 22] = 2; PE[64 + 24] = 0x0b; PE[64 + 25] = 2;
	PE[64 + 24 + 68] = 3;
	FFileHelper::SaveArrayToFile(PE, *Input.ExplicitExecutablePath);
	TestTrue(TEXT("Real console header remains invalid for desktop"), DiscoverLocalClient(Input, [] { return false; }).Reason == EReason::CandidateNotExecutable);
	Input.Key.Surface = ESurface::CLI;
	TestTrue(TEXT("Real console header is CLI file-format evidence"), DiscoverLocalClient(Input, [] { return false; }).Installation.State == EFileEvidence::Found);
	Input.Key.Surface = ESurface::Desktop; PE[64 + 24 + 68] = 2;
	FFileHelper::SaveArrayToFile(PE, *Input.ExplicitExecutablePath);
	const auto GUI = DiscoverLocalClient(Input, [] { return false; });
	TestTrue(TEXT("GUI header admitted without inventing version or account state"), GUI.Installation.State == EFileEvidence::Found
		&& GUI.Version.State == EVersionEvidence::Unknown && UnknownAccount(GUI));
	PE[62] = 2; FFileHelper::SaveArrayToFile(PE, *Input.ExplicitExecutablePath);
	TestTrue(TEXT("PE header offset beyond bounded read window is refused"), DiscoverLocalClient(Input, [] { return false; }).Reason == EReason::CandidateNotExecutable);
	IFileManager::Get().Delete(*Input.ExplicitExecutablePath);
	Input.ExplicitExecutablePath = Base + TEXT(".cmd");
	Input.Key.Surface = ESurface::CLI;
	FFileHelper::SaveStringToFile(TEXT("@ECHO off\r\nrem inert fixture; never executed\r\n"), *Input.ExplicitExecutablePath, FFileHelper::EEncodingOptions::ForceAnsi);
	const auto Script = DiscoverLocalClient(Input, [] { return false; });
	TestTrue(TEXT("Supported cmd launcher is file evidence, never invented version/account"), Script.Installation.State == EFileEvidence::Found
		&& Script.Version.State == EVersionEvidence::Unknown && UnknownAccount(Script));
	Input.Key.Surface = ESurface::Desktop;
	TestTrue(TEXT("Same real cmd launcher is refused as desktop"), DiscoverLocalClient(Input, [] { return false; }).Reason == EReason::CandidateNotExecutable);
	IFileManager::Get().Delete(*Input.ExplicitExecutablePath);
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientDiscoveryOwnershipTest, "NeoStack.NativeChat.ClientReadiness.CapturedDiscoveryOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientDiscoveryOwnershipTest::RunTest(const FString&)
{
#if PLATFORM_WINDOWS
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Isolated two-worker discovery queue"), Jobs.Start(2, 4))) return false;
	FOperation Operation;
	FLocalDiscoveryInputs Input = FixtureInputs(); Input.ExplicitExecutablePath = Input.Key.CanonicalProject / TEXT("app-a.exe");
	const auto IOA = MakeShared<FDiscoveryFixtureIO, ESPMode::ThreadSafe>();
	const auto Gate = MakeShared<FDiscoveryGate, ESPMode::ThreadSafe>(); IOA->Inspect = [Gate](const FString&) { return Gate->Wait(); };
	TestTrue(TEXT("A begins"), Operation.StartDiscovery(Jobs, 100.0, Input, IOA));
	if (!TestTrue(TEXT("A enters worker inspection"), Gate->Started->Wait(5000))) { Gate->Release->Trigger(); Jobs.Shutdown(); return false; }
	TestFalse(TEXT("Duplicate pending capture is not resubmitted"), Operation.StartDiscovery(Jobs, 100.0, Input, IOA));
	const uint64 A = Operation.GetSnapshot().Generation;
	Input.ExplicitExecutablePath = Input.Key.CanonicalProject / TEXT("app-b.exe");
	const auto IOB = MakeShared<FDiscoveryFixtureIO, ESPMode::ThreadSafe>();
	TestTrue(TEXT("Changed explicit path alone cancels A and starts B"), Operation.StartDiscovery(Jobs, 100.0, Input, IOB));
	TestFalse(TEXT("Capture switch does not wait for A"), Gate->Returned.load());
	TestTrue(TEXT("B completes without releasing A"), WaitDiscovery(Operation));
	TestTrue(TEXT("B result admitted under new generation"), Operation.GetSnapshot().Generation > A && Operation.GetSnapshot().Installation.State == EFileEvidence::NotFound);
	Gate->Release->Trigger(); Jobs.Shutdown();
	TestFalse(TEXT("Old completion does not overwrite B"), Operation.Poll(102.0));
	TestTrue(TEXT("Registration and file inspection ran off owner thread"), !IOA->OnGameThread.load() && !IOB->OnGameThread.load());
	Input.ExecutableSearchPath = Input.Key.CanonicalProject;
	const uint64 Previous = Operation.GetSnapshot().Generation;
	Operation.StartDiscovery(Jobs, 100.0, Input, IOB);
	TestTrue(TEXT("Changed captured PATH invalidates even an unchanged project and explicit path"), Operation.GetSnapshot().Generation > Previous);
	TestTrue(TEXT("Stopped queue produces finite discovery failure without inline IO"), Operation.Poll(101.0)
		&& Operation.GetSnapshot().Status == EStatus::Unavailable && IOB->FileCalls.load() == 1);
	FInput Manual; Manual.Key = Input.Key;
	TestTrue(TEXT("Switch to old injected-input mode invalidates automatic capture ownership"), Operation.SetInput(Manual));
	Operation.Shutdown();
	TestFalse(TEXT("Closed operation rejects discovery"), Operation.StartDiscovery(Jobs, 100.0, Input, IOB));
#endif
	return true;
}
}
#endif
