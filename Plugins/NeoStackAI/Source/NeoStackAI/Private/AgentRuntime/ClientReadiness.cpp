// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ClientReadiness.h"
#include "AgentRuntime/ClientCandidateDiscovery.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#define LOCTEXT_NAMESPACE "NeoStack.ClientReadiness"

namespace NeoStackClientReadiness
{
namespace
{
bool IsClient(EClient Client) { return Client >= EClient::Claude && Client <= EClient::Antigravity; }
bool IsSurface(ESurface Surface) { return Surface == ESurface::Desktop || Surface == ESurface::CLI; }
bool IsAbsolutePath(const FString& Path)
{
	if (Path.IsEmpty() || Path.Len() > MaxPathCharacters || FPaths::IsRelative(Path)) return false;
	for (TCHAR Character : Path) if (Character < 32 || Character == 127) return false;
	return true;
}
bool Matches(const FCandidate& Candidate, const FKey& Key)
{
	return Candidate.Client == Key.Client && Candidate.Surface == Key.Surface;
}
bool HasCandidates(const FInput& Input)
{
	for (const FCandidate& Candidate : Input.Candidates) if (Matches(Candidate, Input.Key)) return true;
	return false;
}
}

bool FKey::operator==(const FKey& Other) const
{
	return Client == Other.Client && Surface == Other.Surface && Environment == Other.Environment
		&& ConfigurationRevision == Other.ConfigurationRevision
		&& CanonicalProject.Equals(Other.CanonicalProject, ESearchCase::CaseSensitive);
}
bool FCandidate::operator==(const FCandidate& Other) const
{
	return Client == Other.Client && Surface == Other.Surface && Source == Other.Source
		&& ExecutablePath.Equals(Other.ExecutablePath, ESearchCase::CaseSensitive);
}
bool FInput::operator==(const FInput& Other) const { return Key == Other.Key && Candidates == Other.Candidates; }
EEnvironment CurrentEnvironment()
{
#if PLATFORM_WINDOWS
	return EEnvironment::Windows;
#elif PLATFORM_MAC
	return EEnvironment::Mac;
#elif PLATFORM_LINUX
	return EEnvironment::Linux;
#else
	return EEnvironment::Unknown;
#endif
}
EReason ValidateInput(const FInput& Input)
{
	if (!IsClient(Input.Key.Client) || !IsSurface(Input.Key.Surface)
		|| Input.Key.Environment > EEnvironment::Unknown || !IsAbsolutePath(Input.Key.CanonicalProject))
		return EReason::InvalidIdentity;
	if (Input.Candidates.Num() > MaxCandidates) return EReason::TooManyCandidates;
	for (const FCandidate& Candidate : Input.Candidates)
	{
		if (!IsClient(Candidate.Client) || !IsSurface(Candidate.Surface)
			|| Candidate.Source > ECandidateSource::InstalledPackage || !IsAbsolutePath(Candidate.ExecutablePath)
			|| (Candidate.Surface == ESurface::Desktop && Candidate.Source == ECandidateSource::CommandSearchPath))
			return EReason::InvalidCandidate;
	}
	return EReason::None;
}
FText DescribeReason(EReason Reason)
{
	switch (Reason)
	{
	case EReason::InvalidIdentity: return LOCTEXT("Client76384a9346", "Choose a supported client surface and an absolute project directory.");
	case EReason::TooManyCandidates: return LOCTEXT("Clientae9db0cdfb", "Too many executable candidates were supplied; the local check was not started.");
	case EReason::InvalidCandidate: return LOCTEXT("Client1a55a7f446", "An executable candidate has an invalid path, source, or client surface.");
	case EReason::EnvironmentNotLocal: return LOCTEXT("Client8f54efaca1", "This editor cannot inspect files in the selected execution environment.");
	case EReason::NoMatchingCandidates: return LOCTEXT("Client13244e03bb", "No executable locations were supplied for this client surface. Its installation is unknown.");
	case EReason::Cancelled: return LOCTEXT("Client52b1204437", "Local check cancelled.");
	case EReason::DeadlineExceeded: return LOCTEXT("Client9b53d47853", "Local check timed out. A filesystem lookup may still be finishing.");
	case EReason::WorkerUnavailable: return LOCTEXT("Client1ad49e3064", "Local check was cancelled or the worker queue is unavailable. Try again.");
	case EReason::DiscoveryIncomplete: return LOCTEXT("Client7249979b53", "The local check could not inspect every bounded candidate. Choose the app executable with Browse, or try again.");
	case EReason::AutomaticDiscoveryUnsupported: return LOCTEXT("Clientbab7728fb7", "Automatic discovery is not available for this app surface on this platform. Choose its executable with Browse.");
	case EReason::CandidateNotExecutable: return LOCTEXT("Client2b71f6076c", "A file was found, but it is not a supported executable for this app surface. Choose the desktop application or CLI launcher with Browse.");
	default: return FText();
	}
}
FSnapshot DiscoverFiles(const FInput& Input, TFunctionRef<bool()> IsCancelled, const FFileLookup& FileExists)
{
	FSnapshot Result;
	Result.Reason = ValidateInput(Input);
	if (Result.Reason != EReason::None) { Result.Status = EStatus::InvalidInput; return Result; }
	Result.Key = Input.Key;
	if (CurrentEnvironment() == EEnvironment::Unknown || Input.Key.Environment != CurrentEnvironment())
	{ Result.Status = EStatus::UnsupportedEnvironment; Result.Reason = EReason::EnvironmentNotLocal; return Result; }
	if (!HasCandidates(Input))
	{ Result.Status = EStatus::NoCandidates; Result.Reason = EReason::NoMatchingCandidates; return Result; }
	for (const FCandidate& Candidate : Input.Candidates)
	{
		if (IsCancelled()) { Result.Status = EStatus::Cancelled; Result.Reason = EReason::Cancelled; return Result; }
		if (!Matches(Candidate, Input.Key)) continue;
		const bool Found = FileExists ? FileExists(Candidate.ExecutablePath) : IFileManager::Get().FileExists(*Candidate.ExecutablePath);
		++Result.Installation.CheckedCandidates;
		if (IsCancelled()) { Result.Status = EStatus::Cancelled; Result.Reason = EReason::Cancelled; return Result; }
		if (Found)
		{
			Result.Installation.State = EFileEvidence::Found;
			Result.Installation.ExecutablePath = Candidate.ExecutablePath;
			Result.Installation.Source = Candidate.Source;
			break;
		}
	}
	if (Result.Installation.State != EFileEvidence::Found) Result.Installation.State = EFileEvidence::NotFound;
	Result.ObservedAtUtc = FDateTime::UtcNow();
	Result.Status = EStatus::Complete;
	return Result;
}

void FOperation::Reset(EStatus Status, EReason Reason)
{
	Scope.Reset(); ++Generation; Future = {}; Deadline = 0;
	Snapshot = {}; Snapshot.Generation = Generation;
	if (bHasInput) Snapshot.Key = Input.Key;
	Snapshot.Status = Status; Snapshot.Reason = Reason;
}
bool FOperation::SetInput(const FInput& Next)
{
	check(IsInGameThread());
	if (bStopped) return false;
	const EReason Invalid = ValidateInput(Next);
	if (Invalid != EReason::None)
	{
		bHasInput = false; Input = {}; DiscoveryInputs.Reset(); Reset(EStatus::InvalidInput, Invalid); return false;
	}
	if (bHasInput && !DiscoveryInputs && Input == Next) return false;
	DiscoveryInputs.Reset();
	Input = Next; bHasInput = true; Reset(EStatus::NotChecked, EReason::None); return true;
}
bool FOperation::Start(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, double Now, FFileLookup FileExists)
{
	check(IsInGameThread());
	if (bStopped || IsPending() || !bHasInput) return false;
	if (!FMath::IsFinite(Now) || Now > TNumericLimits<double>::Max() - CheckTimeoutSeconds)
	{ Reset(EStatus::InvalidInput, EReason::InvalidIdentity); return false; }
	if (CurrentEnvironment() == EEnvironment::Unknown || Input.Key.Environment != CurrentEnvironment())
	{ Reset(EStatus::UnsupportedEnvironment, EReason::EnvironmentNotLocal); return false; }
	if (!HasCandidates(Input)) { Reset(EStatus::NoCandidates, EReason::NoMatchingCandidates); return false; }
	Reset(EStatus::Checking, EReason::None); SubmittedGeneration = Generation; Deadline = Now + CheckTimeoutSeconds;
	Future = Jobs.Submit<FSnapshot>(Scope, [OwnedInput = Input, FileExists = MoveTemp(FileExists)]
		(const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation)
	{
		return DiscoverFiles(OwnedInput, [&Cancellation] { return Cancellation.IsCancelled(); }, FileExists);
	});
	return true;
}
bool FOperation::StartDiscovery(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, double Now,
	const FLocalDiscoveryInputs& Next, TSharedPtr<IClientDiscoveryIO, ESPMode::ThreadSafe> IO)
{
	check(IsInGameThread());
	if (bStopped) return false;
	const EReason Invalid = ValidateLocalDiscoveryInputs(Next);
	if (Invalid != EReason::None)
	{
		bHasInput = false; Input = {}; DiscoveryInputs.Reset(); Reset(EStatus::InvalidInput, Invalid); return false;
	}
	const bool SameCapture = DiscoveryInputs && *DiscoveryInputs == Next;
	if (SameCapture && IsPending()) return false;
	if (!SameCapture)
	{
		DiscoveryInputs = MakeShared<FLocalDiscoveryInputs>(Next);
		Input = {}; Input.Key = Next.Key; bHasInput = true;
		Reset(EStatus::NotChecked, EReason::None);
	}
	if (!FMath::IsFinite(Now) || Now > TNumericLimits<double>::Max() - CheckTimeoutSeconds)
	{ Reset(EStatus::InvalidInput, EReason::InvalidIdentity); return false; }
	if (CurrentEnvironment() == EEnvironment::Unknown || Input.Key.Environment != CurrentEnvironment())
	{ Reset(EStatus::UnsupportedEnvironment, EReason::EnvironmentNotLocal); return false; }
	Reset(EStatus::Checking, EReason::None); SubmittedGeneration = Generation; Deadline = Now + CheckTimeoutSeconds;
	Future = Jobs.Submit<FSnapshot>(Scope, [OwnedInputs = *DiscoveryInputs, IO = MoveTemp(IO)]
		(const NeoStackNativeChat::FBackgroundJobCancellation& Cancellation)
	{
		return DiscoverLocalClient(OwnedInputs, [&Cancellation] { return Cancellation.IsCancelled(); }, IO);
	});
	return true;
}
bool FOperation::Poll(double Now)
{
	check(IsInGameThread());
	if (bStopped || !IsPending()) return false;
	if (!FMath::IsFinite(Now) || Now >= Deadline)
	{ Reset(EStatus::TimedOut, EReason::DeadlineExceeded); return true; }
	if (SubmittedGeneration != Generation) { Cancel(); return true; }
	if (!Future.IsValid() || !Future.IsReady()) return false;
	TOptional<FSnapshot> Completed = Future.Consume(); Future = {};
	if (!Completed)
	{ Reset(EStatus::Unavailable, EReason::WorkerUnavailable); return true; }
	// Defence in depth: a result may only publish for the exact owned input.
	if (!(Completed->Key == Input.Key)) { Cancel(); return true; }
	Snapshot = MoveTemp(*Completed); Snapshot.Generation = Generation;
	return true;
}
void FOperation::Cancel()
{
	check(IsInGameThread());
	if (!bStopped) Reset(EStatus::Cancelled, EReason::Cancelled);
}
void FOperation::Shutdown()
{
	check(IsInGameThread());
	if (bStopped) return;
	Cancel(); bStopped = true; bHasInput = false; Input = {}; DiscoveryInputs.Reset();
}
}

#undef LOCTEXT_NAMESPACE
