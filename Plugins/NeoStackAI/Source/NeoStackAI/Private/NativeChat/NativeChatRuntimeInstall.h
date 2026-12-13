// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeBundle.h"
#include "AgentRuntime/RuntimeInstall.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "Containers/Ticker.h"

#include <atomic>

class SWidget;

// The "Install NeoStack runtime" step (docs/runtime-install.md).
//
// A Fab install is source only and has no agent runtime until it downloads
// one. While that is the case the chat page shows this step and nothing else;
// Settings stay reachable, so sign-in and the developer path override still
// work. An install that bundles its sidecars, or that points at a runtime
// through the override, never sees any of it.
//
// One process, one install: the service owns the only operation, and every
// surface (the chat page, the agent setup page) is a view of it.
namespace NeoStackNativeChat
{
enum class ENativeRuntimeGate : uint8
{
	/** A runtime resolves; the chat page is itself. */
	Open,
	/** The first scan for an installed runtime has not finished. */
	Checking,
	/** Nothing is installed: offer the download. */
	Offer,
	/** Something is installed and no longer verifies: offer a fresh copy. */
	Repair,
	Installing,
	Failed,
};

/** Everything the install step shows. Built by FormatNativeRuntimeInstall
 *  from plain values, so every state and failure has a CPU test. */
struct FNativeRuntimeInstallView
{
	ENativeRuntimeGate Gate = ENativeRuntimeGate::Open;
	FText Title;
	FText Body;
	/** Progress while installing, the reason after a failure. */
	FText Detail;
	/** Empty when there is nothing to start: checking, installing, or a
	 *  failure that a retry cannot fix. */
	FText PrimaryLabel;
	bool bCanCancel = false;
	/** The failure is fixed in Settings, not by trying again. */
	bool bPointsToSettings = false;
	/** Unset until the total is known; never a fake zero. */
	TOptional<float> Fraction;
};

struct FNativeRuntimeInstallFacts
{
	NeoStackRuntimeBundle::EState State = NeoStackRuntimeBundle::EState::NotNeeded;
	/** A runtime executable resolves some other way (bundle, override, env). */
	bool bRuntimeResolves = true;
	bool bInstalling = false;
	bool bCancelRequested = false;
	int64 BytesDone = 0;
	int64 BytesTotal = 0;
	/** Set once an install has failed and nothing has been started since. */
	TOptional<NeoStackRuntimeInstall::FResult> LastFailure;
	FString PluginVersion;
	/** Host name only, for the consent text. */
	FString DownloadHost;
};
FNativeRuntimeInstallView FormatNativeRuntimeInstall(const FNativeRuntimeInstallFacts& Facts);

/**
 * Whether the chat page can work without a download. A developer who points
 * the override at a host has taken charge of their own runtime and is never
 * walled. Otherwise both executables have to resolve: a bundle that lost its
 * bridge to security software starts chats that have no editor tools, and the
 * install step is what repairs it.
 */
bool NativeRuntimeResolves(bool bOverrideConfigured, bool bHostFound, bool bBridgeFound);

/** A cancellable install on the setup worker pool; mirrors
 *  NeoStackClientConnection::FOperation. Game thread except the worker. */
class FNativeRuntimeInstallOperation
{
public:
	using FWorker = TFunction<NeoStackRuntimeInstall::FResult(const NeoStackRuntimeInstall::FInput&,
		TFunctionRef<bool()>, TFunctionRef<void(const NeoStackRuntimeInstall::FProgress&)>)>;
	~FNativeRuntimeInstallOperation() { Shutdown(); }
	bool Start(FNativeChatBackgroundJobs& Jobs, const NeoStackRuntimeInstall::FInput& Input, FWorker Worker = {});
	/** True when the operation finished during this call. */
	bool Poll();
	void Cancel();
	void Shutdown();
	bool IsPending() const { return bPending; }
	bool IsCancelRequested() const { return bCancelRequested; }
	const TOptional<NeoStackRuntimeInstall::FResult>& GetResult() const { return Result; }
	int64 BytesDone() const { return Done ? Done->load() : 0; }
	int64 BytesTotal() const { return Total ? Total->load() : 0; }
private:
	FBackgroundJobScope Scope;
	TFuture<TOptional<NeoStackRuntimeInstall::FResult>> Future;
	TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> Cancelled;
	TSharedPtr<std::atomic<int64>, ESPMode::ThreadSafe> Done, Total;
	TOptional<NeoStackRuntimeInstall::FResult> Result;
	bool bPending = false, bCancelRequested = false, bStopped = false;
};

/** The install step as a widget: a view of FNativeRuntimeInstallService. */
TSharedRef<SWidget> BuildNativeRuntimeInstallPanel(FSimpleDelegate OnOpenSettings);

class FNativeRuntimeInstallService
{
public:
	static FNativeRuntimeInstallService& Get();
	/** Module registration lifecycle, game thread. */
	void Initialize();
	void Shutdown();

	/** Cheap; safe in a Slate visibility binding. */
	bool Blocks() const { return Gate() != ENativeRuntimeGate::Open; }
	ENativeRuntimeGate Gate() const { return CachedView.Gate; }
	const FNativeRuntimeInstallView& View() const { return CachedView; }

	/** Starts an install or a repair. False when there is nothing to start. */
	bool BeginInstall();
	void CancelInstall();
	/** Re-reads how the runtime resolves; call after Settings may have changed it. */
	void Refresh();
	FSimpleMulticastDelegate& OnChanged() { return Changed; }

#if WITH_DEV_AUTOMATION_TESTS
	struct FTestHooks
	{
		/** Pins the resolver's verdict; unset restores the real one. */
		TOptional<NeoStackRuntimeBundle::EState> State;
		TOptional<bool> bRuntimeResolves;
		FNativeRuntimeInstallOperation::FWorker Worker;
		FNativeChatBackgroundJobs* Jobs = nullptr;
	};
	/** Replaces the hooks and drops any failure or operation left by a test.
	 *  Two overloads rather than a `= {}` default: clang refuses a default
	 *  argument of a nested type with member initializers inside the class. */
	void ResetForTest(FTestHooks Hooks);
	void ResetForTest();
	/** One poll, as the ticker would. */
	bool PollForTest() { return Poll(0); }
#endif

private:
	bool Poll(float);
	void Rebuild();
	FNativeRuntimeInstallFacts Facts() const;
	void EnsureTicker();

	TUniquePtr<FNativeRuntimeInstallOperation> Operation = MakeUnique<FNativeRuntimeInstallOperation>();
	FNativeRuntimeInstallView CachedView;
	TOptional<NeoStackRuntimeInstall::FResult> LastFailure;
	FSimpleMulticastDelegate Changed;
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle StateHandle;
	/** Fixed for the process: the descriptor's version and the gateway's host. */
	FString PluginVersion, DownloadHost;
	double InstallStarted = 0;
	double NextResolveCheck = 0;
	bool bRuntimeResolves = true;
	bool bRepair = false;
	bool bInitialized = false;
#if WITH_DEV_AUTOMATION_TESTS
	FTestHooks TestHooks;
	bool bHasTestHooks = false;
#endif
};
}
