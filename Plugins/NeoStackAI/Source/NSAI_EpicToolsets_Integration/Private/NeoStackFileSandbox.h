// Copyright 2026 Betide Studio. All Rights Reserved.
//
// NeoStack's own FileSandboxCore wrapper. It mirrors the semantics of Epic's
// UE::ToolsetRegistry::FGlobalSandbox (SandboxLibrary.cpp:24-205) but is built
// directly on IFileSandboxCoreModule / ISandboxManager / ISandboxInstance
// (Developer/Sandbox/FileSandbox, Beta, redistributable) because FGlobalSandbox
// lives in the NoRedist ToolsetRegistry module which NeoStack never links.
//
// Every function returns a JSON object with `ok` and, on failure, `error` plus
// a stable `code`. When WITH_NSAI_EPICTOOLSETS_FILESANDBOX is 0 every call
// reports {ok=false, available=false, code="unavailable"}.
//
// Scope reminder (ISandboxInstance.h:29-30, SandboxFileUtils.cpp:69-81): only
// files under content mount points (/Game/, /Engine/, /<Plugin>/) are
// sandboxed. Config/, Source/ and Saved/ writes bypass the sandbox.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#ifndef WITH_NSAI_EPICTOOLSETS_FILESANDBOX
#define WITH_NSAI_EPICTOOLSETS_FILESANDBOX 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "CoreMinimal.h"

class FJsonObject;

namespace NSAIFileSandbox
{
	/** Compile-time + runtime availability (module loaded). */
	bool IsAvailable(FString* OutReason = nullptr);

	/** {ok, available, plugin_enabled, engine_version, reason, active, name, description, root_directory, base_directory, change_count, can_leave, lock_reason, neostack} */
	TSharedPtr<FJsonObject> Status();

	struct FEnterOptions
	{
		FString Description;
		/** Leave a different active sandbox first (FGlobalSandbox::Enter behaviour). Off: refuse. */
		bool bLeaveActive = false;
	};
	/** {ok, name, created|resumed|already_active, previous_name?, root_directory} */
	TSharedPtr<FJsonObject> Enter(const FString& Name, const FEnterOptions& Options);

	/** {ok, was_active, name?, lock_reason?} */
	TSharedPtr<FJsonObject> Leave();

	/** {ok, name, changes=[{path, package?, action, timestamp?}], count} */
	TSharedPtr<FJsonObject> Changes(bool bTimestamps);

	/** {ok, status, persisted=[...], failed=[{path, error}], persisted_all} */
	TSharedPtr<FJsonObject> Persist(const TArray<FString>& Files, bool bMakeWritable);

	/**
	 * Files empty and !bExplicitFiles: RevertAll (engine hot-reloads/purges itself).
	 * Non-empty: RevertSpecified (UE_EXPERIMENTAL 5.8, UE-368478: best-effort).
	 * bExplicitFiles with an empty list is refused like FGlobalSandbox::DiscardFiles.
	 */
	TSharedPtr<FJsonObject> Discard(const TArray<FString>& Files, bool bExplicitFiles);

	/** {ok, base_directory, sandboxes=[{name, directory, description, last_modified, active, neostack}]} */
	TSharedPtr<FJsonObject> List();

	/** {ok, name, deleted, left_active?} — refuses the active sandbox unless bForce (leaves first). */
	TSharedPtr<FJsonObject> Delete(const FString& Name, bool bForce);

	/** Package name for a .uasset/.umap absolute path, or empty. */
	FString PackageNameForFile(const FString& AbsolutePath);

	/**
	 * Preflight checks. Each returns the exact result the matching verb would
	 * return WITHOUT mutating anything (unavailable, refusal, no-op), or nullptr
	 * when the verb will actually load/create/leave/revert/persist/delete and
	 * therefore needs FNeoLuaState::RunIsolatedTransaction. The Lua bindings call
	 * these first because the isolation checkpoint is irreversible and must not
	 * be paid for a refused call.
	 */
	TSharedPtr<FJsonObject> PreflightEnter(const FString& Name, const FEnterOptions& Options);
	TSharedPtr<FJsonObject> PreflightLeave();
	TSharedPtr<FJsonObject> PreflightPersist(const TArray<FString>& Files);
	TSharedPtr<FJsonObject> PreflightDiscard(const TArray<FString>& Files, bool bExplicitFiles);
	TSharedPtr<FJsonObject> PreflightDelete(const FString& Name, bool bForce);
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
