// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/Tests/RuntimeBundleTestSupport.h"
#include "AgentRuntime/SidecarPaths.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if PLATFORM_MAC || PLATFORM_LINUX
#include <unistd.h>
#endif

namespace RuntimeInstallTestsPrivate
{
using namespace RuntimeBundleTestSupport;

const Install::ECheckpoint AllCheckpoints[] = {
	Install::ECheckpoint::ManifestVerified, Install::ECheckpoint::StagingCreated, Install::ECheckpoint::FileDownloaded,
	Install::ECheckpoint::FilesVerified, Install::ECheckpoint::BeforePublish, Install::ECheckpoint::AfterPublish,
};

/** A directory link the way each platform makes one without privileges. */
bool MakeDirectoryLink(const FString& Link, const FString& Target)
{
#if PLATFORM_WINDOWS
	int32 Code = -1;
	FString Out, Err;
	const FString Args = FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""), *Link.Replace(TEXT("/"), TEXT("\\")), *Target.Replace(TEXT("/"), TEXT("\\")));
	return FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *Args, &Code, &Out, &Err) && Code == 0;
#else
	return symlink(TCHAR_TO_UTF8(*Target), TCHAR_TO_UTF8(*Link)) == 0;
#endif
}
void RemoveDirectoryLink(const FString& Link)
{
#if PLATFORM_WINDOWS
	int32 Code = -1;
	FString Out, Err;
	FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *FString::Printf(TEXT("/c rmdir \"%s\""), *Link.Replace(TEXT("/"), TEXT("\\"))), &Code, &Out, &Err);
#else
	unlink(TCHAR_TO_UTF8(*Link));
#endif
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeInstallSuccessTest, "NeoStack.Runtime.Bundle.InstallPublishesAVerifiedDirectory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeInstallSuccessTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	for (const TCHAR* Platform : { TEXT("Win64"), TEXT("Mac"), TEXT("Linux") })
	{
		FFixture F(Platform);
		const Install::FResult Result = F.Run();
		if (!TestTrue(FString::Printf(TEXT("%s installs"), Platform), Result.Succeeded())) return false;

		const TArray<FString> Installed = F.InstalledDirectories();
		TestEqual(TEXT("Exactly one directory is published"), Installed.Num(), 1);
		TestTrue(TEXT("It is named for its manifest"), Installed.Num() == 1 && Installed[0].StartsWith(Result.Manifest.ShortId() + TEXT("-")) && Installed[0].Len() == 21);
		TestTrue(TEXT("The result names the published directory"), FPaths::IsSamePath(Result.Directory, F.Input.Location.PlatformDirectory() / Installed[0]));
		TestTrue(TEXT("Nothing is left in staging"), F.StagingDirectories().IsEmpty());
		for (const auto& File : F.Files)
		{
			TArray<uint8> OnDisk;
			TestTrue(TEXT("Every file lands byte for byte"), FFileHelper::LoadFileToArray(OnDisk, *(Result.Directory / File.Key)) && OnDisk == File.Value);
		}
		FString StoredToken;
		TestTrue(TEXT("The token is stored beside the files"), FFileHelper::LoadFileToString(StoredToken, *(Result.Directory / TEXT("manifest.token"))) && StoredToken == F.Token);
		TestTrue(TEXT("The directory is marked as used"), FPaths::FileExists(Result.Directory / TEXT("last-used")));

		const Bundle::FScan Scan = F.Scan();
		TestTrue(TEXT("A scan admits what the install published"), FPaths::IsSamePath(Scan.Directory, Result.Directory) && Scan.Damaged.IsEmpty());

		// What the gateway was asked for, in order.
		const TArray<FString> Names = Bundle::FileNames(Platform);
		if (TestEqual(TEXT("One manifest request and four file requests"), F.Requests.Num(), 5))
		{
			TestEqual(TEXT("The manifest route carries version, platform and channel"), F.Requests[0],
				FString::Printf(TEXT("https://gateway.invalid/plugin/runtime/4.1.0/%s?channel=stable"), Platform));
			for (int32 Index = 0; Index < 4; ++Index)
			{
				TestEqual(TEXT("Each file is requested by its compiled name, pinned to the verified manifest"), F.Requests[Index + 1],
					FString::Printf(TEXT("https://gateway.invalid/plugin/runtime/4.1.0/%s/%s?channel=stable&m=%s"), Platform, *Names[Index], *Result.Manifest.ShortId()));
			}
		}
		// A host the system blocks is as useless as a bridge it blocks, so both start.
		TestTrue(TEXT("Both executables are probed, in staging, before anything is published"),
			F.Probed.Num() == 2 && FPaths::IsUnderDirectory(F.Probed[0], F.Input.Location.StagingRoot())
			&& FPaths::GetCleanFilename(F.Probed[0]) == Names[0] && FPaths::GetCleanFilename(F.Probed[1]) == Names[1]);
		bool bMonotonic = F.ProgressDone.Num() > 0;
		for (int32 Index = 1; Index < F.ProgressDone.Num(); ++Index) bMonotonic &= F.ProgressDone[Index] >= F.ProgressDone[Index - 1];
		TestTrue(TEXT("Progress never goes backwards and ends at the signed total"),
			bMonotonic && F.ProgressTotal == Result.Manifest.TotalBytes() && F.ProgressDone.Last() == F.ProgressTotal);
	}
	{
		FFixture F;
		F.Input.Channel = TEXT("internal");
		F.Input.Location.Version = TEXT("4.1.0.7");
		F.Publish(MakeRuntimeFiles(TEXT("Win64")));
		TestTrue(TEXT("An internal build installs from its own channel"), F.Run().Succeeded() && F.Requests[0].EndsWith(TEXT("/plugin/runtime/4.1.0.7/Win64?channel=internal")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeInstallRefusalTest, "NeoStack.Runtime.Bundle.InstallRefusesWhatItCannotVerify",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeInstallRefusalTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	// Every refusal must leave the machine exactly as it found it.
	auto ExpectClean = [this](const FFixture& F, const TCHAR* What)
	{
		TestTrue(FString::Printf(TEXT("%s: nothing published"), What), F.InstalledDirectories().IsEmpty());
		TestTrue(FString::Printf(TEXT("%s: nothing left in staging"), What), F.StagingDirectories().IsEmpty());
		TestTrue(FString::Printf(TEXT("%s: a scan finds nothing"), What), F.Scan().Directory.IsEmpty());
	};
	{
		FFixture F;
		F.SetToken(F.Signer.Token(SpecFor(F.Signer, TEXT("Win64"), TEXT("4.1.0"), F.Files).Json(), /*bCorruptSignature*/ true));
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("A bad signature is a bad manifest"), Result.Failure == Install::EFailure::BadManifest && Result.Detail == TEXT("bad_signature"));
		TestEqual(TEXT("No file is requested under an unverified manifest"), F.Requests.Num(), 1);
		ExpectClean(F, TEXT("bad signature"));
	}
	{
		FFixture F;
		F.SetToken(F.Signer.Token(SpecFor(F.Signer, TEXT("Win64"), TEXT("4.0.9"), F.Files).Json()));
		TestTrue(TEXT("An older version's valid manifest is refused"), F.Run().Failure == Install::EFailure::WrongVersion);
		ExpectClean(F, TEXT("wrong version"));
	}
	{
		FFixture F;
		F.SetToken(F.Signer.Token(SpecFor(F.Signer, TEXT("Mac"), TEXT("4.1.0"), MakeRuntimeFiles(TEXT("Mac"))).Json()));
		TestTrue(TEXT("Another platform's valid manifest is refused"), F.Run().Failure == Install::EFailure::WrongPlatform);
		ExpectClean(F, TEXT("wrong platform"));
	}
	{
		FFixture F;
		F.ManifestOutcome.Body = TEXT("{\"manifest\":\"no token here\"}");
		TestTrue(TEXT("A response without a token is a bad manifest"), F.Run().Failure == Install::EFailure::BadManifest);
		F.ManifestOutcome.Body = TEXT("<html>captive portal</html>");
		TestTrue(TEXT("A captive portal page is a bad manifest"), F.Run().Failure == Install::EFailure::BadManifest);
		ExpectClean(F, TEXT("bad response"));
	}
	{
		FFixture F;
		TArray<uint8>& Bridge = F.Served.FindChecked(TEXT("neostack-bridge.exe"));
		Bridge[Bridge.Num() - 1] ^= 0x01;
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("Same size, different bytes: only the hash catches it"), Result.Failure == Install::EFailure::FileMismatch && Result.Detail == TEXT("hash"));
		TestTrue(TEXT("A tampered bridge is never probed"), F.Probed.IsEmpty());
		ExpectClean(F, TEXT("tampered file"));
	}
	{
		FFixture F;
		F.Served.FindChecked(TEXT("neostack-agent-hostd.exe")).Add('!');
		TestTrue(TEXT("A longer file is cut off at the signed size"), F.Run().Failure == Install::EFailure::FileMismatch);
		ExpectClean(F, TEXT("oversize file"));
	}
	{
		FFixture F;
		F.Served.FindChecked(TEXT("neostack-hostd.json")).Pop();
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("A shorter file is refused by size"), Result.Failure == Install::EFailure::FileMismatch && Result.Detail.StartsWith(TEXT("size:")));
		ExpectClean(F, TEXT("short file"));
	}
	{
		// Consistently signed, but the executable is a script.
		FFixture F;
		auto Files = MakeRuntimeFiles(TEXT("Win64"));
		Files.FindChecked(TEXT("neostack-bridge.exe")) = Utf8Bytes(TEXT("#!/bin/sh\necho not a bridge\n"));
		Files.FindChecked(TEXT("neostack-connect.json")) = Utf8Bytes(FString::Printf(TEXT("{\"executable\":\"neostack-bridge.exe\",\"sha256\":\"%s\"}"),
			*Sha256Hex(Files.FindChecked(TEXT("neostack-bridge.exe")))));
		F.Publish(MoveTemp(Files));
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("A signed file that is not a native executable is refused"), Result.Failure == Install::EFailure::FileMismatch && Result.Detail == TEXT("not_native"));
		TestTrue(TEXT("And never probed"), F.Probed.IsEmpty());
		ExpectClean(F, TEXT("not native"));
	}
	{
		// Consistently signed, but the identity file describes another host.
		FFixture F;
		auto Files = MakeRuntimeFiles(TEXT("Win64"));
		Files.FindChecked(TEXT("neostack-hostd.json")) = Utf8Bytes(FString::Printf(TEXT("{\"executable\":\"neostack-agent-hostd.exe\",\"identity\":\"sha256:%s\"}"), *FString::ChrN(64, TEXT('0'))));
		F.Publish(MoveTemp(Files));
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("An identity file for other bytes is refused"), Result.Failure == Install::EFailure::BadManifest && Result.Detail == TEXT("cross_link"));
		ExpectClean(F, TEXT("host cross link"));
	}
	{
		FFixture F;
		auto Files = MakeRuntimeFiles(TEXT("Win64"));
		Files.FindChecked(TEXT("neostack-connect.json")) = Utf8Bytes(FString::Printf(TEXT("{\"executable\":\"neostack-bridge.exe\",\"sha256\":\"%s\"}"), *FString::ChrN(64, TEXT('0'))));
		F.Publish(MoveTemp(Files));
		TestTrue(TEXT("A catalog for other bytes is refused"), F.Run().Detail == TEXT("cross_link"));
		ExpectClean(F, TEXT("bridge cross link"));
	}
	{
		FFixture F;
		F.bProbeSucceeds = false;
		TestTrue(TEXT("Verified bytes the system will not run are reported as blocked"), F.Run().Failure == Install::EFailure::BlockedBySystem);
		ExpectClean(F, TEXT("blocked by system"));
	}
	{
		FFixture F;
		F.FreeBytes = 1024;
		TestTrue(TEXT("Too little disk is refused before downloading"), F.Run().Failure == Install::EFailure::DiskFull);
		TestEqual(TEXT("Only the manifest was requested"), F.Requests.Num(), 1);
		ExpectClean(F, TEXT("disk full"));
	}
	{
		FFixture F;
		Install::FHttpOutcome WriteFailed;
		WriteFailed.bResponded = true;
		WriteFailed.Status = 200;
		WriteFailed.bWriteFailed = true;
		F.DownloadOutcome.Add(TEXT("neostack-bridge.exe"), WriteFailed);
		TestTrue(TEXT("A write that fails with room to spare is an unwritable root"), F.Run().Failure == Install::EFailure::Unwritable);
		ExpectClean(F, TEXT("write failed"));
	}
	{
		FFixture F(TEXT("PS5"));
		TestTrue(TEXT("An unsupported platform asks the gateway nothing"), F.Run().Failure == Install::EFailure::UnsupportedPlatform && F.Requests.IsEmpty());
	}
	{
		// Signatures protect what runs; they do not stop a network from seeing
		// or breaking the request. Executables travel over HTTPS, or loopback.
		FFixture F;
		F.Input.GatewayUrl = TEXT("http://gateway.example");
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("A cleartext gateway is refused before anything is asked"), Result.Failure == Install::EFailure::Offline && Result.Detail == TEXT("insecure_gateway") && F.Requests.IsEmpty());
		F.Input.GatewayUrl = TEXT("http://127.0.0.1:8791");
		TestTrue(TEXT("Loopback stays usable for local testing"), F.Run().Succeeded());
	}
	{
		FFixture F;
		F.Input.Location.Root.Reset();
		TestTrue(TEXT("No install root asks the gateway nothing"), F.Run().Failure == Install::EFailure::Unwritable && F.Requests.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeInstallHttpTest, "NeoStack.Runtime.Bundle.InstallNamesEveryHttpFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeInstallHttpTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	auto Outcome = [](bool bResponded, int32 Status, const TCHAR* Code = TEXT(""), bool bTimedOut = false)
	{
		Install::FHttpOutcome Out;
		Out.bResponded = bResponded;
		Out.Status = Status;
		Out.ErrorCode = Code;
		Out.bTimedOut = bTimedOut;
		return Out;
	};
	struct FCase { Install::FHttpOutcome Response; Install::EFailure Expected; int32 Status; };
	const FCase Cases[] = {
		{ Outcome(false, 0), Install::EFailure::Offline, 0 },
		{ Outcome(false, 0, TEXT(""), true), Install::EFailure::Timeout, 0 },
		{ Outcome(true, 404, TEXT("not_published")), Install::EFailure::NotPublished, 404 },
		// A gateway from before this route existed answers a bare 404.
		{ Outcome(true, 404), Install::EFailure::NotPublished, 404 },
		// Registered, but the object is gone: our fault, not "use the developer override".
		{ Outcome(true, 404, TEXT("object_missing")), Install::EFailure::Http, 404 },
		{ Outcome(true, 410, TEXT("runtime_revoked")), Install::EFailure::Revoked, 410 },
		{ Outcome(true, 500), Install::EFailure::Http, 500 },
		{ Outcome(true, 403, TEXT("")), Install::EFailure::Http, 403 },
	};
	for (const FCase& Case : Cases)
	{
		{
			FFixture F;
			F.ManifestOutcome = Case.Response;
			const Install::FResult Result = F.Run();
			TestTrue(FString::Printf(TEXT("Manifest request: %s"), Install::FailureCode(Case.Expected)), Result.Failure == Case.Expected && Result.HttpStatus == Case.Status);
			TestTrue(TEXT("Nothing was staged"), F.StagingDirectories().IsEmpty());
		}
		{
			FFixture F;
			F.DownloadOutcome.Add(TEXT("neostack-bridge.exe"), Case.Response);
			const Install::FResult Result = F.Run();
			TestTrue(FString::Printf(TEXT("File request: %s"), Install::FailureCode(Case.Expected)), Result.Failure == Case.Expected && Result.HttpStatus == Case.Status);
			TestTrue(TEXT("Staging is removed and nothing is published"), F.StagingDirectories().IsEmpty() && F.InstalledDirectories().IsEmpty());
		}
	}
	{
		// A pending release republished between the two requests.
		FFixture F;
		F.ManifestChangedAnswers = 1;
		TestTrue(TEXT("One manifest_changed restarts the install, which then succeeds"), F.Run().Succeeded());
		TestEqual(TEXT("Manifest, refused file, manifest again, four files"), F.Requests.Num(), 7);
		TestTrue(TEXT("The first attempt's staging is gone"), F.StagingDirectories().IsEmpty() && F.InstalledDirectories().Num() == 1);
	}
	{
		FFixture F;
		F.ManifestChangedAnswers = 2;
		const Install::FResult Result = F.Run();
		TestTrue(TEXT("A second manifest_changed is reported, not retried forever"), Result.Failure == Install::EFailure::Http && Result.HttpStatus == 409);
		TestTrue(TEXT("Nothing is left behind"), F.StagingDirectories().IsEmpty() && F.InstalledDirectories().IsEmpty());
	}
	// Codes are an interface: telemetry and the UI switch on them.
	TestEqual(TEXT("not_published code"), FString(Install::FailureCode(Install::EFailure::NotPublished)), FString(TEXT("not_published")));
	TestEqual(TEXT("runtime_revoked code"), FString(Install::FailureCode(Install::EFailure::Revoked)), FString(TEXT("runtime_revoked")));
	TestEqual(TEXT("blocked_by_system code"), FString(Install::FailureCode(Install::EFailure::BlockedBySystem)), FString(TEXT("blocked_by_system")));
	TestEqual(TEXT("unsupported_platform code"), FString(Install::FailureCode(Install::EFailure::UnsupportedPlatform)), FString(TEXT("unsupported_platform")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeInstallCancelTest, "NeoStack.Runtime.Bundle.CancelAndCrashLeaveNothingAdmitted",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeInstallCancelTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	for (const Install::ECheckpoint Stop : AllCheckpoints)
	{
		// Cancel requested at this seam: the next check honours it.
		FFixture F;
		bool bCancel = false;
		const Install::FResult Result = F.Run([&]() { return bCancel; }, [&](Install::ECheckpoint At)
		{
			if (At == Stop) bCancel = true;
			return true;
		});
		if (Stop == Install::ECheckpoint::AfterPublish)
		{
			TestTrue(TEXT("A cancel after the rename is too late: the install stands"), Result.Succeeded() && F.InstalledDirectories().Num() == 1);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("Cancel at seam %d is reported as cancelled"), int32(Stop)), Result.Failure == Install::EFailure::Cancelled);
			TestTrue(FString::Printf(TEXT("Cancel at seam %d publishes nothing"), int32(Stop)), F.InstalledDirectories().IsEmpty());
			TestTrue(FString::Printf(TEXT("Cancel at seam %d leaves no staging"), int32(Stop)), F.StagingDirectories().IsEmpty());
		}
	}
	for (const Install::ECheckpoint Stop : AllCheckpoints)
	{
		// The process dies at this seam: no cleanup runs at all.
		FFixture F;
		const Install::FResult Result = F.Run([]() { return false; }, [&](Install::ECheckpoint At) { return At != Stop; });
		const Bundle::FScan Scan = F.Scan();
		if (Stop == Install::ECheckpoint::AfterPublish)
		{
			TestTrue(TEXT("A crash after the rename leaves a complete install"), !Scan.Directory.IsEmpty() && Scan.Damaged.IsEmpty());
			continue;
		}
		TestTrue(FString::Printf(TEXT("A crash at seam %d admits nothing"), int32(Stop)), Scan.Directory.IsEmpty() && Scan.Damaged.IsEmpty() && F.InstalledDirectories().IsEmpty());
		TestTrue(TEXT("The run reports the interruption"), Result.Failure == Install::EFailure::Cancelled && Result.Detail == TEXT("interrupted"));
		// What a crash leaves is staging, which garbage collection owns.
		const int32 Left = F.StagingDirectories().Num();
		Bundle::CollectGarbage(F.Input.Location, FString(), {}, FDateTime::UtcNow() + FTimespan::FromHours(1));
		TestEqual(TEXT("Fresh staging is left alone: another editor may be installing"), F.StagingDirectories().Num(), Left);
		Bundle::CollectGarbage(F.Input.Location, FString(), {}, FDateTime::UtcNow() + FTimespan::FromHours(25));
		TestTrue(TEXT("Day-old staging is removed"), F.StagingDirectories().IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeBundleResolverTest, "NeoStack.Runtime.Bundle.ResolverAdmitsOnlyWhatStillVerifies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeBundleResolverTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	// Every damaged directory below is reported once per scan, by design.
	AddExpectedMessage(TEXT("does not verify"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	FFixture F;
	const Install::FResult First = F.Run();
	if (!TestTrue(TEXT("Install"), First.Succeeded())) return false;
	const FDateTime Now = FDateTime::UtcNow();

	{
		// The same files serve another project or engine without a download.
		const int32 RequestsBefore = F.Requests.Num();
		TestTrue(TEXT("A valid directory is found again"), FPaths::IsSamePath(F.Scan().Directory, First.Directory));
		TestEqual(TEXT("Scanning asks the gateway nothing"), F.Requests.Num(), RequestsBefore);
	}
	{
		Bundle::FLocation Other = F.Input.Location;
		Other.Version = TEXT("4.1.1");
		TestTrue(TEXT("Another plugin version does not see it"), Bundle::ScanInstalled(Other, []() { return false; }).Directory.IsEmpty());
		Other = F.Input.Location;
		Other.Platform = TEXT("Mac");
		TestTrue(TEXT("Another platform does not see it"), Bundle::ScanInstalled(Other, []() { return false; }).Directory.IsEmpty());
	}
	{
		// A directory moved under another version still holds a valid token,
		// for the wrong version.
		Bundle::FLocation Other = F.Input.Location;
		Other.Version = TEXT("4.1.1");
		const FString Moved = Other.PlatformDirectory() / FPaths::GetCleanFilename(First.Directory);
		IFileManager::Get().MakeDirectory(*Other.PlatformDirectory(), true);
		for (const auto& File : F.Files) FFileHelper::SaveArrayToFile(File.Value, *(Moved / File.Key));
		FFileHelper::SaveStringToFile(F.Token, *(Moved / TEXT("manifest.token")));
		const Bundle::FScan Scan = Bundle::ScanInstalled(Other, []() { return false; });
		TestTrue(TEXT("A copied directory is not admitted for another version"), Scan.Directory.IsEmpty() && Scan.Damaged.Num() == 1);
	}
	{
		// A hand-assembled directory with a valid token under the wrong name.
		const FString Renamed = F.Input.Location.PlatformDirectory() / TEXT("000000000000-00000000");
		for (const auto& File : F.Files) FFileHelper::SaveArrayToFile(File.Value, *(Renamed / File.Key));
		FFileHelper::SaveStringToFile(F.Token, *(Renamed / TEXT("manifest.token")));
		const Bundle::FScan Scan = F.Scan();
		TestTrue(TEXT("A directory not named for its manifest is damaged, and sorts first without being chosen"),
			FPaths::IsSamePath(Scan.Directory, First.Directory) && Scan.Damaged.Num() == 1);
		IFileManager::Get().DeleteDirectory(*Renamed, false, true);
	}

	// Antivirus removes the host after the fact.
	IFileManager::Get().Delete(*(First.Directory / TEXT("neostack-agent-hostd.exe")), false, true, true);
	{
		const Bundle::FScan Scan = F.Scan();
		TestTrue(TEXT("A directory that lost a file is damaged, not admitted"), Scan.Directory.IsEmpty() && Scan.Damaged.Num() == 1);
	}
	const Install::FResult Repair = F.Run();
	if (!TestTrue(TEXT("Repair installs again"), Repair.Succeeded())) return false;
	TestTrue(TEXT("Repair publishes a sibling and never edits the damaged directory"),
		!FPaths::IsSamePath(Repair.Directory, First.Directory) && F.InstalledDirectories().Num() == 2
		&& !FPaths::FileExists(First.Directory / TEXT("neostack-agent-hostd.exe")));
	{
		const Bundle::FScan Scan = F.Scan();
		TestTrue(TEXT("The scan now picks the repaired sibling"), FPaths::IsSamePath(Scan.Directory, Repair.Directory) && Scan.Damaged.Num() == 1);

		Bundle::CollectGarbage(F.Input.Location, Scan.Directory, Scan.Damaged, Now + FTimespan::FromHours(1));
		TestEqual(TEXT("A damaged directory survives its first day"), F.InstalledDirectories().Num(), 2);
		Bundle::CollectGarbage(F.Input.Location, Scan.Directory, Scan.Damaged, Now + FTimespan::FromHours(25));
		TestTrue(TEXT("Then it is removed, and the active one is not"), F.InstalledDirectories().Num() == 1 && FPaths::IsSamePath(F.Scan().Directory, Repair.Directory));
	}
	{
		// Tampering that keeps the size.
		TArray<uint8> Bridge = F.Files.FindChecked(TEXT("neostack-bridge.exe"));
		Bridge[Bridge.Num() - 1] ^= 0x01;
		FFileHelper::SaveArrayToFile(Bridge, *(Repair.Directory / TEXT("neostack-bridge.exe")));
		TestTrue(TEXT("Edited bytes are caught by the hash"), F.Scan().Directory.IsEmpty());
		FFileHelper::SaveArrayToFile(F.Files.FindChecked(TEXT("neostack-bridge.exe")), *(Repair.Directory / TEXT("neostack-bridge.exe")));
		TestTrue(TEXT("Restored bytes verify again"), FPaths::IsSamePath(F.Scan().Directory, Repair.Directory));
	}
	{
		IFileManager::Get().Delete(*(Repair.Directory / TEXT("manifest.token")), false, true, true);
		TestTrue(TEXT("Files without their token are not admitted"), F.Scan().Directory.IsEmpty());
		FFileHelper::SaveStringToFile(F.Token, *(Repair.Directory / TEXT("manifest.token")));
	}
	{
		// Thirty days: another version's runtime nobody opened, and this one.
		Bundle::FLocation Old = F.Input.Location;
		Old.Version = TEXT("4.0.9");
		const FString OldInstall = Old.PlatformDirectory() / TEXT("aaaaaaaaaaaa-bbbbbbbb");
		IFileManager::Get().MakeDirectory(*OldInstall, true);
		FFileHelper::SaveStringToFile(TEXT("x"), *(OldInstall / TEXT("last-used")));
		const FString NotOurs = Old.PlatformDirectory() / TEXT("my notes");
		IFileManager::Get().MakeDirectory(*NotOurs, true);

		Bundle::CollectGarbage(F.Input.Location, Repair.Directory, {}, Now + FTimespan::FromDays(29));
		TestTrue(TEXT("An unused install survives 29 days"), FPaths::DirectoryExists(OldInstall));
		Bundle::CollectGarbage(F.Input.Location, Repair.Directory, {}, Now + FTimespan::FromDays(31));
		TestTrue(TEXT("After thirty days it is removed"), !FPaths::DirectoryExists(OldInstall));
		TestTrue(TEXT("A directory this code did not name is never touched"), FPaths::DirectoryExists(NotOurs));
		TestTrue(TEXT("The active directory outlives everything"), FPaths::IsSamePath(F.Scan().Directory, Repair.Directory));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeBundleLinkedRootTest, "NeoStack.Runtime.Bundle.LinkedRootIsRefused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeBundleLinkedRootTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	FFixture F;
	// The install root is a link into a directory somebody else controls.
	const FString Elsewhere = F.Scratch / TEXT("elsewhere");
	IFileManager::Get().MakeDirectory(*Elsewhere, true);
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(F.Input.Location.Root), true);
	if (!MakeDirectoryLink(F.Input.Location.Root, Elsewhere))
	{
		AddInfo(TEXT("This machine cannot create a directory link; nothing to check."));
		return true;
	}
	ON_SCOPE_EXIT { RemoveDirectoryLink(F.Input.Location.Root); };
	const Install::FResult Result = F.Run();
	TestTrue(TEXT("An install root that is a link is refused"), Result.Failure == Install::EFailure::Unwritable && Result.Detail == TEXT("linked_root"));
	TArray<FString> Written;
	IFileManager::Get().FindFilesRecursive(Written, *Elsewhere, TEXT("*"), true, true);
	TestTrue(TEXT("Nothing was written through the link"), Written.IsEmpty());
	TestTrue(TEXT("A scan through the link admits nothing"), F.Scan().Directory.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeBundleLinkedVersionTest, "NeoStack.Runtime.Bundle.CleanupNeverFollowsALink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeBundleLinkedVersionTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	FFixture F;
	// Somebody else's tree that happens to hold an install-shaped directory.
	const FString Elsewhere = F.Scratch / TEXT("elsewhere");
	const FString Victim = Elsewhere / TEXT("Win64") / TEXT("aaaaaaaaaaaa-bbbbbbbb");
	IFileManager::Get().MakeDirectory(*Victim, true);
	FFileHelper::SaveStringToFile(TEXT("precious"), *(Victim / TEXT("data.txt")));
	IFileManager::Get().MakeDirectory(*F.Input.Location.Root, true);
	const FString LinkedVersion = F.Input.Location.Root / TEXT("4.0.9");
	if (!MakeDirectoryLink(LinkedVersion, Elsewhere))
	{
		AddInfo(TEXT("This machine cannot create a directory link; nothing to check."));
		return true;
	}
	ON_SCOPE_EXIT { RemoveDirectoryLink(LinkedVersion); };
	Bundle::CollectGarbage(F.Input.Location, FString(), {}, FDateTime::UtcNow() + FTimespan::FromDays(365));
	TestTrue(TEXT("A version directory that is a link is not traversed, however old what is behind it"), FPaths::FileExists(Victim / TEXT("data.txt")));

	// The same one level down.
	RemoveDirectoryLink(LinkedVersion);
	const FString RealVersion = F.Input.Location.Root / TEXT("4.0.8");
	IFileManager::Get().MakeDirectory(*RealVersion, true);
	const FString LinkedPlatform = RealVersion / TEXT("Win64");
	if (MakeDirectoryLink(LinkedPlatform, Elsewhere / TEXT("Win64")))
	{
		Bundle::CollectGarbage(F.Input.Location, FString(), {}, FDateTime::UtcNow() + FTimespan::FromDays(365));
		TestTrue(TEXT("Nor is a platform directory that is a link"), FPaths::FileExists(Victim / TEXT("data.txt")));
		RemoveDirectoryLink(LinkedPlatform);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeBundleHeartbeatTest, "NeoStack.Runtime.Bundle.AnOpenEditorKeepsItsRuntime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeBundleHeartbeatTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	ON_SCOPE_EXIT { Bundle::SetResolutionForTest({}); };
	FFixture F;
	const Install::FResult Result = F.Run();
	if (!TestTrue(TEXT("Install"), Result.Succeeded())) return false;
	// An editor left open for a month: its marker is as old as its launch.
	const FString Marker = Result.Directory / TEXT("last-used");
	const FDateTime Old = FDateTime::UtcNow() - FTimespan::FromDays(45);
	IFileManager::Get().SetTimeStamp(*Marker, Old);
	TestTrue(TEXT("The marker can be aged for the test"), IFileManager::Get().GetTimeStamp(*Marker) < FDateTime::UtcNow() - FTimespan::FromDays(40));

	Bundle::SetResolutionForTest(Bundle::EState::Ready, Result.Directory);
	Bundle::Heartbeat();
	TestTrue(TEXT("A heartbeat marks the active runtime as used now"), IFileManager::Get().GetTimeStamp(*Marker) > FDateTime::UtcNow() - FTimespan::FromMinutes(5));
	// Another editor, which resolved a different directory, collects garbage.
	Bundle::CollectGarbage(F.Input.Location, F.Scratch / TEXT("some-other-active-directory"), {}, FDateTime::UtcNow());
	TestTrue(TEXT("So another editor's cleanup leaves it alone"), FPaths::DirectoryExists(Result.Directory));

	Bundle::SetResolutionForTest(Bundle::EState::Missing);
	IFileManager::Get().SetTimeStamp(*Marker, Old);
	Bundle::Heartbeat();
	TestTrue(TEXT("With nothing active a heartbeat touches nothing"), IFileManager::Get().GetTimeStamp(*Marker) < FDateTime::UtcNow() - FTimespan::FromDays(40));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeBundleCompleteSetTest, "NeoStack.Runtime.Bundle.OnlyACompleteBundledSetCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeBundleCompleteSetTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	FFixture F;
	const FString Directory = F.Scratch / TEXT("Binaries") / TEXT("Win64");
	TestFalse(TEXT("An empty directory is not a bundle"), Bundle::HoldsAllSidecars(Directory, TEXT("Win64")));
	for (const auto& File : F.Files) FFileHelper::SaveArrayToFile(File.Value, *(Directory / File.Key));
	TestTrue(TEXT("All four files are a bundle"), Bundle::HoldsAllSidecars(Directory, TEXT("Win64")));
	for (const FString& Name : Bundle::FileNames(TEXT("Win64")))
	{
		// Security software removes one file, not four.
		IFileManager::Get().Delete(*(Directory / Name), false, true, true);
		TestFalse(FString::Printf(TEXT("Without %s the bundle is incomplete, so a download can repair it"), *Name), Bundle::HoldsAllSidecars(Directory, TEXT("Win64")));
		FFileHelper::SaveArrayToFile(F.Files.FindChecked(Name), *(Directory / Name));
	}
	TestFalse(TEXT("Another platform's names do not count"), Bundle::HoldsAllSidecars(Directory, TEXT("Mac")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackRuntimeBundleCandidateOrderTest, "NeoStack.Runtime.Bundle.BundledSidecarsAlwaysWin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackRuntimeBundleCandidateOrderTest::RunTest(const FString&)
{
	using namespace RuntimeInstallTestsPrivate;
	ON_SCOPE_EXIT { Bundle::SetResolutionForTest({}); };
	const TArray<FString> Bundled = NeoStackSidecarPaths::BundledDirectories();

	Bundle::SetResolutionForTest(Bundle::EState::Missing);
	TestTrue(TEXT("With no runtime the candidates are the plugin's own directories"), NeoStackSidecarPaths::CandidateDirectories() == Bundled);
	Bundle::SetResolutionForTest(Bundle::EState::Checking, TEXT("C:/not/verified/yet"));
	TestTrue(TEXT("A directory that has not verified is never a candidate"), NeoStackSidecarPaths::CandidateDirectories() == Bundled);
	Bundle::SetResolutionForTest(Bundle::EState::Damaged, TEXT("C:/damaged"));
	TestTrue(TEXT("Nor is a damaged one"), NeoStackSidecarPaths::CandidateDirectories() == Bundled);

	const FString Runtime = TEXT("C:/verified/runtime");
	Bundle::SetResolutionForTest(Bundle::EState::Ready, Runtime);
	const TArray<FString> Candidates = NeoStackSidecarPaths::CandidateDirectories();
	TestTrue(TEXT("A verified runtime is the last candidate, after every bundled directory"),
		Candidates.Num() == Bundled.Num() + 1 && Candidates.Last() == Runtime
		&& TArray<FString>(Candidates.GetData(), Bundled.Num()) == Bundled);
	TestEqual(TEXT("Only a ready state exposes a directory"), Bundle::ActiveDirectory(), Runtime);
	return true;
}
#endif
