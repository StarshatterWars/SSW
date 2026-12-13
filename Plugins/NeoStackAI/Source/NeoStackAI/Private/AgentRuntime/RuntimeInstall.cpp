// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeInstall.h"

#include "Auth/SignedToken.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoTelemetry.h"

#if PLATFORM_MAC || PLATFORM_LINUX
#include <sys/stat.h>
#endif

namespace NeoStackRuntimeInstall
{
namespace Bundle = NeoStackRuntimeBundle;

namespace
{
	constexpr int32 MaxManifestResponseBytes = 64 * 1024;
	/** Room for the staged files and the published copy's rename target. */
	constexpr int64 DiskHeadroomBytes = 16ll * 1024 * 1024;

	bool IsSymlink(const FString& Path)
	{
		return FPlatformFileManager::Get().GetPlatformFile().IsSymlink(*Path) == ESymlinkResult::Symlink;
	}

	FString RuntimeUrl(const FInput& Input, const FString& FileName, const FString& ManifestId)
	{
		FString Url = FString::Printf(TEXT("%s/plugin/runtime/%s/%s"), *Input.GatewayUrl,
			*FGenericPlatformHttp::UrlEncode(Input.Location.Version), *Input.Location.Platform);
		// FileName is one of the compiled names, never text from a server.
		if (!FileName.IsEmpty()) Url += TEXT("/") + FileName;
		Url += TEXT("?channel=") + FGenericPlatformHttp::UrlEncode(Input.Channel);
		if (!ManifestId.IsEmpty()) Url += TEXT("&m=") + ManifestId;
		return Url;
	}

	FResult Fail(EFailure Failure, const FString& Detail = FString(), int32 HttpStatus = 0)
	{
		FResult Result;
		Result.Failure = Failure;
		Result.Detail = Detail;
		Result.HttpStatus = HttpStatus;
		return Result;
	}

	/** A transport outcome that is not a plain 200, as a failure. */
	FResult FailFromHttp(const FHttpOutcome& Outcome)
	{
		if (Outcome.bCancelled) return Fail(EFailure::Cancelled);
		if (Outcome.bTimedOut) return Fail(EFailure::Timeout);
		if (!Outcome.bResponded) return Fail(EFailure::Offline);
		// "Registered but the object is gone" is ours to fix. Calling it
		// unpublished would send a paying user to the developer override.
		if (Outcome.Status == 404 && Outcome.ErrorCode != TEXT("object_missing")) return Fail(EFailure::NotPublished, Outcome.ErrorCode, 404);
		if (Outcome.Status == 410) return Fail(EFailure::Revoked, Outcome.ErrorCode, 410);
		return Fail(EFailure::Http, Outcome.ErrorCode, Outcome.Status);
	}

	EFailure FailureFromManifest(Bundle::EManifestVerify Verify)
	{
		switch (Verify)
		{
		case Bundle::EManifestVerify::WrongVersion: return EFailure::WrongVersion;
		case Bundle::EManifestVerify::WrongPlatform: return EFailure::WrongPlatform;
		default: return EFailure::BadManifest;
		}
	}

	bool MakeExecutable(const FString& Path)
	{
#if PLATFORM_MAC || PLATFORM_LINUX
		// IPlatformFile has no permission setter on every supported engine.
		return chmod(TCHAR_TO_UTF8(*Path), 0755) == 0;
#else
		return true;
#endif
	}

	/** Removes a staging directory this run created, and nothing else. */
	void RemoveStaging(const FString& Staging, const FString& StagingRoot)
	{
		if (Staging.IsEmpty() || !FPaths::IsUnderDirectory(Staging, StagingRoot)
			|| FPaths::GetCleanFilename(Staging).Len() != 32 || IsSymlink(Staging))
		{
			return;
		}
		IFileManager::Get().DeleteDirectory(*Staging, /*RequireExists*/ false, /*Tree*/ true);
	}

	FResult Run(const FInput& Input, const FHost& Host, TFunctionRef<bool()> IsCancelled,
		TFunctionRef<void(const FProgress&)> OnProgress, TFunctionRef<bool(uint8)> Continue)
	{
		const Bundle::FLocation& Location = Input.Location;
		const TArray<FString> Names = Bundle::FileNames(Location.Platform);
		if (Names.Num() != Bundle::FileCount) return Fail(EFailure::UnsupportedPlatform);
		if (Input.GatewayUrl.IsEmpty() || !Location.IsUsable() || FPaths::IsRelative(Location.Root))
		{
			return Fail(EFailure::Unwritable, TEXT("no_root"));
		}
		// The signature decides what may run. It does not stop a network from
		// watching or breaking the request, so executables travel over HTTPS,
		// or over loopback for local testing, and nothing else.
		if (!FNeoTelemetry::IsSafeEndpointUrl(Input.GatewayUrl)) return Fail(EFailure::Offline, TEXT("insecure_gateway"));
		const FString StagingRoot = Location.StagingRoot();
		IFileManager& Files = IFileManager::Get();

		// A pending release can be republished between the manifest request
		// and a file request; the gateway then answers manifest_changed and
		// the whole attempt starts again, once.
		for (int32 Attempt = 0; Attempt < 2; ++Attempt)
		{
			if (IsCancelled()) return Fail(EFailure::Cancelled);
			const FHttpOutcome ManifestResponse = Host.GetText(RuntimeUrl(Input, FString(), FString()),
				MaxManifestResponseBytes, IsCancelled);
			if (!ManifestResponse.bResponded || ManifestResponse.Status != 200 || ManifestResponse.bTooLarge)
			{
				return ManifestResponse.bTooLarge && ManifestResponse.Status == 200
					? Fail(EFailure::BadManifest, TEXT("response_too_large")) : FailFromHttp(ManifestResponse);
			}
			FString Token;
			{
				const FTCHARToUTF8 Utf8(*ManifestResponse.Body, ManifestResponse.Body.Len());
				TArray<uint8> Bytes;
				Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
				const TSharedPtr<FJsonObject> Body = NeoStackSignedToken::ParsePayload(Bytes);
				if (!Body.IsValid() || !Body->TryGetStringField(TEXT("token"), Token) || Token.IsEmpty())
				{
					return Fail(EFailure::BadManifest, TEXT("no_token"));
				}
			}
			Bundle::FManifest Manifest;
			const Bundle::EManifestVerify Verify = Bundle::VerifyManifestToken(Token, Location.Version, Location.Platform, Manifest);
			if (Verify != Bundle::EManifestVerify::Ok)
			{
				return Fail(FailureFromManifest(Verify), Bundle::ManifestVerifyName(Verify));
			}
			if (!Continue(0)) return Fail(EFailure::Cancelled, TEXT("interrupted"));

			// From here on a staging directory exists; every exit but an
			// interruption or success removes it.
			if (IsSymlink(Location.Root) || IsSymlink(StagingRoot)) return Fail(EFailure::Unwritable, TEXT("linked_root"));
			const FString Staging = StagingRoot / FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
			if (!Files.MakeDirectory(*Staging, /*Tree*/ true) || IsSymlink(Location.Root) || IsSymlink(StagingRoot))
			{
				RemoveStaging(Staging, StagingRoot);
				return Fail(EFailure::Unwritable, TEXT("staging"));
			}
			const int64 Free = Host.FreeDiskBytes ? Host.FreeDiskBytes(Staging) : -1;
			if (Free >= 0 && Free < Manifest.TotalBytes() + DiskHeadroomBytes)
			{
				RemoveStaging(Staging, StagingRoot);
				return Fail(EFailure::DiskFull);
			}
			auto Abandon = [&](FResult Result)
			{
				RemoveStaging(Staging, StagingRoot);
				return Result;
			};
			if (!Continue(1)) return Fail(EFailure::Cancelled, TEXT("interrupted"));

			FProgress Progress;
			Progress.BytesTotal = Manifest.TotalBytes();
			OnProgress(Progress);
			bool bRestart = false;
			int64 Completed = 0;
			for (const Bundle::FManifestFile& File : Manifest.Files)
			{
				if (IsCancelled()) return Abandon(Fail(EFailure::Cancelled));
				const FString Destination = Staging / File.Name;
				const FHttpOutcome Outcome = Host.Download(RuntimeUrl(Input, File.Name, Manifest.ShortId()), Destination,
					File.SizeBytes, IsCancelled, [&](int64 Bytes)
					{
						FProgress Now;
						Now.BytesTotal = Progress.BytesTotal;
						Now.BytesDone = FMath::Min(Completed + Bytes, Progress.BytesTotal);
						OnProgress(Now);
					});
				if (Outcome.bResponded && Outcome.Status == 409 && Outcome.ErrorCode == TEXT("manifest_changed") && Attempt == 0)
				{
					bRestart = true;
					break;
				}
				if (Outcome.bWriteFailed && !Outcome.bCancelled)
				{
					const int64 Left = Host.FreeDiskBytes ? Host.FreeDiskBytes(Staging) : -1;
					return Abandon(Fail(Left >= 0 && Left < File.SizeBytes ? EFailure::DiskFull : EFailure::Unwritable, TEXT("write:") + File.Name));
				}
				if (Outcome.bTooLarge && Outcome.Status == 200) return Abandon(Fail(EFailure::FileMismatch, TEXT("too_large:") + File.Name));
				if (!Outcome.bResponded || Outcome.Status != 200 || Outcome.bCancelled || Outcome.bTimedOut)
				{
					return Abandon(FailFromHttp(Outcome));
				}
				if (Files.FileSize(*Destination) != File.SizeBytes) return Abandon(Fail(EFailure::FileMismatch, TEXT("size:") + File.Name));
				Completed += File.SizeBytes;
				if (!Continue(2)) return Fail(EFailure::Cancelled, TEXT("interrupted"));
			}
			if (bRestart)
			{
				RemoveStaging(Staging, StagingRoot);
				continue;
			}

			switch (Bundle::VerifyFiles(Staging, Manifest, IsCancelled))
			{
			case Bundle::EDirectoryVerify::Ok: break;
			case Bundle::EDirectoryVerify::Cancelled: return Abandon(Fail(EFailure::Cancelled));
			case Bundle::EDirectoryVerify::CrossLink: return Abandon(Fail(EFailure::BadManifest, TEXT("cross_link")));
			case Bundle::EDirectoryVerify::NotNative: return Abandon(Fail(EFailure::FileMismatch, TEXT("not_native")));
			default: return Abandon(Fail(EFailure::FileMismatch, TEXT("hash")));
			}
			if (!Continue(3)) return Fail(EFailure::Cancelled, TEXT("interrupted"));

			for (int32 Index = 0; Index < 2; ++Index)
			{
				if (!MakeExecutable(Staging / Manifest.Files[Index].Name)) return Abandon(Fail(EFailure::Unwritable, TEXT("chmod")));
			}
			// Verified bytes that will not run are worth nothing: antivirus,
			// quarantine and loader problems all surface here, by name.
			if (Host.ProbeExecutables && !Host.ProbeExecutables(Staging / Manifest.Files[0].Name, Staging / Manifest.Files[1].Name))
			{
				return Abandon(Fail(IsCancelled() ? EFailure::Cancelled : EFailure::BlockedBySystem));
			}
			if (IsCancelled()) return Abandon(Fail(EFailure::Cancelled));

			// The token goes in last: a directory without one is never admitted.
			if (!FFileHelper::SaveStringToFile(Token, *(Staging / TEXT("manifest.token")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				return Abandon(Fail(EFailure::Unwritable, TEXT("token")));
			}
			Bundle::TouchLastUsed(Staging);
			if (!Continue(4)) return Fail(EFailure::Cancelled, TEXT("interrupted"));
			// The last point a cancel can still be honoured.
			if (IsCancelled()) return Abandon(Fail(EFailure::Cancelled));

			const FString Parent = Location.PlatformDirectory();
			const FString Final = Parent / (Manifest.ShortId() + TEXT("-") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8).ToLower());
			if (!Files.MakeDirectory(*Parent, true) || IsSymlink(Location.Root / Location.Version) || IsSymlink(Parent))
			{
				return Abandon(Fail(EFailure::Unwritable, TEXT("publish")));
			}
			// An on-access scanner may still hold the executables it has just
			// seen written; a directory rename fails while it does. That is a
			// matter of moments, not a reason to fail an install.
			bool bPublished = false;
			for (int32 Try = 0; Try < 10 && !bPublished; ++Try)
			{
				if (Try > 0) FPlatformProcess::Sleep(0.25f);
				// Another editor's cleanup removes version and platform
				// directories it finds empty, and this one is empty until the
				// rename lands. Make it again on every attempt.
				Files.MakeDirectory(*Parent, true);
				bPublished = FPlatformFileManager::Get().GetPlatformFile().MoveFile(*Final, *Staging);
			}
			if (!bPublished) return Abandon(Fail(EFailure::Unwritable, TEXT("publish")));
			// Published: a cancel that arrives now is too late to honour.
			Continue(5);
			FResult Result;
			Result.Directory = Final;
			Result.Manifest = MoveTemp(Manifest);
			UE_LOG(LogNeoStackAI, Log, TEXT("[NSAI] Installed runtime %s for %s %s into %s"),
				*Result.Manifest.ShortId(), *Location.Version, *Location.Platform, *Final);
			return Result;
		}
		return Fail(EFailure::Http, TEXT("manifest_changed"), 409);
	}
}

const TCHAR* FailureCode(EFailure Failure)
{
	switch (Failure)
	{
	case EFailure::None: return TEXT("none");
	case EFailure::Cancelled: return TEXT("cancelled");
	case EFailure::Offline: return TEXT("offline");
	case EFailure::Timeout: return TEXT("timeout");
	case EFailure::Http: return TEXT("http");
	case EFailure::NotPublished: return TEXT("not_published");
	case EFailure::Revoked: return TEXT("runtime_revoked");
	case EFailure::BadManifest: return TEXT("bad_manifest");
	case EFailure::WrongVersion: return TEXT("wrong_version");
	case EFailure::WrongPlatform: return TEXT("wrong_platform");
	case EFailure::FileMismatch: return TEXT("file_mismatch");
	case EFailure::BlockedBySystem: return TEXT("blocked_by_system");
	case EFailure::DiskFull: return TEXT("disk_full");
	case EFailure::Unwritable: return TEXT("unwritable");
	case EFailure::UnsupportedPlatform: return TEXT("unsupported_platform");
	}
	return TEXT("unknown");
}

FInput DefaultInput()
{
	FInput Input;
	Input.GatewayUrl = FNeoGatewayClient::GatewayUrl();
	while (Input.GatewayUrl.EndsWith(TEXT("/"))) Input.GatewayUrl.LeftChopInline(1);
	// Testers on an internal build reach its runtime by naming the channel;
	// nothing else ever leaves stable, which is where Fab installs live.
	const FString Channel = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_RUNTIME_CHANNEL")).TrimStartAndEnd().ToLower();
	if (!Channel.IsEmpty()) Input.Channel = Channel;
	Input.Location = Bundle::DefaultLocation();
	return Input;
}

FResult Execute(const FInput& Input, const FHost& Host, TFunctionRef<bool()> IsCancelled,
	TFunctionRef<void(const FProgress&)> OnProgress)
{
	return Run(Input, Host, IsCancelled, OnProgress, [](uint8) { return true; });
}

#if WITH_DEV_AUTOMATION_TESTS
FResult ExecuteForTest(const FInput& Input, const FHost& Host, TFunctionRef<bool()> IsCancelled,
	TFunctionRef<void(const FProgress&)> OnProgress, TFunctionRef<bool(ECheckpoint)> Continue)
{
	return Run(Input, Host, IsCancelled, OnProgress, [&](uint8 Stage) { return Continue(static_cast<ECheckpoint>(Stage)); });
}
#endif
}
