// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeBundleManifest.h"

// Where a downloaded runtime lives, and whether one can be trusted right now
// (docs/runtime-install.md).
//
//   <Root>/<pluginVersion>/<Platform>/<manifestSha12>-<guid8>/
//       the four runtime files, manifest.token, last-used
//   <Root>/.staging/<guid>/          an install in progress
//
// Root is per user, shared by every project and engine version. A directory
// counts only if its own token verifies for this exact plugin version and
// platform and every file still matches it: nothing is trusted because of
// where it sits. There is no cross-process lock. Each install publishes a
// directory of its own with one rename, every process picks the first
// directory that verifies in name order, and garbage collection removes the
// rest later.
//
// A plugin that bundles its sidecars never touches any of this.
namespace NeoStackRuntimeBundle
{
struct FLocation
{
	/** `<shared state>/runtimes/neostack-plugin`; empty when unresolvable. */
	FString Root;
	FString Version;
	FString Platform;

	bool IsUsable() const { return !Root.IsEmpty() && !Version.IsEmpty() && !Platform.IsEmpty(); }
	FString PlatformDirectory() const;
	FString StagingRoot() const;
};

/** This process's location: the shared state root, the plugin descriptor's
 *  version and the build platform. Game thread (reads the plugin manager). */
FLocation DefaultLocation();

enum class EDirectoryVerify : uint8
{
	Ok,
	NoToken,
	BadToken,
	FileMissing,
	FileMismatch,
	NotNative,
	CrossLink,
	Cancelled,
};
const TCHAR* DirectoryVerifyName(EDirectoryVerify Verify);

/**
 * Worker-only. The four files in Directory are regular files of exactly the
 * manifest's sizes and SHA-256, the executables are native for the platform,
 * and the two identity files describe the executables beside them.
 */
EDirectoryVerify VerifyFiles(const FString& Directory, const FManifest& Manifest, TFunctionRef<bool()> IsCancelled);

/** Worker-only. VerifyFiles against the directory's own manifest.token, which
 *  must itself verify for Location's version and platform. */
EDirectoryVerify VerifyDirectory(const FString& Directory, const FLocation& Location, FManifest& OutManifest,
	TFunctionRef<bool()> IsCancelled);

struct FScan
{
	/** First directory, in name order, that verified; empty when none did. */
	FString Directory;
	FManifest Manifest;
	/** Directories that exist for this version and platform but failed. */
	TArray<FString> Damaged;
};
/** Worker-only. */
FScan ScanInstalled(const FLocation& Location, TFunctionRef<bool()> IsCancelled);

/** Worker-only, best effort. Removes staging left by a crashed install after a
 *  day, damaged directories after a day, and any install no process has used
 *  for thirty days. Never removes ActiveDirectory. */
void CollectGarbage(const FLocation& Location, const FString& ActiveDirectory, const TArray<FString>& Damaged, FDateTime Now);

/** Worker-only. Marks a directory as used now, so garbage collection keeps it. */
void TouchLastUsed(const FString& Directory);

// ── Process-wide resolution ───────────────────────────────────────────────

enum class EState : uint8
{
	/** The plugin bundles its sidecars; nothing is ever downloaded. */
	NotNeeded,
	/** No verdict yet: the first scan has not finished. */
	Checking,
	Ready,
	Missing,
	/** Something is installed for this version but no longer verifies:
	 *  offer Repair, not a first install. */
	Damaged,
};

/** Directory holds all four sidecars for Platform. Any thread. */
bool HoldsAllSidecars(const FString& Directory, const FString& Platform);

/** True when one of the plugin's own directories holds the COMPLETE set. One
 *  file removed by security software leaves a bundle that cannot work; calling
 *  that "not needed" would also shut out the download that repairs it. Game
 *  thread (asks the plugin manager where the plugin is). */
bool BundledSidecarsPresent();

/** Any thread. */
EState State();
/** Any thread. The verified directory, or empty unless State() is Ready. */
FString ActiveDirectory();

/** Game thread. Starts the first scan when one is needed; later calls rescan.
 *  Does nothing when sidecars are bundled. */
void RefreshAsync();
/** Any thread. An install just verified and published Directory: use it now. */
void Adopt(const FString& Directory);
/** Any thread. Marks the active runtime as used now. Cleanup in another editor
 *  removes a runtime nobody has used for thirty days, and an editor left open
 *  that long would otherwise lose the one it is running from. RefreshAsync
 *  keeps a slow ticker calling this. */
void Heartbeat();
/** Game thread. Fired on the game thread after State() changes. */
FSimpleMulticastDelegate& OnStateChanged();
/** Game thread, module shutdown: stop and wait for a scan in flight. */
void Shutdown();

#if WITH_DEV_AUTOMATION_TESTS
/** Pin the process-wide state (unset restores real resolution). */
void SetResolutionForTest(TOptional<EState> State, const FString& Directory = FString());
#endif
}
