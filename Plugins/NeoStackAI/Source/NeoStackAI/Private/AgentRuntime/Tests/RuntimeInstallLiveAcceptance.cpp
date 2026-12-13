// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeBundle.h"
#include "AgentRuntime/RuntimeInstall.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <atomic>

// The one test that uses the production transport: real HTTP, the compiled-in
// signing key, real executables and the real bridge probe. It needs a gateway
// that serves a runtime signed by the production key for this platform, so it
// only runs when told where one is:
//
//   NEOSTACK_RUNTIME_E2E_GATEWAY   origin, e.g. http://127.0.0.1:8791
//   NEOSTACK_RUNTIME_E2E_VERSION   plugin version the manifest was signed for
//   NEOSTACK_RUNTIME_E2E_CHANNEL   optional, default stable
//
// docs/runtime-install.md describes serving a `--mode runtime-sign
// --skip-upload` dry run for this. Without the variables it reports that it
// was skipped and passes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeInstallLiveAcceptance, "NeoStack.Runtime.Bundle.LiveTransportAcceptance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeInstallLiveAcceptance::RunTest(const FString&)
{
	namespace Bundle = NeoStackRuntimeBundle;
	namespace Install = NeoStackRuntimeInstall;
	const FString Gateway = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_RUNTIME_E2E_GATEWAY"));
	const FString Version = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_RUNTIME_E2E_VERSION"));
	if (Gateway.IsEmpty() || Version.IsEmpty())
	{
		AddInfo(TEXT("Skipped: set NEOSTACK_RUNTIME_E2E_GATEWAY and NEOSTACK_RUNTIME_E2E_VERSION to run it."));
		return true;
	}
	const FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("RuntimeBundleFixtures"));
	const FString Scratch = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Install::FInput Input;
	Input.GatewayUrl = Gateway;
	const FString Channel = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_RUNTIME_E2E_CHANNEL"));
	if (!Channel.IsEmpty()) Input.Channel = Channel;
	Input.Location.Root = Scratch / TEXT("runtimes") / TEXT("neostack-plugin");
	Input.Location.Version = Version;
	Input.Location.Platform = Bundle::CurrentPlatform();

	std::atomic<int64> Done{ 0 }, Total{ 0 };
	const Install::FHost Host = Install::MakeDefaultHost();
	const Install::FResult Result = Install::Execute(Input, Host, []() { return false; }, [&](const Install::FProgress& Progress)
	{
		Done.store(Progress.BytesDone);
		Total.store(Progress.BytesTotal);
	});
	if (TestTrue(FString::Printf(TEXT("Live install succeeds (%s %s, status %d)"), Install::FailureCode(Result.Failure), *Result.Detail, Result.HttpStatus), Result.Succeeded()))
	{
		TestTrue(TEXT("Progress reached the signed total"), Total.load() == Result.Manifest.TotalBytes() && Done.load() == Total.load());
		const Bundle::FScan Scan = Bundle::ScanInstalled(Input.Location, []() { return false; });
		TestTrue(TEXT("The published directory verifies from disk"), FPaths::IsSamePath(Scan.Directory, Result.Directory) && Scan.Damaged.IsEmpty());
		AddInfo(FString::Printf(TEXT("Installed %s, %lld bytes, into %s"), *Result.Manifest.ShortId(), (long long)Result.Manifest.TotalBytes(), *Result.Directory));
	}

	// A version nobody published, against the same live gateway.
	Install::FInput Unpublished = Input;
	Unpublished.Location.Version = TEXT("0.0.1");
	const Install::FResult Missing = Install::Execute(Unpublished, Host, []() { return false; }, [](const Install::FProgress&) {});
	TestTrue(TEXT("An unpublished version is not_published over real HTTP"), Missing.Failure == Install::EFailure::NotPublished && Missing.HttpStatus == 404);

	// A cancel that arrives before the first byte.
	const Install::FResult Cancelled = Install::Execute(Input, Host, []() { return true; }, [](const Install::FProgress&) {});
	TestTrue(TEXT("A cancelled run reports cancelled"), Cancelled.Failure == Install::EFailure::Cancelled);

	if (FPaths::IsUnderDirectory(Scratch, Base) && FPaths::GetCleanFilename(Scratch).Len() == 32)
	{
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	}
	return true;
}
#endif
