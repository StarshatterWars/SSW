// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeBundle.h"

#include "AgentRuntime/SidecarPaths.h"
#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Auth/SignedToken.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "NeoStackAIModule.h"

#include <atomic>

#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/evp.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackRuntimeBundle
{
namespace
{
	const TCHAR* const TokenFileName = TEXT("manifest.token");
	const TCHAR* const LastUsedFileName = TEXT("last-used");

	bool IsSymlink(const FString& Path)
	{
		return FPlatformFileManager::Get().GetPlatformFile().IsSymlink(*Path) == ESymlinkResult::Symlink;
	}

	bool IsHexName(const FString& Text, int32 Length)
	{
		if (Text.Len() != Length) return false;
		for (const TCHAR C : Text)
		{
			if (!((C >= '0' && C <= '9') || (C >= 'a' && C <= 'f'))) return false;
		}
		return true;
	}

	/** `<manifestSha12>-<guid8>`: the only directory names an install creates. */
	bool IsInstallDirectoryName(const FString& Name)
	{
		return Name.Len() == 21 && Name[12] == TEXT('-') && IsHexName(Name.Left(12), 12) && IsHexName(Name.Mid(13), 8);
	}

	/** Streamed SHA-256 of a regular file of exactly ExpectedSize bytes. */
	bool HashFile(const FString& Path, int64 ExpectedSize, FString& OutHex, TFunctionRef<bool()> IsCancelled)
	{
		OutHex.Reset();
		if (IsSymlink(Path)) return false;
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
		if (!Reader || Reader->TotalSize() != ExpectedSize) return false;
		EVP_MD_CTX* Context = EVP_MD_CTX_new();
		if (!Context) return false;
		bool bOk = EVP_DigestInit_ex(Context, EVP_sha256(), nullptr) == 1;
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(256 * 1024);
		for (int64 Remaining = ExpectedSize; bOk && Remaining > 0;)
		{
			const int64 Count = FMath::Min<int64>(Remaining, Buffer.Num());
			Reader->Serialize(Buffer.GetData(), Count);
			bOk = !Reader->IsError() && !IsCancelled() && EVP_DigestUpdate(Context, Buffer.GetData(), size_t(Count)) == 1;
			Remaining -= Count;
		}
		uint8 Digest[EVP_MAX_MD_SIZE];
		unsigned int Length = 0;
		bOk = bOk && EVP_DigestFinal_ex(Context, Digest, &Length) == 1 && Length == SHA256_DIGEST_LENGTH;
		EVP_MD_CTX_free(Context);
		if (bOk) OutHex = BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower();
		return bOk;
	}

	/** PE, thin or fat Mach-O, ELF: the executable is for this platform at
	 *  all. Loader readiness is the install's exec probe, not this. */
	bool HasNativeHeader(const FString& Path, const FString& Platform)
	{
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
		if (!Reader || Reader->TotalSize() < 4) return false;
		uint8 Head[4] = {};
		Reader->Serialize(Head, 4);
		if (Reader->IsError()) return false;
		if (Platform == TEXT("Win64")) return Head[0] == 'M' && Head[1] == 'Z';
		if (Platform == TEXT("Linux")) return Head[0] == 0x7f && Head[1] == 'E' && Head[2] == 'L' && Head[3] == 'F';
		if (Platform == TEXT("Mac"))
		{
			return (Head[0] == 0xcf && Head[1] == 0xfa && Head[2] == 0xed && Head[3] == 0xfe)
				|| (Head[0] == 0xca && Head[1] == 0xfe && Head[2] == 0xba && Head[3] == 0xbe);
		}
		return false;
	}

	TSharedPtr<FJsonObject> LoadSmallJson(const FString& Path)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent) || Bytes.Num() == 0) return nullptr;
		return NeoStackSignedToken::ParsePayload(Bytes);
	}

	FDateTime LastUsed(const FString& Directory)
	{
		const FDateTime Marker = IFileManager::Get().GetTimeStamp(*(Directory / LastUsedFileName));
		return Marker != FDateTime::MinValue() ? Marker : IFileManager::Get().GetTimeStamp(*Directory);
	}

	/** Older than Age, and only when the age is actually known: a timestamp
	 *  that cannot be read must never look infinitely old. */
	bool IsOlderThan(const FDateTime& Stamp, const FDateTime& Now, const FTimespan& Age)
	{
		return Stamp != FDateTime::MinValue() && Now - Stamp > Age;
	}

	void ListDirectories(const FString& Parent, TArray<FString>& OutNames)
	{
		OutNames.Reset();
		IFileManager::Get().FindFiles(OutNames, *(Parent / TEXT("*")), /*Files*/ false, /*Directories*/ true);
		OutNames.Sort();
	}

	struct FResolution
	{
		FCriticalSection Lock;
		EState State = EState::Checking;
		FString Directory;
		bool bScanRunning = false;
		TFuture<void> Scan;
		std::atomic<bool> bCancel{ false };
		FSimpleMulticastDelegate Changed;
		/** Game-thread notifications hold this weakly; Shutdown drops it and
		 *  the next RefreshAsync makes a new one. */
		TSharedPtr<int32> Alive = MakeShared<int32>(0);
		FTSTicker::FDelegateHandle HeartbeatTicker;
#if WITH_DEV_AUTOMATION_TESTS
		TOptional<EState> TestState;
		FString TestDirectory;
#endif
	};
	FResolution& Resolution()
	{
		static FResolution Instance;
		return Instance;
	}

	void NotifyOnGameThread()
	{
		TWeakPtr<int32> Alive;
		{
			// Shutdown resets the pointer itself, possibly from another thread.
			const FScopeLock Guard(&Resolution().Lock);
			Alive = Resolution().Alive;
		}
		if (!Alive.IsValid()) return;
		AsyncTask(ENamedThreads::GameThread, [Alive]()
		{
			if (Alive.IsValid()) Resolution().Changed.Broadcast();
		});
	}

	void SetResolved(EState State, const FString& Directory)
	{
		bool bChanged = false;
		{
			FResolution& R = Resolution();
			const FScopeLock Guard(&R.Lock);
			bChanged = R.State != State || R.Directory != Directory;
			R.State = State;
			R.Directory = Directory;
		}
		if (bChanged) NotifyOnGameThread();
	}
}

FString FLocation::PlatformDirectory() const { return Root / Version / Platform; }
FString FLocation::StagingRoot() const { return Root / TEXT(".staging"); }

FLocation DefaultLocation()
{
	FLocation Location;
	const FString Shared = NeoStackSidecarPaths::DesktopSharedStateRoot();
	if (!Shared.IsEmpty())
	{
		Location.Root = FPaths::ConvertRelativePathToFull(Shared / TEXT("runtimes") / TEXT("neostack-plugin"));
	}
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI")))
	{
		Location.Version = Plugin->GetDescriptor().VersionName;
	}
	Location.Platform = CurrentPlatform();
	return Location;
}

const TCHAR* DirectoryVerifyName(EDirectoryVerify Verify)
{
	switch (Verify)
	{
	case EDirectoryVerify::Ok: return TEXT("ok");
	case EDirectoryVerify::NoToken: return TEXT("no_token");
	case EDirectoryVerify::BadToken: return TEXT("bad_token");
	case EDirectoryVerify::FileMissing: return TEXT("file_missing");
	case EDirectoryVerify::FileMismatch: return TEXT("file_mismatch");
	case EDirectoryVerify::NotNative: return TEXT("not_native");
	case EDirectoryVerify::CrossLink: return TEXT("cross_link");
	case EDirectoryVerify::Cancelled: return TEXT("cancelled");
	}
	return TEXT("unknown");
}

EDirectoryVerify VerifyFiles(const FString& Directory, const FManifest& Manifest, TFunctionRef<bool()> IsCancelled)
{
	if (Manifest.Files.Num() != FileCount || IsSymlink(Directory)) return EDirectoryVerify::FileMissing;
	for (const FManifestFile& File : Manifest.Files)
	{
		const FString Path = Directory / File.Name;
		if (IsCancelled()) return EDirectoryVerify::Cancelled;
		if (!FPaths::FileExists(Path)) return EDirectoryVerify::FileMissing;
		FString Hash;
		if (!HashFile(Path, File.SizeBytes, Hash, IsCancelled))
		{
			return IsCancelled() ? EDirectoryVerify::Cancelled : EDirectoryVerify::FileMismatch;
		}
		if (Hash != File.Sha256) return EDirectoryVerify::FileMismatch;
	}
	for (int32 Index = 0; Index < 2; ++Index)
	{
		if (!HasNativeHeader(Directory / Manifest.Files[Index].Name, Manifest.Platform)) return EDirectoryVerify::NotNative;
	}
	// The identity files are already pinned by the signed hashes above. This
	// catches the other mistake: a release that signed a consistent set of
	// files describing executables other than the ones beside them, which
	// the daemon handshake and the connect installer would then refuse.
	FString Identity, Executable, BridgeSha;
	const TSharedPtr<FJsonObject> Host = LoadSmallJson(Directory / Manifest.Files[3].Name);
	if (!Host.IsValid() || !Host->TryGetStringField(TEXT("identity"), Identity)
		|| Identity != TEXT("sha256:") + Manifest.Files[0].Sha256
		|| !Host->TryGetStringField(TEXT("executable"), Executable) || Executable != Manifest.Files[0].Name)
	{
		return EDirectoryVerify::CrossLink;
	}
	const TSharedPtr<FJsonObject> Catalog = LoadSmallJson(Directory / Manifest.Files[2].Name);
	if (!Catalog.IsValid() || !Catalog->TryGetStringField(TEXT("sha256"), BridgeSha) || BridgeSha != Manifest.Files[1].Sha256
		|| !Catalog->TryGetStringField(TEXT("executable"), Executable) || Executable != Manifest.Files[1].Name)
	{
		return EDirectoryVerify::CrossLink;
	}
	return EDirectoryVerify::Ok;
}

EDirectoryVerify VerifyDirectory(const FString& Directory, const FLocation& Location, FManifest& OutManifest,
	TFunctionRef<bool()> IsCancelled)
{
	OutManifest = FManifest();
	const FString TokenPath = Directory / TokenFileName;
	if (IsSymlink(Directory) || IsSymlink(TokenPath)) return EDirectoryVerify::NoToken;
	const int64 TokenSize = IFileManager::Get().FileSize(*TokenPath);
	FString Token;
	if (TokenSize <= 0 || TokenSize > MaxTokenChars || !FFileHelper::LoadFileToString(Token, *TokenPath))
	{
		return EDirectoryVerify::NoToken;
	}
	Token.TrimStartAndEndInline();
	FManifest Manifest;
	if (VerifyManifestToken(Token, Location.Version, Location.Platform, Manifest) != EManifestVerify::Ok)
	{
		return EDirectoryVerify::BadToken;
	}
	// The directory is named for its manifest; one that is not was moved or
	// assembled by hand.
	if (!FPaths::GetCleanFilename(Directory).StartsWith(Manifest.ShortId() + TEXT("-"), ESearchCase::CaseSensitive))
	{
		return EDirectoryVerify::BadToken;
	}
	const EDirectoryVerify Files = VerifyFiles(Directory, Manifest, IsCancelled);
	if (Files == EDirectoryVerify::Ok) OutManifest = MoveTemp(Manifest);
	return Files;
}

FScan ScanInstalled(const FLocation& Location, TFunctionRef<bool()> IsCancelled)
{
	FScan Scan;
	if (!Location.IsUsable()) return Scan;
	const FString Parent = Location.PlatformDirectory();
	if (IsSymlink(Location.Root) || IsSymlink(Location.Root / Location.Version) || IsSymlink(Parent)) return Scan;
	TArray<FString> Names;
	ListDirectories(Parent, Names);
	for (const FString& Name : Names)
	{
		if (IsCancelled()) break;
		if (!IsInstallDirectoryName(Name)) continue;
		const FString Directory = Parent / Name;
		FManifest Manifest;
		const EDirectoryVerify Verify = VerifyDirectory(Directory, Location, Manifest, IsCancelled);
		if (Verify == EDirectoryVerify::Cancelled) break;
		if (Verify != EDirectoryVerify::Ok)
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Installed runtime %s does not verify (%s)"),
				*Directory, DirectoryVerifyName(Verify));
			Scan.Damaged.Add(Directory);
			continue;
		}
		if (Scan.Directory.IsEmpty())
		{
			Scan.Directory = Directory;
			Scan.Manifest = MoveTemp(Manifest);
		}
	}
	return Scan;
}

void TouchLastUsed(const FString& Directory)
{
	FFileHelper::SaveStringToFile(FDateTime::UtcNow().ToIso8601(), *(Directory / LastUsedFileName),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void CollectGarbage(const FLocation& Location, const FString& ActiveDirectory, const TArray<FString>& Damaged, FDateTime Now)
{
	if (Location.Root.IsEmpty() || IsSymlink(Location.Root)) return;
	IFileManager& Files = IFileManager::Get();
	const FTimespan StaleStaging = FTimespan::FromHours(24);
	const FTimespan StaleDamaged = FTimespan::FromHours(24);
	const FTimespan Unused = FTimespan::FromDays(30);
	auto Same = [](const FString& A, const FString& B) { return FPaths::IsSamePath(A, B); };
	// Only ever a directory this code named, under the root it owns.
	auto Remove = [&](const FString& Directory)
	{
		if (Same(Directory, ActiveDirectory) || !FPaths::IsUnderDirectory(Directory, Location.Root) || IsSymlink(Directory)) return;
		Files.DeleteDirectory(*Directory, /*RequireExists*/ false, /*Tree*/ true);
	};

	// Tidy a version or platform directory once nothing at all is left in it.
	auto RemoveIfEmpty = [&](const FString& Directory)
	{
		TArray<FString> Left;
		Files.FindFiles(Left, *(Directory / TEXT("*")), true, true);
		if (Left.IsEmpty() && !IsSymlink(Directory)) Files.DeleteDirectory(*Directory, false, false);
	};

	TArray<FString> Staging;
	const FString StagingRoot = Location.StagingRoot();
	if (!IsSymlink(StagingRoot))
	{
		ListDirectories(StagingRoot, Staging);
		for (const FString& Name : Staging)
		{
			const FString Directory = StagingRoot / Name;
			if (IsHexName(Name.ToLower(), 32) && IsOlderThan(Files.GetTimeStamp(*Directory), Now, StaleStaging)) Remove(Directory);
		}
	}
	for (const FString& Directory : Damaged)
	{
		if (IsInstallDirectoryName(FPaths::GetCleanFilename(Directory)) && IsOlderThan(Files.GetTimeStamp(*Directory), Now, StaleDamaged))
		{
			Remove(Directory);
		}
	}
	TArray<FString> Versions;
	ListDirectories(Location.Root, Versions);
	for (const FString& Version : Versions)
	{
		// A link here points at somebody else's tree. What is behind it still
		// looks "under the root" by name, so it is never entered at all.
		if (Version.StartsWith(TEXT(".")) || IsSymlink(Location.Root / Version)) continue;
		TArray<FString> Platforms;
		ListDirectories(Location.Root / Version, Platforms);
		for (const FString& Platform : Platforms)
		{
			const FString Parent = Location.Root / Version / Platform;
			if (IsSymlink(Parent)) continue;
			TArray<FString> Installs;
			ListDirectories(Parent, Installs);
			for (const FString& Name : Installs)
			{
				if (IsInstallDirectoryName(Name) && IsOlderThan(LastUsed(Parent / Name), Now, Unused)) Remove(Parent / Name);
			}
			RemoveIfEmpty(Parent);
		}
		RemoveIfEmpty(Location.Root / Version);
	}
}

bool HoldsAllSidecars(const FString& Directory, const FString& Platform)
{
	const TArray<FString> Names = FileNames(Platform);
	if (Names.Num() != FileCount) return false;
	for (const FString& Name : Names)
	{
		if (!FPaths::FileExists(Directory / Name)) return false;
	}
	return true;
}

bool BundledSidecarsPresent()
{
	for (const FString& Directory : NeoStackSidecarPaths::BundledDirectories())
	{
		if (HoldsAllSidecars(Directory, CurrentPlatform())) return true;
	}
	return false;
}

EState State()
{
	FResolution& R = Resolution();
	const FScopeLock Guard(&R.Lock);
#if WITH_DEV_AUTOMATION_TESTS
	if (R.TestState.IsSet()) return R.TestState.GetValue();
#endif
	return R.State;
}

FString ActiveDirectory()
{
	FResolution& R = Resolution();
	const FScopeLock Guard(&R.Lock);
#if WITH_DEV_AUTOMATION_TESTS
	if (R.TestState.IsSet()) return R.TestState.GetValue() == EState::Ready ? R.TestDirectory : FString();
#endif
	return R.State == EState::Ready ? R.Directory : FString();
}

void RefreshAsync()
{
	check(IsInGameThread());
	if (BundledSidecarsPresent())
	{
		SetResolved(EState::NotNeeded, FString());
		return;
	}
	FResolution& R = Resolution();
	{
		const FScopeLock Guard(&R.Lock);
		if (R.bScanRunning) return;
		R.bScanRunning = true;
		R.bCancel = false;
		// A module that shut down and started again in one process (Live
		// Coding, disable then enable) notifies again.
		if (!R.Alive.IsValid()) R.Alive = MakeShared<int32>(0);
	}
	if (!R.HeartbeatTicker.IsValid())
	{
		// Six hours against a thirty-day limit. The write is one small file.
		R.HeartbeatTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
		{
			Async(EAsyncExecution::ThreadPool, [] { Heartbeat(); });
			return true;
		}), 6.0f * 60.0f * 60.0f);
	}
	const FLocation Location = DefaultLocation();
	R.Scan = Async(EAsyncExecution::ThreadPool, [Location]()
	{
		FResolution& Owner = Resolution();
		const FScan Scan = ScanInstalled(Location, [&Owner]() { return Owner.bCancel.load(); });
		if (!Owner.bCancel)
		{
			if (!Scan.Directory.IsEmpty()) TouchLastUsed(Scan.Directory);
			CollectGarbage(Location, Scan.Directory, Scan.Damaged, FDateTime::UtcNow());
		}
		{
			const FScopeLock Guard(&Owner.Lock);
			Owner.bScanRunning = false;
		}
		if (!Owner.bCancel)
		{
			SetResolved(!Scan.Directory.IsEmpty() ? EState::Ready : Scan.Damaged.Num() > 0 ? EState::Damaged : EState::Missing,
				Scan.Directory);
		}
	});
}

void Adopt(const FString& Directory)
{
	SetResolved(EState::Ready, Directory);
}

void Heartbeat()
{
	const FString Directory = ActiveDirectory();
	if (!Directory.IsEmpty() && FPaths::DirectoryExists(Directory)) TouchLastUsed(Directory);
}

FSimpleMulticastDelegate& OnStateChanged()
{
	return Resolution().Changed;
}

void Shutdown()
{
	FResolution& R = Resolution();
	R.bCancel = true;
	if (R.HeartbeatTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(R.HeartbeatTicker);
	R.HeartbeatTicker.Reset();
	if (R.Scan.IsValid()) R.Scan.Wait();
	{
		const FScopeLock Guard(&R.Lock);
		R.Alive.Reset();
	}
	// Listeners remove themselves. Clearing them here would leave a module
	// that starts again in the same process with nobody to tell.
}

#if WITH_DEV_AUTOMATION_TESTS
void SetResolutionForTest(TOptional<EState> State, const FString& Directory)
{
	FResolution& R = Resolution();
	const FScopeLock Guard(&R.Lock);
	R.TestState = State;
	R.TestDirectory = Directory;
}
#endif
}
