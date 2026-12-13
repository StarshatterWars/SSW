// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "NativeChat/NativeChatBackgroundJobs.h"

namespace NeoStackClientReadiness
{
struct FLocalDiscoveryInputs;
class IClientDiscoveryIO;
enum class EClient : uint8 { Claude, Codex, Copilot, Antigravity };
enum class ESurface : uint8 { Desktop, CLI };
enum class EEnvironment : uint8 { Windows, Mac, Linux, WSL, Remote, Unknown };
enum class ECandidateSource : uint8 { ExplicitPath, StandardLocation, CommandSearchPath, AppRegistration, InstalledPackage, Unknown };
enum class EFileEvidence : uint8 { Unknown, Found, NotFound };
enum class EVersionEvidence : uint8 { Unknown, Observed };
enum class EAuthEvidence : uint8 { Unknown, SignedOut, SignedIn, NotRequired };
enum class ERegistrationEvidence : uint8 { Unknown, Missing, Configured, NeedsHostConfirmation };
enum class EConnectionEvidence : uint8 { Unknown, Unreachable, Reachable, VerifiedProject };
enum class EStatus : uint8 { NotChecked, Checking, Complete, InvalidInput, UnsupportedEnvironment, NoCandidates, Cancelled, TimedOut, Unavailable };
enum class EReason : uint8 { None, InvalidIdentity, TooManyCandidates, InvalidCandidate, EnvironmentNotLocal, NoMatchingCandidates, Cancelled, DeadlineExceeded, WorkerUnavailable, DiscoveryIncomplete, AutomaticDiscoveryUnsupported, CandidateNotExecutable };

inline constexpr int32 MaxCandidates = 48;
inline constexpr int32 MaxPathCharacters = 4096;
inline constexpr double CheckTimeoutSeconds = 15.0;

// Caller captures identity and paths before submission. CanonicalProject is an
// absolute, normalized project directory; this layer never reads settings,
// environment variables, credentials, or the project discovery file.
struct FKey
{
	EClient Client = EClient::Claude;
	ESurface Surface = ESurface::Desktop;
	EEnvironment Environment = EEnvironment::Unknown;
	FString CanonicalProject;
	uint64 ConfigurationRevision = 0;
	bool operator==(const FKey& Other) const;
};

// One exact executable file, not a directory or recursive search root. The
// caller supplies known app paths separately from CLI resolution candidates.
// CommandSearchPath is CLI-only; a CLI candidate can never establish desktop presence.
struct FCandidate
{
	EClient Client = EClient::Claude;
	ESurface Surface = ESurface::Desktop;
	ECandidateSource Source = ECandidateSource::Unknown;
	FString ExecutablePath;
	bool operator==(const FCandidate& Other) const;
};
struct FInput
{
	FKey Key;
	TArray<FCandidate> Candidates;
	bool operator==(const FInput& Other) const;
};
struct FInstallationEvidence
{
	EFileEvidence State = EFileEvidence::Unknown;
	FString ExecutablePath;
	ECandidateSource Source = ECandidateSource::Unknown;
	int32 CheckedCandidates = 0;
};
struct FVersionEvidence
{
	EVersionEvidence State = EVersionEvidence::Unknown;
	FString Version;
};
struct FSnapshot
{
	FKey Key;
	uint64 Generation = 0;
	EStatus Status = EStatus::NotChecked;
	EReason Reason = EReason::None;
	FInstallationEvidence Installation;
	FVersionEvidence Version;
	EAuthEvidence Authentication = EAuthEvidence::Unknown;
	ERegistrationEvidence Registration = ERegistrationEvidence::Unknown;
	EConnectionEvidence Connection = EConnectionEvidence::Unknown;
	// Set only after a completed file check. An observation is not a live lease.
	TOptional<FDateTime> ObservedAtUtc;
};

EEnvironment CurrentEnvironment();
// Bounded shape validation does no IO. Unknown/WSL/remote environments have a
// distinct unsupported outcome, rather than claiming an application is absent.
EReason ValidateInput(const FInput& Input);
FText DescribeReason(EReason Reason);

// Injectable file predicate is called at most MaxCandidates times per check,
// off-thread by FOperation. It must not launch processes or read config, must
// own its captures, and must not reenter the owner. Individual OS file lookups
// cannot be forcibly interrupted; cancellation is checked around each lookup.
using FFileLookup = TFunction<bool(const FString&)>;
FSnapshot DiscoverFiles(const FInput& Input, TFunctionRef<bool()> IsCancelled,
	const FFileLookup& FileExists = FFileLookup());

// Game-thread operation owner, independent of widgets. Closing/resetting never
// joins a worker. The module must drain Jobs before unloading this code.
class FOperation
{
public:
	~FOperation() { Shutdown(); }
	// True if accepted and changed; invalid input clears prior eligibility and
	// exposes InvalidInput without retaining/copying an oversized input.
	bool SetInput(const FInput& Input);
	bool Start(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, double Now,
		FFileLookup FileExists = FFileLookup());
	// Captured inputs participate in generation identity. Changed captures cancel
	// the prior operation; a duplicate start while the same capture is pending is
	// refused. Default IO discovers only bounded local candidates off-thread.
	bool StartDiscovery(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, double Now,
		const FLocalDiscoveryInputs& Inputs,
		TSharedPtr<IClientDiscoveryIO, ESPMode::ThreadSafe> IO = {});
	// Call while pending, using the same monotonic clock as Start. Deadline wins
	// over late completion; no completion may revive a cancelled input generation.
	bool Poll(double Now);
	void Cancel();
	void Shutdown();
	bool IsPending() const { return Snapshot.Status == EStatus::Checking; }
	bool HasCompletion() const { return IsPending() && Future.IsValid() && Future.IsReady(); }
	const FSnapshot& GetSnapshot() const { return Snapshot; }
private:
	void Reset(EStatus Status, EReason Reason);
	NeoStackNativeChat::FBackgroundJobScope Scope;
	TFuture<TOptional<FSnapshot>> Future;
	FInput Input;
	TSharedPtr<const FLocalDiscoveryInputs> DiscoveryInputs;
	FSnapshot Snapshot;
	uint64 Generation = 0, SubmittedGeneration = 0;
	double Deadline = 0;
	bool bHasInput = false, bStopped = false;
};
}
