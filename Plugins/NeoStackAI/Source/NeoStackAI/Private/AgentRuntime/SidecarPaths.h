// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

// Binary plugin cells ship the sidecars in Binaries/<Platform>. A source
// install may carry the same files under
// Source/ThirdParty/NeoStackConnect/bin/<Platform>. Fab refuses executables in
// a source zip, so a Fab install carries neither and downloads a verified
// runtime instead (AgentRuntime/RuntimeBundle.h). Order of preference:
// Binaries, ThirdParty, then the downloaded runtime, so a bundled file always
// wins and a plugin that bundles its sidecars never downloads anything.
namespace NeoStackSidecarPaths
{
// Absolute sidecar directories inside the plugin, most preferred first. Empty
// when NEOSTACK_RUNTIME_IGNORE_BUNDLED=1, which exists to exercise the
// download path from a build that bundles its sidecars.
TArray<FString> BundledDirectories();
// BundledDirectories(), then the verified downloaded runtime when there is one.
TArray<FString> CandidateDirectories();
// The first candidate that holds FileName, or empty when none does.
FString FindBundledFile(const TCHAR* FileName);
// The candidate that holds the Connect catalog, else the first candidate.
FString ConnectBundleDirectory();
// The desktop app's global state directory; this must match the desktop's
// default state path exactly or the shared catalog forks.
// NEOSTACK_DESKTOP_STATE_DIR overrides it. Empty when unresolvable.
FString DesktopSharedStateRoot();
}
