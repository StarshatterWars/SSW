// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Updates/NeoStackCoreInPlaceInstall.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
using namespace NeoStackCoreInPlace;

FString NewRoot(const TCHAR* Name)
{
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(),
		TEXT("Automation/CoreInPlace"), Name, FGuid::NewGuid().ToString(EGuidFormats::Digits)));
}

void Write(const FString& Path, const FString& Text)
{
	FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

FString Read(const FString& Path)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *Path);
	return Text;
}

FString NewAttempt()
{
	return FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
}

/** A release tree shaped like a binary cell, with its integrity manifest.
 *  Edit may change the manifest lines before they are written. */
void MakeRelease(const FString& PluginDir, const FString& Version, const FString& Engine, const FString& Platform,
	TFunction<void(TArray<FString>&)> Edit = {}, const TCHAR* LineEnd = TEXT("\n"))
{
	const FString Binaries = TEXT("Binaries/") + Platform + TEXT("/");
	const FString Module = Platform == TEXT("Mac") ? TEXT("libUnrealEditor-NeoStackAI.dylib") : TEXT("UnrealEditor-NeoStackAI.dll");
	const TArray<TPair<FString, FString>> Files = {
		{ TEXT("NeoStackAI.uplugin"), FString::Printf(TEXT("{\"VersionName\":\"%s\"}"), *Version) },
		{ Binaries + TEXT("UnrealEditor.modules"), TEXT("{}") },
		{ Binaries + Module, TEXT("module bytes") },
		{ Binaries + TEXT("neostack-bridge"), TEXT("bridge bytes") },
	};
	TArray<FString> Lines = {
		TEXT("# neostack-release-manifest-v1"),
		TEXT("# version=") + Version,
		TEXT("# engine=") + Engine,
		TEXT("# platform=") + Platform,
	};
	for (const TPair<FString, FString>& File : Files)
	{
		const FString Path = FPaths::Combine(PluginDir, File.Key);
		Write(Path, File.Value);
		FString Hash;
		Sha256File(Path, Hash);
		Lines.Add(Hash + TEXT(" *") + File.Key);
	}
	if (Edit) Edit(Lines);
	Write(FPaths::Combine(PluginDir, TEXT("NeoStackAI.release.sha256")), FString::Join(Lines, LineEnd) + LineEnd);
}

#if PLATFORM_WINDOWS
/** Windows' bsdtar reads and writes zips with forward-slash names, standing in
 *  for unzip and ditto. */
const TCHAR* const Tar = TEXT("C:/Windows/System32/tar.exe");

bool RunTar(const FString& Params, FString* OutStdOut = nullptr)
{
	int32 ReturnCode = -1;
	FString StdOut, StdErr;
	if (!FPlatformProcess::ExecProcess(Tar, *Params, &ReturnCode, &StdOut, &StdErr)) return false;
	if (OutStdOut) *OutStdOut = StdOut;
	return ReturnCode == 0;
}

FArchiveTool TarTool()
{
	FArchiveTool Tool;
	Tool.List = [](const FString& Zip, TArray<FString>& OutNames)
	{
		FString Listing;
		if (!RunTar(FString::Printf(TEXT("-tf \"%s\""), *Zip), &Listing)) return false;
		Listing.ParseIntoArrayLines(OutNames, true);
		return true;
	};
	Tool.Extract = [](const FString& Zip, const FString& Destination)
	{
		return RunTar(FString::Printf(TEXT("-xf \"%s\" -C \"%s\""), *Zip, *Destination));
	};
	return Tool;
}

bool MakeZip(const FString& PackageParent, const FString& Zip)
{
	return RunTar(FString::Printf(TEXT("-a -c -f \"%s\" -C \"%s\" NeoStackAI"), *Zip, *PackageParent));
}
#endif
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackCoreInPlaceArchiveEntries,
	"NeoStack.NativeChat.Updates.InPlace.ArchiveEntries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackCoreInPlaceArchiveEntries::RunTest(const FString&)
{
	FString Error;
	TestTrue(TEXT("A release archive is accepted"), AreArchiveEntriesSafe(
		{ TEXT("NeoStackAI/"), TEXT("NeoStackAI/NeoStackAI.uplugin"), TEXT("NeoStackAI/Binaries/Mac/neostack-bridge") }, Error));
	const TArray<TArray<FString>> Refused = {
		{},
		{ TEXT("../evil") },
		{ TEXT("NeoStackAI/../evil") },
		{ TEXT("NeoStackAI/./x") },
		{ TEXT("/NeoStackAI/x") },
		{ TEXT("C:/NeoStackAI/x") },
		{ TEXT("NeoStackAI\\x") },
		{ TEXT("NeoStackAI//x") },
		{ TEXT("Other/x") },
		{ TEXT("NeoStackAI/a"), TEXT("neostackai/A") },
	};
	for (const TArray<FString>& Names : Refused)
	{
		TestFalse(FString::Printf(TEXT("Refused: [%s]"), *FString::Join(Names, TEXT(", "))), AreArchiveEntriesSafe(Names, Error));
		TestFalse(TEXT("A refusal says why"), Error.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackCoreInPlaceReleaseTree,
	"NeoStack.NativeChat.Updates.InPlace.ReleaseTree",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackCoreInPlaceReleaseTree::RunTest(const FString&)
{
	const FString Root = NewRoot(TEXT("ReleaseTree"));
	FString Error;
	auto Case = [&](const TCHAR* Name) { return FPaths::Combine(Root, Name, TEXT("NeoStackAI")); };

	const FString Good = Case(TEXT("good"));
	MakeRelease(Good, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"));
	TestTrue(TEXT("A Mac release verifies"), VerifyReleaseTree(Good, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));
	TestFalse(TEXT("Another version is refused"), VerifyReleaseTree(Good, TEXT("4.1.1"), TEXT("5.8"), TEXT("Mac"), Error));
	TestFalse(TEXT("Another engine is refused"), VerifyReleaseTree(Good, TEXT("4.1.0"), TEXT("5.7"), TEXT("Mac"), Error));
	TestFalse(TEXT("Another platform is refused"), VerifyReleaseTree(Good, TEXT("4.1.0"), TEXT("5.8"), TEXT("Win64"), Error));

	const FString Crlf = Case(TEXT("crlf"));
	MakeRelease(Crlf, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), {}, TEXT("\r\n"));
	TestTrue(TEXT("CRLF manifest lines verify"), VerifyReleaseTree(Crlf, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));

	const FString Win = Case(TEXT("win"));
	MakeRelease(Win, TEXT("4.1.0"), TEXT("5.8"), TEXT("Win64"));
	TestTrue(TEXT("A Win64 release verifies"), VerifyReleaseTree(Win, TEXT("4.1.0"), TEXT("5.8"), TEXT("Win64"), Error));

	const FString Tampered = Case(TEXT("tampered"));
	MakeRelease(Tampered, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"));
	Write(FPaths::Combine(Tampered, TEXT("Binaries/Mac/neostack-bridge")), TEXT("other bytes"));
	TestFalse(TEXT("A changed file is refused"), VerifyReleaseTree(Tampered, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));
	TestTrue(TEXT("The refusal names the file"), Error.Contains(TEXT("neostack-bridge")));

	const FString NoModule = Case(TEXT("nomodule"));
	MakeRelease(NoModule, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), [](TArray<FString>& Lines)
	{
		Lines.RemoveAll([](const FString& Line) { return Line.EndsWith(TEXT(".dylib")); });
	});
	TestFalse(TEXT("A release without its editor module is refused"), VerifyReleaseTree(NoModule, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));

	const FString Escape = Case(TEXT("escape"));
	MakeRelease(Escape, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), [](TArray<FString>& Lines)
	{
		Lines.Add(FString::ChrN(64, TEXT('a')) + TEXT(" *../outside.txt"));
	});
	TestFalse(TEXT("A manifest path leaving the plugin is refused"), VerifyReleaseTree(Escape, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));

	const FString Malformed = Case(TEXT("malformed"));
	MakeRelease(Malformed, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), [](TArray<FString>& Lines) { Lines.Add(TEXT("not a line")); });
	TestFalse(TEXT("A malformed line is refused"), VerifyReleaseTree(Malformed, TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));

	TestFalse(TEXT("No manifest is refused"), VerifyReleaseTree(Case(TEXT("missing")), TEXT("4.1.0"), TEXT("5.8"), TEXT("Mac"), Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackCoreInPlaceRecoveryRoot,
	"NeoStack.NativeChat.Updates.InPlace.RecoveryRoot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackCoreInPlaceRecoveryRoot::RunTest(const FString&)
{
	const FString Root = NewRoot(TEXT("RecoveryRoot"));
	const FString Project = FPaths::Combine(Root, TEXT("Proj"));
	const FString ProjectFile = FPaths::Combine(Project, TEXT("Proj.uproject"));
	Write(ProjectFile, TEXT("{\"FileVersion\":3}"));
	const FString Engine = FPaths::Combine(Root, TEXT("Engine"));
	Write(FPaths::Combine(Engine, TEXT("Build/Build.version")), TEXT("{}"));
	const FString Attempt = NewAttempt();
	FString Error;
	auto Expect = [&](const FString& Owner) { return FPaths::Combine(Owner, TEXT("Saved/NeoStackAI/Updates"), Attempt); };

	TestTrue(TEXT("Project plugins recover under the project"), FPaths::IsSamePath(
		ResolveRecoveryRoot(FPaths::Combine(Project, TEXT("Plugins")), ProjectFile, Attempt, Error), Expect(Project)));
	TestTrue(TEXT("A nested project folder recovers under the project"), FPaths::IsSamePath(
		ResolveRecoveryRoot(FPaths::Combine(Project, TEXT("Plugins/Marketplace")), ProjectFile, Attempt, Error), Expect(Project)));
	TestTrue(TEXT("A launcher install recovers under the engine"), FPaths::IsSamePath(
		ResolveRecoveryRoot(FPaths::Combine(Engine, TEXT("Plugins/Marketplace")), ProjectFile, Attempt, Error), Expect(Engine)));
	TestTrue(TEXT("A folder outside any Plugins is refused"),
		ResolveRecoveryRoot(FPaths::Combine(Project, TEXT("Extensions")), ProjectFile, Attempt, Error).IsEmpty());
	TestTrue(TEXT("Plugins owned by neither the project nor an engine are refused"),
		ResolveRecoveryRoot(FPaths::Combine(Root, TEXT("Other/Plugins")), ProjectFile, Attempt, Error).IsEmpty());
	TestTrue(TEXT("A malformed attempt is refused"),
		ResolveRecoveryRoot(FPaths::Combine(Project, TEXT("Plugins")), ProjectFile, TEXT("XYZ"), Error).IsEmpty());

	const FString Searching = FPaths::Combine(Root, TEXT("Searching"));
	const FString SearchingFile = FPaths::Combine(Searching, TEXT("Searching.uproject"));
	Write(SearchingFile, TEXT("{\"FileVersion\":3,\"AdditionalPluginDirectories\":[\"Saved\"]}"));
	TestTrue(TEXT("Recovery inside an additional plugin directory is refused"),
		ResolveRecoveryRoot(FPaths::Combine(Searching, TEXT("Plugins")), SearchingFile, Attempt, Error).IsEmpty());
	return true;
}

#if PLATFORM_WINDOWS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoStackCoreInPlaceStageAndSwap,
	"NeoStack.NativeChat.Updates.InPlace.StageAndSwap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoStackCoreInPlaceStageAndSwap::RunTest(const FString&)
{
	if (!FPaths::FileExists(Tar))
	{
		AddWarning(TEXT("tar.exe is not available; the archive path is not exercised."));
		return true;
	}
	const FString Root = NewRoot(TEXT("StageAndSwap"));
	const FString ProjectFile = FPaths::Combine(Root, TEXT("Proj/Proj.uproject"));
	Write(ProjectFile, TEXT("{\"FileVersion\":3}"));
	// A launcher install: the folder is named after the listing, not the plugin.
	const FString Engine = FPaths::Combine(Root, TEXT("Engine"));
	Write(FPaths::Combine(Engine, TEXT("Build/Build.version")), TEXT("{}"));
	const FString Marketplace = FPaths::Combine(Engine, TEXT("Plugins/Marketplace"));
	const FString Target = FPaths::Combine(Marketplace, TEXT("NeoStac1a2b3c4d5e6fV4"));
	Write(FPaths::Combine(Target, TEXT("NeoStackAI.uplugin")), TEXT("{\"VersionName\":\"old\"}"));
	Write(FPaths::Combine(Target, TEXT("original.txt")), TEXT("preserve old bytes"));

	const FString Package = FPaths::Combine(Root, TEXT("package"));
	MakeRelease(FPaths::Combine(Package, TEXT("NeoStackAI")), TEXT("9.9.9"), TEXT("5.8"), TEXT("Mac"));
	const FString Zip = FPaths::Combine(Root, TEXT("release.zip"));
	if (!TestTrue(TEXT("Fixture zip is built"), MakeZip(Package, Zip))) return false;
	FString ZipHash;
	Sha256File(Zip, ZipHash);

	FString Error;
	auto RequestFor = [&](const FString& Recovery)
	{
		FStageRequest Request;
		Request.ZipPath = Zip;
		Request.ExpectedSha256 = ZipHash;
		Request.Version = TEXT("9.9.9");
		Request.Engine = TEXT("5.8");
		Request.Platform = TEXT("Mac");
		Request.StagingDir = FPaths::Combine(Recovery, TEXT("staging"));
		return Request;
	};
	auto NewRecovery = [&] { return ResolveRecoveryRoot(Marketplace, ProjectFile, NewAttempt(), Error); };
	FString Candidate;

	// Refusals leave nothing staged.
	{
		FStageRequest Request = RequestFor(NewRecovery());
		Request.ExpectedSha256 = FString::ChrN(64, TEXT('0'));
		TestFalse(TEXT("A wrong package hash is refused"), StageRelease(Request, TarTool(), Candidate, Error));
		TestFalse(TEXT("A hash refusal stages nothing"), IFileManager::Get().DirectoryExists(*Request.StagingDir));
	}
	{
		FStageRequest Request = RequestFor(NewRecovery());
		Request.Version = TEXT("9.9.8");
		TestFalse(TEXT("A package for another version is refused"), StageRelease(Request, TarTool(), Candidate, Error));
		TestFalse(TEXT("A version refusal removes its staging"), IFileManager::Get().DirectoryExists(*Request.StagingDir));
	}
	{
		std::atomic<bool> Cancelled(true);
		FStageRequest Request = RequestFor(NewRecovery());
		TestFalse(TEXT("A canceled stage stops"), StageRelease(Request, TarTool(), Candidate, Error, &Cancelled));
		TestFalse(TEXT("A canceled stage leaves nothing"), IFileManager::Get().DirectoryExists(*Request.StagingDir));
	}
	{
		FStageRequest Request = RequestFor(NewRecovery());
		IFileManager::Get().MakeDirectory(*Request.StagingDir, true);
		TestFalse(TEXT("An existing staging directory is never reused"), StageRelease(Request, TarTool(), Candidate, Error));
	}

	// The real path: stage, swap, verify, then roll back.
	const FString Recovery = NewRecovery();
	if (!TestTrue(TEXT("The release stages"), StageRelease(RequestFor(Recovery), TarTool(), Candidate, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("Staging sits outside Plugins"), !FPaths::IsUnderDirectory(Candidate, FPaths::Combine(Engine, TEXT("Plugins"))));
	const FString Backup = FPaths::Combine(Recovery, TEXT("NeoStackAI"));
	TestFalse(TEXT("A missing candidate is refused"), SwapInstallation(Target, FPaths::Combine(Recovery, TEXT("absent")), Backup, Error));
	TestEqual(TEXT("A refused swap leaves the install alone"), Read(FPaths::Combine(Target, TEXT("original.txt"))), FString(TEXT("preserve old bytes")));

	if (!TestTrue(TEXT("The staged release swaps in"), SwapInstallation(Target, Candidate, Backup, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("The launcher folder keeps its name and holds the new release"),
		Read(FPaths::Combine(Target, TEXT("NeoStackAI.uplugin"))).Contains(TEXT("9.9.9")));
	TestTrue(TEXT("The installed tree verifies"), VerifyReleaseTree(Target, TEXT("9.9.9"), TEXT("5.8"), TEXT("Mac"), Error));
	TestEqual(TEXT("The previous core is kept"), Read(FPaths::Combine(Backup, TEXT("original.txt"))), FString(TEXT("preserve old bytes")));
	TArray<FString> Descriptors;
	IFileManager::Get().FindFilesRecursive(Descriptors, *FPaths::Combine(Engine, TEXT("Plugins")), TEXT("NeoStackAI.uplugin"), true, false);
	TestEqual(TEXT("Only the live descriptor is discoverable"), Descriptors.Num(), 1);
	TestFalse(TEXT("A second swap into the same backup is refused"), SwapInstallation(Target, Candidate, Backup, Error));

	TestTrue(TEXT("Rolling back restores the previous core"), RollBackInstallation(Target, Backup, Error));
	TestEqual(TEXT("The previous bytes are back"), Read(FPaths::Combine(Target, TEXT("original.txt"))), FString(TEXT("preserve old bytes")));
	TestFalse(TEXT("The new release is gone"), FPaths::FileExists(FPaths::Combine(Target, TEXT("NeoStackAI.release.sha256"))));
	return true;
}
#endif
#endif
