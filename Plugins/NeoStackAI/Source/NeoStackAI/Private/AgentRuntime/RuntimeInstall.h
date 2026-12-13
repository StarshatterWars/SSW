// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeBundle.h"

// Downloads and verifies the runtime for a source install
// (docs/runtime-install.md). Nothing the server says is trusted: the manifest
// is authenticated first, then every file is checked against it, then the
// bridge has to actually start. A directory is published with one rename,
// only after all of that, and its token is written last, so a crash at any
// point leaves nothing a resolver would admit.
//
// No user-facing text lives here. Failures are codes; the UI owns the words.
namespace NeoStackRuntimeInstall
{
enum class EFailure : uint8
{
	None,
	Cancelled,
	/** No connection, DNS or TLS failure: the engine does not tell them apart.
	 *  Also a gateway that is neither HTTPS nor loopback, which is never
	 *  asked at all (Detail "insecure_gateway"). */
	Offline,
	Timeout,
	/** Any HTTP status without a meaning of its own; see FResult::HttpStatus. */
	Http,
	/** No runtime for this version, platform and channel. A local or dev
	 *  build lands here and should be pointed at the path override. */
	NotPublished,
	/** The version was withdrawn: update the plugin, do not retry. */
	Revoked,
	/** Signature, schema or shape. See FResult::Detail. */
	BadManifest,
	WrongVersion,
	WrongPlatform,
	/** A downloaded file is not the one the manifest signed. */
	FileMismatch,
	/** The files verified but an executable would not start: antivirus, a
	 *  quarantine attribute, a missing loader or an application policy. */
	BlockedBySystem,
	DiskFull,
	/** The install root cannot be created, written or published into. */
	Unwritable,
	UnsupportedPlatform,
};
/** Stable lowercase codes for telemetry and logs. Never shown to a user. */
const TCHAR* FailureCode(EFailure Failure);

struct FHttpOutcome
{
	/** An HTTP response arrived, whatever its status. */
	bool bResponded = false;
	int32 Status = 0;
	bool bTimedOut = false;
	bool bCancelled = false;
	/** The body exceeded the caller's bound and was cut off. */
	bool bTooLarge = false;
	/** The destination could not be created or written. */
	bool bWriteFailed = false;
	/** GetText only. */
	FString Body;
	/** The `code` of a JSON error body, when there was one. */
	FString ErrorCode;
};

/** Everything the transaction needs from outside itself. Tests supply all of
 *  it; production is MakeDefaultHost(). Called on the worker that runs
 *  Execute. OnBytes may be called from another thread. */
struct FHost
{
	TFunction<FHttpOutcome(const FString& Url, int32 MaxBytes, TFunctionRef<bool()> IsCancelled)> GetText;
	/** Streams to a NEW file at Destination; never replaces one. */
	TFunction<FHttpOutcome(const FString& Url, const FString& Destination, int64 MaxBytes,
		TFunctionRef<bool()> IsCancelled, TFunctionRef<void(int64)> OnBytes)> Download;
	/** True when both executables start and identify themselves. A host the
	 *  system blocks is as useless as a bridge it blocks. */
	TFunction<bool(const FString& HostPath, const FString& BridgePath)> ProbeExecutables;
	/** Free bytes on the volume holding Directory; negative when unknown. */
	TFunction<int64(const FString& Directory)> FreeDiskBytes;
};
FHost MakeDefaultHost();

struct FInput
{
	/** Gateway origin, no trailing slash. */
	FString GatewayUrl;
	/** Release channel; "stable" unless NEOSTACK_RUNTIME_CHANNEL says otherwise. */
	FString Channel = TEXT("stable");
	NeoStackRuntimeBundle::FLocation Location;
};
/** Game thread. Gateway, channel and location for this process. */
FInput DefaultInput();

struct FProgress
{
	int64 BytesDone = 0;
	int64 BytesTotal = 0;
};

struct FResult
{
	EFailure Failure = EFailure::None;
	int32 HttpStatus = 0;
	/** Machine-readable refinement of Failure, for logs and telemetry. */
	FString Detail;
	/** The published directory on success. */
	FString Directory;
	NeoStackRuntimeBundle::FManifest Manifest;

	bool Succeeded() const { return Failure == EFailure::None; }
};

/**
 * Synchronous, worker-only: never call from the game thread or a Slate
 * binding. Cancellation is honoured up to the publishing rename; after it the
 * result is a success, because the directory exists and verifies. OnProgress
 * may be called from another thread.
 */
FResult Execute(const FInput& Input, const FHost& Host, TFunctionRef<bool()> IsCancelled,
	TFunctionRef<void(const FProgress&)> OnProgress);

#if WITH_DEV_AUTOMATION_TESTS
enum class ECheckpoint : uint8
{
	ManifestVerified,
	StagingCreated,
	FileDownloaded,
	FilesVerified,
	BeforePublish,
	AfterPublish,
};
/** Returning false simulates an interruption at a known seam. */
FResult ExecuteForTest(const FInput& Input, const FHost& Host, TFunctionRef<bool()> IsCancelled,
	TFunctionRef<void(const FProgress&)> OnProgress, TFunctionRef<bool(ECheckpoint)> Continue);
#endif
}
