// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/ClientConnectionInstall.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "Skills/NeoStackSkillInstaller.h"
#include <atomic>

namespace NeoStackClientConnection
{
// This identifies the selected consumer of the legacy shared project route.
// It never changes the receipt identity or creates a competing registration.
enum class ESharedProjectConsumer : uint8 { ClaudeCode, CopilotApp, CopilotCLI };
struct FContext
{
	NeoStackClientConnectionInstall::ERoute Route = NeoStackClientConnectionInstall::ERoute::ClaudeCodeProject;
	ESharedProjectConsumer SharedConsumer = ESharedProjectConsumer::ClaudeCode;
	FString ProjectDirectory, ArtifactRoot, BundledDirectory;
	TArray<FNeoStackSkillPackage> Skills;
	bool bIncludeSkills = false;
};
struct FResult
{
	NeoStackClientConnectionInstall::FResult Installation;
	bool bCatalogAvailable = false;
	FText CatalogMessage;
	// Installed integrity remains in Installation.bArtifactVerified. These facts
	// refer to the currently bundled, size/SHA-verified source, not the receipt's
	// historic version. A newer release or same-version rebuild can need update.
	bool bBundledArtifactAvailable = false, bDesiredArtifactCurrent = false;
	FText BundleMessage;
	FNeoStackSkillSyncReport Skills;
	bool bSkillsRequired = false, bSkillsReady = false, bSkillsOwned = false;
	// Clean enrolled files differ from the current admitted package snapshot.
	bool bSkillsUpdateAvailable = false;
	bool bSkillsNeedReview = false;
	FText SkillsMessage;
};
using FWorker = TFunction<FResult(const FContext&, NeoStackClientConnectionInstall::EAction, TFunctionRef<bool()>)>;

// Reads one bounded catalog and delegates exact binary verification/file ownership
// to the installer. Every filesystem operation runs on the setup worker.
FResult Run(const FContext& Context, NeoStackClientConnectionInstall::EAction Action, TFunctionRef<bool()> IsCancelled);

class FOperation
{
public:
	~FOperation() { Shutdown(); }
	bool Start(NeoStackNativeChat::FNativeChatBackgroundJobs& Jobs, const FContext& Context,
		NeoStackClientConnectionInstall::EAction Action, FWorker Worker = {});
	bool Poll();
	void Cancel();
	void Shutdown();
	bool IsPending() const { return bPending; }
	bool IsCancelRequested() const { return bCancelRequested; }
	const FResult& GetResult() const { return Result; }
private:
	NeoStackNativeChat::FBackgroundJobScope Scope;
	TFuture<TOptional<FResult>> Future;
	TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> Cancelled;
	FResult Result;
	bool bPending = false, bCancelRequested = false, bStopped = false;
	double Deadline = 0;
};
}
