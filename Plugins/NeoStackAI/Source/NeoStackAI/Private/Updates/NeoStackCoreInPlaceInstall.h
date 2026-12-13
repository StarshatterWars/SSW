// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

#include <atomic>

/**
 * The in-process core update, used on Mac.
 *
 * Windows cannot replace a loaded DLL, so there a helper script swaps the
 * plugin after the editor exits (Update-NeoStackCore.ps1). macOS can rename a
 * directory whose dylib is mapped: the running editor keeps the old inode and
 * the next launch loads the new one. So the editor stages and verifies the
 * release itself, asks to close, and swaps the two directories while shutting
 * down. The rules mirror the script's, and every step except the archive tool
 * is portable, so the Windows test host exercises them too.
 */
namespace NeoStackCoreInPlace
{
/** The archive tool, injected so tests need no Mac. */
struct FArchiveTool
{
	TFunction<bool(const FString& Zip, TArray<FString>& OutNames)> List;
	TFunction<bool(const FString& Zip, const FString& Destination)> Extract;
};
/** /usr/bin/unzip lists and /usr/bin/ditto extracts; ditto keeps file modes. */
FArchiveTool SystemArchiveTool();

struct FStageRequest
{
	FString ZipPath;
	FString ExpectedSha256;
	FString Version;
	/** "5.8" */
	FString Engine;
	/** "Mac"; the release manifest's platform header. */
	FString Platform;
	/** A new directory this call creates; must not exist yet. */
	FString StagingDir;
};

/** Relative, forward slashes, unique, under one NeoStackAI/ root; the script's
 *  entry rules plus that root. */
bool AreArchiveEntriesSafe(const TArray<FString>& Names, FString& OutError);

/** Port of Test-PluginTree: the NeoStackAI.release.sha256 manifest names this
 *  version, engine and platform, every listed file hashes to its line, and the
 *  descriptor and editor module are listed. */
bool VerifyReleaseTree(const FString& PluginRoot, const FString& Version, const FString& Engine,
	const FString& Platform, FString& OutError, const std::atomic<bool>* Cancelled = nullptr);

/** Where backup and staging live: <owner>/Saved/NeoStackAI/Updates/<attempt>,
 *  outside every plugin search directory and on the installation's volume.
 *  The owner is the project whose Plugins folder holds the target, or an
 *  engine (Build/Build.version). Empty, with a reason, when neither holds. */
FString ResolveRecoveryRoot(const FString& PluginParentDir, const FString& ProjectFile, const FString& Attempt, FString& OutError);

/** Worker thread. Verifies the zip's hash, its entry names, extracts into
 *  StagingDir, refuses links, verifies the tree and marks the sidecars
 *  executable. Returns the staged NeoStackAI directory. */
bool StageRelease(const FStageRequest& Request, const FArchiveTool& Tool, FString& OutCandidate, FString& OutError,
	const std::atomic<bool>* Cancelled = nullptr);

/** Target to Backup, then Candidate to Target; undoes the first rename when
 *  the second fails. Both are renames on one volume. */
bool SwapInstallation(const FString& Target, const FString& Candidate, const FString& Backup, FString& OutError);

/** Puts Backup back at Target, removing a promoted Candidate first. */
bool RollBackInstallation(const FString& Target, const FString& Backup, FString& OutError);

/** Streamed SHA-256, lower-case hex. False for a link or unreadable file. */
bool Sha256File(const FString& Path, FString& OutHex, const std::atomic<bool>* Cancelled = nullptr);

/** True when no component of Path, or Path itself, is a symlink. */
bool IsPhysicalPath(const FString& Path);
}
