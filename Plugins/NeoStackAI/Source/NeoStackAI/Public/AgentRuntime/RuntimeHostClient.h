// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/DelegateCombinations.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Containers/Queue.h"
#include "Dom/JsonObject.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"

#include <atomic>

class FRuntimeHostWriter;
class FSocket;

/**
 * Client for the shared NeoStack agent runtime sidecar
 * (neostack-agent-hostd), speaking the runtime-host-v1 contract as
 * newline-delimited JSON over the sidecar's stdio — one shared Rust runtime
 * carrying every agent session instead of one process per agent — or, in
 * detached mode, over a loopback socket to a per-user daemon that outlives
 * this editor (ConnectDaemon / BeginDaemonWait).
 *
 * Threading: a dedicated reader thread scans raw UTF-8 bytes for newline
 * frames and JSON-parses them off the game thread; parsed frames are
 * drained in order within a per-frame game-thread budget, where all delegates fire.
 * A separate bounded writer owns all stdin frames; admission never waits for pipe progress.
 */
class NEOSTACKAI_API FRuntimeHostClient
	: public TSharedFromThis<FRuntimeHostClient, ESPMode::ThreadSafe>
	, public FRunnable
{
public:
	enum class EState : uint8
	{
		Disconnected,
		Spawning,
		/** A detached daemon is starting; requests are held until it listens. */
		Connecting,
		AwaitingHello,
		Ready,
		Error
	};

	/** A running daemon, as published in its discovery manifest. */
	struct FDaemonEndpoint
	{
		FString Host = TEXT("127.0.0.1");
		int32 Port = 0;
		FString Token;
	};

	enum class EDisconnectMode : uint8
	{
		/** Ask the runtime to stop, then close (the stdio child). */
		Shutdown,
		/** Close this connection only; a daemon keeps its sessions running. */
		Detach
	};

	struct FLaunchConfig
	{
		/** Absolute path to the neostack-agent-hostd executable. */
		FString ExecutablePath;
		/** State directory for the sidecar's journals and catalog. */
		FString StateRoot;
		/** Optional managed-toolchain root (--runtime-root); shared with the
		 *  desktop app so bun/node/adapters download once per machine. */
		FString RuntimeRoot;
		/** Optional user-added agents JSON handed through --extra-agents. */
		FString ExtraAgentsPath;
		/** Reported to the runtime in the hello frame. */
		FString ClientVersion;
	};

	/** Result callback for one request; fires on the game thread. */
	using FResponseCallback = TFunction<void(bool bOk, TSharedPtr<FJsonObject> ResultOrError)>;

	DECLARE_MULTICAST_DELEGATE(FOnConnected);
	/** One canonical journal record for a session (an `event` frame). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionEvent, const FString& /*SessionId*/, TSharedPtr<FJsonObject> /*Record*/);
	/** A `session-state` frame (runtimeState, turnState, providerSessionId…). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionState, const FString& /*SessionId*/, TSharedPtr<FJsonObject> /*Frame*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnFatal, const FString& /*Code*/, const FString& /*Message*/);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnDisconnected, const FString& /*Reason*/);
	/** First-run bun/node/adapter/binary download. SessionId may be empty. */
	DECLARE_MULTICAST_DELEGATE_FiveParams(FOnProgress, const FString& /*AgentId*/, const FString& /*Phase*/, const FString& /*Label*/, uint64 /*Received*/, uint64 /*Total — 0 unknown*/);

	FRuntimeHostClient();
	virtual ~FRuntimeHostClient() override;

	/** Spawns the sidecar and sends the hello frame. Game thread only. */
	bool Connect(const FLaunchConfig& Config, FString* OutError = nullptr);

	/** Connects to a listening daemon and sends the hello (with its token). Game thread only. */
	bool ConnectDaemon(const FDaemonEndpoint& Endpoint, const FString& InClientVersion, FString* OutError = nullptr);

	/**
	 * A detached daemon was just spawned: poll `Resolve` until it names a
	 * live listener, then ConnectDaemon. Requests sent meanwhile are held
	 * (their timeouts start once connected) so a first-run toolchain download
	 * cannot expire them. `StillStarting` false with nothing resolved ends the
	 * wait; so does `WindowSeconds`. Either failure publishes
	 * OnDisconnected("daemon-unavailable").
	 */
	bool BeginDaemonWait(TFunction<bool(FDaemonEndpoint&)> Resolve, TFunction<bool()> StillStarting,
		double WindowSeconds, const FString& InClientVersion);

	/** Requests runtime.shutdown (Shutdown) or just closes (Detach), then stops. Game thread only. */
	void Disconnect(EDisconnectMode Mode = EDisconnectMode::Shutdown);

	bool IsReady() const { return State == EState::Ready && !bDisconnecting; }
	EState GetState() const { return State; }
	/** Ready, handshaking, or waiting for a spawned daemon: requests are admitted. */
	bool IsConnectedOrConnecting() const
	{
		return !bDisconnecting && (State == EState::Ready || State == EState::AwaitingHello || State == EState::Connecting);
	}
	bool IsDaemonMode() const { return bDaemonMode; }
	bool SupportsAttach() const { return bSupportsAttach; }
	bool SupportsDaemon() const { return bSupportsDaemon; }
	/** The runtime's hello runtimeVersion (a daemon reports its executable hash). */
	const FString& GetRuntimeVersion() const { return RuntimeVersion; }
	/** Journal local sequence of the event being broadcast, when the frame carried one. */
	TOptional<uint64> GetCurrentEventLocalSeq() const { return CurrentEventLocalSeq; }
	/** Drains queued wire frames on the game thread; for bounded waits outside the ticker. */
	int32 PumpFrames(int32 MaxFrames = 64, double BudgetSeconds = 0.01) { return DrainPendingFrames(MaxFrames, BudgetSeconds); }
	bool SupportsProviderReload() const { return bSupportsProviderReload; }
	bool SupportsProviderReloadReceipt() const { return bSupportsProviderReloadReceipt; }
	bool SupportsPromptPresentation() const { return bSupportsPromptPresentation; }
	bool SupportsAuthSelection() const { return bSupportsAuthSelection; }
	/** `runtime.auth_input` accepted: a pasted code for a running terminal sign-in. */
	bool SupportsAuthInput() const { return bSupportsAuthInput; }
	/** New identity for every accepted hello, including reconnecting this object. */
	const FString& GetConnectionIdentity() const { return ConnectionIdentity; }
	int32 GetPendingFrameCount() const { return QueuedFrameCount.load(); }

	/**
	 * Sends one runtime-host request. `Params` must match the method's
	 * schema in the runtime-host-v1 contract. The callback fires on the game thread
	 * with the response's result (bOk) or error object (!bOk), or a
	 * synthesized TIMEOUT error if no response arrives in time. False means the
	 * frame was not admitted. True is admission, not delivery or successful execution.
	 */
	bool SendRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params,
		FResponseCallback Callback, float TimeoutSeconds = 30.0f, FString* OutError = nullptr);
	/** Check a deferred request before its attachments are consumed. Reserves the longest request ID. */
	bool ValidateDeferredRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params, FString* OutError) const;

	FOnConnected OnConnected;
	FOnSessionEvent OnSessionEvent;
	FOnSessionState OnSessionState;
	FOnFatal OnFatal;
	FOnDisconnected OnDisconnected;
	FOnProgress OnProgress;

	// FRunnable (reader thread)
	virtual uint32 Run() override;
	virtual void Stop() override { bStopRequested = true; }

private:
	struct FPendingRequest
	{
		FResponseCallback Callback;
		double Deadline = 0.0;
	};

	bool WriteFrame(const TSharedRef<FJsonObject>& Frame, double Deadline, FString* OutCode = nullptr);
	bool SendHello();
	bool StartWriter();
	bool StartSocketWriter();
	bool FinishDaemonWait(const FDaemonEndpoint& Endpoint, FString* OutError);
	void FailDaemonWait(const FString& Message);
	void FailDeferredRequests(const FString& Code, const FString& Message);
	void ReplayDeferredRequests();
	void ResetShutdownObservation();
	void ObserveReaderShutdownResponse(const TSharedPtr<FJsonObject>& Frame);
	void HandleReaderProcessExit();
	void CheckWriterFailure();
	void FailWriterTransport(const FString& Code, const FString& Message);
	void HandleFrameOnGameThread(const TSharedPtr<FJsonObject>& Frame);
	void FailAllPending(const FString& Code, const FString& Message);
	void SweepExpiredRequests();
	void SetError(const FString& Message);
	void CleanupProcess();
	struct FQueuedFrame
	{
		TSharedPtr<FJsonObject> Frame;
		int32 WireBytes = 0;
		/** A terminal reader condition follows every preceding wire frame. */
		FString ReaderError;
		bool bOversized = false;
	};
	bool EnqueueFrame(FQueuedFrame&& Frame);
	int32 DrainPendingFrames(int32 MaxFrames, double BudgetSeconds);
	void StartFrameDispatcher();
	TQueue<FQueuedFrame, EQueueMode::Mpsc> PendingFrames;
	std::atomic<int32> QueuedFrameCount{0};
	std::atomic<int64> QueuedFrameBytes{0};
	FTSTicker::FDelegateHandle FrameDispatchTicker;
	friend class FRuntimeHostBudgetedDrainTest;
	friend class FNativeRuntimeSessionActionsTest;
	friend class FNativeAgentAuthenticationRetryTest;
	friend class FNativeTerminalSignInBridgeTest;
	friend class FNativeExplicitAccountIntentTest;
	friend class FNativeRuntimePlanGoalTest;
	friend class FNativeRuntimeAgentApplyTest;
	friend class FNativePromptPresentationRuntimeTest;
	friend class FNativeAgentAuthRuntimeTest;
	friend class FRuntimeHostWriterClientTest;
	friend class FRuntimeHostFrameBudgetTest;
	friend class FRuntimeHostExpectedShutdownTest;
#if WITH_DEV_AUTOMATION_TESTS
	// The opt-in owned diagnostic reads pending counts; it never replaces callbacks.
	friend class FNativeToolStopRuntimeAcceptance;
#endif

	EState State = EState::Disconnected;
	/** Game-thread shutdown owns admission through callbacks and process cleanup. */
	bool bDisconnecting = false;
	/** GT publishes the exact issued request; only the reader acknowledges it.
	 * Reset for a new connection only after the prior reader has joined. */
	std::atomic<uint64> ShutdownRequestNumber{0};
	std::atomic<uint64> AcknowledgedShutdownRequestNumber{0};
	FString ClientVersion;
	bool bSupportsProviderReload = false;
	bool bSupportsProviderReloadReceipt = false;
	bool bSupportsPromptPresentation = false;
	bool bSupportsAuthSelection = false;
	bool bSupportsAuthInput = false;
	int32 PeerMaxRequestFrameBytes = 4 * 1024 * 1024;
	FString FrameTooLargeMessage() const;
	FString ConnectionIdentity;

	FProcHandle ProcessHandle;
	void* StdinWritePipe = nullptr;
	void* StdoutReadPipe = nullptr;
	void* StderrReadPipe = nullptr;
	/** Loopback socket to a detached daemon; exclusive with the pipes. */
	FSocket* Socket = nullptr;
	bool bDaemonMode = false;
	FString DaemonToken;
	bool bSupportsAttach = false;
	bool bSupportsDaemon = false;
	FString RuntimeVersion;
	TOptional<uint64> CurrentEventLocalSeq;
	/** Set by the reader when the daemon closed the socket (vs a child exit). */
	std::atomic<bool> bPeerClosed{ false };
	struct FDeferredRequest
	{
		FString Method;
		TSharedPtr<FJsonObject> Params;
		FResponseCallback Callback;
		float TimeoutSeconds = 30.0f;
	};
	/** Requests admitted while a spawned daemon was still starting. */
	TArray<FDeferredRequest> DeferredRequests;
	FTSTicker::FDelegateHandle DaemonWaitTicker;
	TUniquePtr<FRuntimeHostWriter> Writer;
	uint64 WriterGeneration = 0;

	FRunnableThread* ReaderThread = nullptr;
	TFuture<void> StderrDrainFuture;
	std::atomic<bool> bStopRequested{ false };
	TArray<uint8> ReadBuffer;

	/** Pending request callbacks keyed by requestId. Game thread only. */
	TMap<FString, FPendingRequest> PendingRequests;
	uint64 NextRequestNumber = 1;
	FTSTicker::FDelegateHandle SweepTickerHandle;
};
