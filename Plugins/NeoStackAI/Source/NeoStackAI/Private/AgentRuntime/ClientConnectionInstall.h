// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

namespace NeoStackClientConnectionInstall
{
enum class EAction : uint8 { Inspect, Reconcile, Connect, Remove };
enum class ERoute : uint8 { ClaudeCodeProject, CodexProject, AntigravityProject, AntigravityPlugin };
enum class EState : uint8 { Unchanged, Prepared, Committed, Removed, Cancelled, Conflict, RecoveryRequired, Failed };

// Captured values only; no lookup of settings, environment, credentials or apps.
// Local project registration, with a separate ownership receipt per route.
// Artifact fields are required only for Connect. Caller admits the catalog;
// Execute independently checks source and installed byte size/SHA-256.
struct FInput
{
	EAction Action = EAction::Inspect;
	ERoute Route = ERoute::ClaudeCodeProject;
	// Copilot accepts a bare root map too. The shared Claude-compatible writer
	// must not introduce mcpServers beside that map and silently hide servers.
	bool bRequireWrappedMcp = false;
	FString ProjectDirectory;
	FString ArtifactRoot;
	FString SourceArtifactPath;
	FString ArtifactSha256;
	int64 ArtifactSizeBytes = 0;
	FString Platform;
	FString Version;
	FString SourceCommit;
};

struct FResult
{
	EState State = EState::Failed;
	FText Message;
	FString RegistrationPath;
	FString ReceiptPath;
	FString InstalledExecutable;
	FString ArtifactSha256;
	bool bEntryPresent = false;
	bool bOwnedEntryUnchanged = false;
	bool bArtifactVerified = false;
	bool bRegistrationCommitted = false;
	bool bOwnershipRecorded = false;
	bool bNeedsHostApproval = true;
	bool bRecovered = false;
};

// Synchronous worker-only transaction: never call from a Slate binding/game
// thread. Cancellation is checked during bounded preparation and immediately
// before the registration commit. After commit, ownership recording/recovery
// takes precedence and the result never claims the write was cancelled.
// Cooperating operations use a nonwaiting project file lock. Final baseline
// comparison + sibling replacement is NOT atomic CAS against external editors.
// OS I/O calls cannot be forcibly interrupted. No process, auth or host probe.
// Inspect writes nothing. Reconcile may finish an exact interrupted receipt.
// Remove retains immutable cached binaries that other clients may still use.
FResult Execute(const FInput& Input, TFunctionRef<bool()> IsCancelled);

// Worker-only, read-only verification of the admitted source bytes. Reuses the
// transaction's bounded streaming size/SHA check; does not prepare any files.
bool VerifySourceArtifact(const FInput& Input, TFunctionRef<bool()> IsCancelled);

#if WITH_DEV_AUTOMATION_TESTS
enum class ECheckpoint : uint8
{
	ArtifactPrepared, JournalPrepared, BeforeConfigReplace, AfterConfigReplace,
	BeforeReceiptReplace, AfterReceiptReplace, BeforePluginReplace, AfterPluginReplace
};
// Returning false simulates an interruption at a known file-transaction seam.
// Fixture callbacks may edit isolated files to exercise external conflicts.
FResult ExecuteForTest(const FInput& Input, TFunctionRef<bool()> IsCancelled,
	TFunctionRef<bool(ECheckpoint)> Continue);
#endif
}
