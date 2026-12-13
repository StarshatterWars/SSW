// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "AgentRuntime/ClientReadiness.h"

namespace NeoStackClientReadiness
{
inline constexpr int32 MaxCapturedPathCharacters = 32768;

// Cheap owner-thread environment capture only. No registry, package, filesystem,
// configuration, account or process queries happen in CaptureLocalDiscoveryInputs.
struct FLocalDiscoveryInputs
{
	FKey Key;
	FString UserHome, LocalAppData, RoamingAppData, ProgramFiles, ProgramFilesX86, ExecutableSearchPath;
	// Optional Browse selection. Bypasses all registration and PATH discovery.
	FString ExplicitExecutablePath;
	bool bCaptureTruncated = false;
	bool operator==(const FLocalDiscoveryInputs& Other) const;
};
FLocalDiscoveryInputs CaptureLocalDiscoveryInputs(const FKey& Key);
// Does not copy oversized captures or perform IO.
EReason ValidateLocalDiscoveryInputs(const FLocalDiscoveryInputs& Inputs);

struct FExecutableInspection
{
	bool bExists = false;
	bool bNativeExecutable = false;
	bool bGraphicalExecutable = false;
	bool bCommandScript = false;
	bool bInspectionFailed = false;
	// Only an observed Windows PE version resource; never CLI --version output.
	FString FileVersion;
};
struct FRegisteredDesktopCandidates
{
	TArray<FCandidate> Candidates;
	bool bIncomplete = false;
	bool bSupported = true;
};
// Test backend owns its captures. Implementations must bound returned arrays and
// individual work, check cancellation between OS calls, and never launch apps.
class IClientDiscoveryIO
{
public:
	virtual ~IClientDiscoveryIO() = default;
	virtual FRegisteredDesktopCandidates FindRegisteredDesktop(EClient Client, TFunctionRef<bool()> IsCancelled) = 0;
	virtual FExecutableInspection InspectExecutable(const FString& Path, TFunctionRef<bool()> IsCancelled) = 0;
};
FSnapshot DiscoverLocalClient(const FLocalDiscoveryInputs& Inputs, TFunctionRef<bool()> IsCancelled,
	const TSharedPtr<IClientDiscoveryIO, ESPMode::ThreadSafe>& IO = {});
}
