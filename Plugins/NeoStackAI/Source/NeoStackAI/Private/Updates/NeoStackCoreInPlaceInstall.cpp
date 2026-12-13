// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Updates/NeoStackCoreInPlaceInstall.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/evp.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

#if PLATFORM_MAC || PLATFORM_LINUX
#include <sys/stat.h>
#endif

namespace NeoStackCoreInPlace
{
namespace
{
const TCHAR* const PluginFolder = TEXT("NeoStackAI");

bool IsCancelled(const std::atomic<bool>* Cancelled)
{
	return Cancelled && Cancelled->load();
}

bool IsSymlink(const FString& Path)
{
	return FPlatformFileManager::Get().GetPlatformFile().IsSymlink(*Path) == ESymlinkResult::Symlink;
}

FString Full(const FString& Path)
{
	FString Result = FPaths::ConvertRelativePathToFull(Path);
	FPaths::NormalizeFilename(Result);
	while (Result.Len() > 1 && Result.EndsWith(TEXT("/"))) Result.LeftChopInline(1);
	return Result;
}

/** Same rules as the script's archive and manifest paths. */
bool IsSafeRelativePath(const FString& Relative)
{
	if (Relative.IsEmpty() || Relative.StartsWith(TEXT("/")) || Relative.Contains(TEXT("\\")) || Relative.Contains(TEXT(":")))
	{
		return false;
	}
	TArray<FString> Parts;
	Relative.ParseIntoArray(Parts, TEXT("/"), /*CullEmpty*/ false);
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		// A trailing slash marks a directory entry; an empty part elsewhere is "a//b".
		if (Parts[Index].IsEmpty() && Index != Parts.Num() - 1) return false;
		if (Parts[Index] == TEXT("..") || Parts[Index] == TEXT(".")) return false;
	}
	return true;
}

bool HashFileImpl(const FString& Path, FString& OutHex, const std::atomic<bool>* Cancelled)
{
	OutHex.Reset();
	if (IsSymlink(Path)) return false;
	const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!Reader) return false;
	EVP_MD_CTX* Context = EVP_MD_CTX_new();
	if (!Context) return false;
	bool bOk = EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) == 1;
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(256 * 1024);
	for (int64 Remaining = Reader->TotalSize(); bOk && Remaining > 0;)
	{
		const int64 Count = FMath::Min<int64>(Remaining, Buffer.Num());
		Reader->Serialize(Buffer.GetData(), Count);
		bOk = !Reader->IsError() && !IsCancelled(Cancelled) && EVP_DigestUpdate(Context, Buffer.GetData(), size_t(Count)) == 1;
		Remaining -= Count;
	}
	uint8 Digest[EVP_MAX_MD_SIZE];
	unsigned int Length = 0;
	bOk = bOk && EVP_DigestFinal_ex(Context, Digest, &Length) == 1 && Length == SHA256_DIGEST_LENGTH;
	EVP_MD_CTX_free(Context);
	if (bOk) OutHex = BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
	return bOk;
}

bool IsLowerHex(const FString& Text, int32 Length)
{
	if (Text.Len() != Length) return false;
	for (const TCHAR C : Text)
	{
		if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
	}
	return true;
}

bool MakeExecutable(const FString& Path)
{
#if PLATFORM_MAC || PLATFORM_LINUX
	return chmod(TCHAR_TO_UTF8(*Path), 0755) == 0;
#else
	return true;
#endif
}

bool Fail(FString& OutError, const FString& Message)
{
	OutError = Message;
	return false;
}

/** Runs a system tool with arguments that are paths, never a shell. */
bool RunTool(const TCHAR* Tool, const TArray<FString>& Arguments, FString* OutStdOut)
{
	FString Params;
	for (const FString& Argument : Arguments)
	{
		// Mac's CreateProc splits Params on spaces, drops empty pieces and
		// rejoins quoted ones, treating =" specially. A path with a quote, a
		// double space or a trailing = would come back as a different path, so
		// it is refused rather than handed to ditto.
		if (Argument.Contains(TEXT("\"")) || Argument.Contains(TEXT("  ")) || Argument.EndsWith(TEXT("="))) return false;
		if (!Params.IsEmpty()) Params += TEXT(" ");
		Params += Argument.StartsWith(TEXT("-")) ? Argument : TEXT("\"") + Argument + TEXT("\"");
	}
	int32 ReturnCode = -1;
	FString StdOut, StdErr;
	if (!FPlatformProcess::ExecProcess(Tool, *Params, &ReturnCode, &StdOut, &StdErr)) return false;
	if (OutStdOut) *OutStdOut = MoveTemp(StdOut);
	return ReturnCode == 0;
}
}

FArchiveTool SystemArchiveTool()
{
	FArchiveTool Tool;
	Tool.List = [](const FString& Zip, TArray<FString>& OutNames)
	{
		OutNames.Reset();
#if PLATFORM_MAC || PLATFORM_LINUX
		FString Listing;
		if (!RunTool(TEXT("/usr/bin/unzip"), { TEXT("-Z1"), Zip }, &Listing)) return false;
		Listing.ParseIntoArrayLines(OutNames, /*CullEmpty*/ true);
		return true;
#else
		return false;
#endif
	};
	Tool.Extract = [](const FString& Zip, const FString& Destination)
	{
#if PLATFORM_MAC
		// ditto keeps the modes the release zip records, as Finder would.
		return RunTool(TEXT("/usr/bin/ditto"), { TEXT("-x"), TEXT("-k"), Zip, Destination }, nullptr);
#elif PLATFORM_LINUX
		return RunTool(TEXT("/usr/bin/unzip"), { TEXT("-q"), Zip, TEXT("-d"), Destination }, nullptr);
#else
		return false;
#endif
	};
	return Tool;
}

bool AreArchiveEntriesSafe(const TArray<FString>& Names, FString& OutError)
{
	if (Names.IsEmpty()) return Fail(OutError, TEXT("The downloaded package is empty."));
	TSet<FString> Seen;
	const FString Root = FString(PluginFolder) + TEXT("/");
	for (const FString& Name : Names)
	{
		if (!IsSafeRelativePath(Name)) return Fail(OutError, TEXT("Unsafe archive entry."));
		if (!Name.StartsWith(Root, ESearchCase::IgnoreCase) && !Name.Equals(Root, ESearchCase::IgnoreCase))
		{
			return Fail(OutError, TEXT("The downloaded package is not a NeoStackAI release."));
		}
		bool bDuplicate = false;
		Seen.Add(Name.ToLower(), &bDuplicate);
		if (bDuplicate) return Fail(OutError, TEXT("Duplicate archive entry."));
	}
	return true;
}

bool VerifyReleaseTree(const FString& PluginRoot, const FString& Version, const FString& Engine,
	const FString& Platform, FString& OutError, const std::atomic<bool>* Cancelled)
{
	OutError.Reset();
	const FString Root = Full(PluginRoot);
	const FString ManifestPath = FPaths::Combine(Root, TEXT("NeoStackAI.release.sha256"));
	FString ManifestText;
	if (!FPaths::FileExists(ManifestPath) || IsSymlink(ManifestPath) || !FFileHelper::LoadFileToString(ManifestText, *ManifestPath))
	{
		return Fail(OutError, TEXT("Update has no release integrity manifest."));
	}
	TArray<FString> Lines;
	ManifestText.ParseIntoArrayLines(Lines, /*CullEmpty*/ true);
	if (Lines.Num() < 5) return Fail(OutError, TEXT("Release integrity manifest is empty."));
	const FString Headers[] = {
		TEXT("# neostack-release-manifest-v1"),
		TEXT("# version=") + Version,
		TEXT("# engine=") + Engine,
		TEXT("# platform=") + Platform,
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Headers); ++Index)
	{
		if (!Lines[Index].Equals(Headers[Index], ESearchCase::CaseSensitive))
		{
			return Fail(OutError, TEXT("Release identity does not match this update request."));
		}
	}
	TSet<FString> Declared;
	for (int32 Index = 4; Index < Lines.Num(); ++Index)
	{
		if (IsCancelled(Cancelled)) return Fail(OutError, TEXT("Update canceled."));
		const FString& Line = Lines[Index];
		if (Line.Len() < 67 || Line[64] != TEXT(' ') || Line[65] != TEXT('*') || !IsLowerHex(Line.Left(64), 64))
		{
			return Fail(OutError, TEXT("Malformed release integrity manifest."));
		}
		const FString Relative = Line.Mid(66);
		if (Relative.Contains(TEXT("NSAI_CaptureRuntime"))) return Fail(OutError, TEXT("Release contains disallowed capture runtime files."));
		if (!IsSafeRelativePath(Relative) || Relative.EndsWith(TEXT("/"))) return Fail(OutError, TEXT("Unsafe path in release integrity manifest."));
		const FString Target = FPaths::Combine(Root, Relative);
		if (!FPaths::IsUnderDirectory(Target, Root)) return Fail(OutError, TEXT("Release integrity path escaped the plugin folder."));
		if (!FPaths::FileExists(Target)) return Fail(OutError, TEXT("Release file is missing: ") + Relative);
		FString Hash;
		if (!HashFileImpl(Target, Hash, Cancelled) || Hash != Line.Left(64)) return Fail(OutError, TEXT("Release file hash mismatch: ") + Relative);
		Declared.Add(Relative.ToLower());
	}
	const FString Binaries = TEXT("Binaries/") + Platform + TEXT("/");
	for (const FString& Required : { FString(TEXT("NeoStackAI.uplugin")), Binaries + TEXT("UnrealEditor.modules") })
	{
		if (!Declared.Contains(Required.ToLower())) return Fail(OutError, TEXT("Release manifest omits required file: ") + Required);
	}
	TArray<FString> Modules;
	if (Platform == TEXT("Win64")) Modules.Add(Binaries + TEXT("UnrealEditor-NeoStackAI.dll"));
	else if (Platform == TEXT("Mac"))
	{
		Modules.Add(Binaries + TEXT("UnrealEditor-NeoStackAI.dylib"));
		Modules.Add(Binaries + TEXT("libUnrealEditor-NeoStackAI.dylib"));
	}
	else if (Platform == TEXT("Linux")) Modules.Add(Binaries + TEXT("libUnrealEditor-NeoStackAI.so"));
	if (!Modules.ContainsByPredicate([&](const FString& Module) { return Declared.Contains(Module.ToLower()); }))
	{
		return Fail(OutError, TEXT("Release manifest omits required module: NeoStackAI"));
	}
	return true;
}

FString ResolveRecoveryRoot(const FString& PluginParentDir, const FString& ProjectFile, const FString& Attempt, FString& OutError)
{
	OutError.Reset();
	if (!IsLowerHex(Attempt, 32)) { Fail(OutError, TEXT("Invalid update attempt.")); return FString(); }
	// PluginManager scans every subtree of Plugins until it finds a
	// descriptor, so backup and staging must live outside it.
	FString PluginsRoot = Full(PluginParentDir);
	while (!PluginsRoot.IsEmpty() && !FPaths::GetCleanFilename(PluginsRoot).Equals(TEXT("Plugins"), ESearchCase::IgnoreCase))
	{
		const FString Parent = FPaths::GetPath(PluginsRoot);
		PluginsRoot = Parent == PluginsRoot ? FString() : Parent;
	}
	if (PluginsRoot.IsEmpty())
	{
		Fail(OutError, TEXT("Automatic updates require a project or Engine Plugins installation."));
		return FString();
	}
	const FString Owner = FPaths::GetPath(PluginsRoot);
	const FString ProjectRoot = FPaths::GetPath(Full(ProjectFile));
	if (!FPaths::IsSamePath(Owner, ProjectRoot) && !FPaths::FileExists(FPaths::Combine(Owner, TEXT("Build/Build.version"))))
	{
		Fail(OutError, TEXT("Cannot verify the owner of this Plugins directory. Install this package manually."));
		return FString();
	}
	const FString Recovery = FPaths::Combine(Owner, TEXT("Saved/NeoStackAI/Updates"), Attempt);
	FString ProjectText;
	TSharedPtr<FJsonObject> Project;
	if (FFileHelper::LoadFileToString(ProjectText, *ProjectFile)
		&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ProjectText), Project) && Project.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* Extra = nullptr;
		if (Project->TryGetArrayField(TEXT("AdditionalPluginDirectories"), Extra))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Extra)
			{
				FString Directory;
				if (!Value.IsValid() || !Value->TryGetString(Directory)) continue;
				const FString Search = Full(FPaths::IsRelative(Directory) ? FPaths::Combine(ProjectRoot, Directory) : Directory);
				if (FPaths::IsSamePath(Recovery, Search) || FPaths::IsUnderDirectory(Recovery, Search))
				{
					Fail(OutError, TEXT("Recovery storage overlaps an additional plugin search directory."));
					return FString();
				}
			}
		}
	}
	return Recovery;
}

bool StageRelease(const FStageRequest& Request, const FArchiveTool& Tool, FString& OutCandidate, FString& OutError,
	const std::atomic<bool>* Cancelled)
{
	OutCandidate.Reset();
	OutError.Reset();
	const FString Staging = Full(Request.StagingDir);
	if (!Tool.List || !Tool.Extract) return Fail(OutError, TEXT("Automatic installation is not available on this platform."));
	if (Request.ExpectedSha256.Len() != 64 || !FPaths::FileExists(Request.ZipPath))
	{
		return Fail(OutError, TEXT("The verified download is no longer available. Download the update again."));
	}
	FString ZipHash;
	if (!HashFileImpl(Request.ZipPath, ZipHash, Cancelled) || ZipHash != Request.ExpectedSha256.ToLower())
	{
		return Fail(OutError, IsCancelled(Cancelled) ? TEXT("Update canceled.") : TEXT("Downloaded package verification failed."));
	}
	TArray<FString> Names;
	if (!Tool.List(Request.ZipPath, Names)) return Fail(OutError, TEXT("Could not read the downloaded package."));
	if (!AreArchiveEntriesSafe(Names, OutError)) return false;
	if (IFileManager::Get().DirectoryExists(*Staging) || FPaths::FileExists(Staging))
	{
		return Fail(OutError, TEXT("Update attempt directories already exist."));
	}
	if (!IFileManager::Get().MakeDirectory(*Staging, /*Tree*/ true)) return Fail(OutError, TEXT("Could not create the update staging directory."));
	auto Abandon = [&](const FString& Message)
	{
		IFileManager::Get().DeleteDirectory(*Staging, /*RequireExists*/ false, /*Tree*/ true);
		return Fail(OutError, Message);
	};
	if (IsCancelled(Cancelled)) return Abandon(TEXT("Update canceled."));
	if (!Tool.Extract(Request.ZipPath, Staging)) return Abandon(TEXT("Could not unpack the downloaded package."));

	// Nothing the archive held may be a link, and nothing but NeoStackAI may
	// sit at the top.
	bool bPhysical = true;
	FPlatformFileManager::Get().GetPlatformFile().IterateDirectoryRecursively(*Staging,
		[&bPhysical](const TCHAR* Path, bool)
		{
			bPhysical = !IsSymlink(Path);
			return bPhysical;
		});
	if (!bPhysical) return Abandon(TEXT("Linked update content."));
	TArray<FString> TopLevel;
	IFileManager::Get().FindFiles(TopLevel, *FPaths::Combine(Staging, TEXT("*")), /*Files*/ true, /*Directories*/ true);
	const FString Candidate = FPaths::Combine(Staging, PluginFolder);
	if (TopLevel.Num() != 1 || !TopLevel[0].Equals(PluginFolder, ESearchCase::IgnoreCase) || !IFileManager::Get().DirectoryExists(*Candidate))
	{
		return Abandon(TEXT("The downloaded package is not a NeoStackAI release."));
	}
	FString VerifyError;
	if (!VerifyReleaseTree(Candidate, Request.Version, Request.Engine, Request.Platform, VerifyError, Cancelled))
	{
		return Abandon(VerifyError);
	}
	// ditto keeps recorded modes; this covers a zip that recorded none.
	for (const TCHAR* Sidecar : { TEXT("neostack-agent-hostd"), TEXT("neostack-bridge") })
	{
		const FString Path = FPaths::Combine(Candidate, TEXT("Binaries"), Request.Platform, Sidecar);
		if (FPaths::FileExists(Path) && !MakeExecutable(Path)) return Abandon(TEXT("Could not mark the agent runtime executable."));
	}
	OutCandidate = Candidate;
	return true;
}

bool SwapInstallation(const FString& Target, const FString& Candidate, const FString& Backup, FString& OutError)
{
	OutError.Reset();
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!Files.DirectoryExists(*Target) || !Files.DirectoryExists(*Candidate)) return Fail(OutError, TEXT("The update is no longer staged."));
	if (Files.DirectoryExists(*Backup) || Files.FileExists(*Backup)) return Fail(OutError, TEXT("Update attempt directories already exist."));
	if (!IsPhysicalPath(Target) || !IsPhysicalPath(Candidate)) return Fail(OutError, TEXT("Linked installations cannot be updated automatically."));
	Files.CreateDirectoryTree(*FPaths::GetPath(Backup));
	if (!Files.MoveFile(*Backup, *Target)) return Fail(OutError, TEXT("Could not move the installed plugin aside. Check that its folder is writable."));
	if (!Files.MoveFile(*Target, *Candidate))
	{
		if (!Files.MoveFile(*Target, *Backup))
		{
			return Fail(OutError, TEXT("Could not install the update. Recovery required: the previous plugin remains at ") + Backup);
		}
		return Fail(OutError, TEXT("Could not install the update. The previous plugin was restored."));
	}
	return true;
}

bool RollBackInstallation(const FString& Target, const FString& Backup, FString& OutError)
{
	OutError.Reset();
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	if (!Files.DirectoryExists(*Backup)) return Fail(OutError, TEXT("No previous plugin to restore."));
	if (Files.DirectoryExists(*Target) && (IsSymlink(Target) || !Files.DeleteDirectoryRecursively(*Target)))
	{
		return Fail(OutError, TEXT("Recovery required: the previous plugin remains at ") + Backup);
	}
	if (!Files.MoveFile(*Target, *Backup)) return Fail(OutError, TEXT("Recovery required: the previous plugin remains at ") + Backup);
	return true;
}

bool Sha256File(const FString& Path, FString& OutHex, const std::atomic<bool>* Cancelled)
{
	return HashFileImpl(Path, OutHex, Cancelled);
}

bool IsPhysicalPath(const FString& Path)
{
	FString Current = Full(Path);
	while (!Current.IsEmpty())
	{
		if (IsSymlink(Current)) return false;
		const FString Parent = FPaths::GetPath(Current);
		if (Parent == Current) break;
		Current = Parent;
	}
	return true;
}
}
