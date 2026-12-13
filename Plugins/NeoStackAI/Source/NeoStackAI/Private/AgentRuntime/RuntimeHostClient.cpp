// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AgentRuntime/RuntimeHostClient.h"
#include "AgentRuntime/RuntimeHostWriter.h"
#include "Math/UnrealMathUtility.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"
#include "NeoStackAIModule.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "IPAddress.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

namespace RuntimeHostClientPrivate
{
// runtime-host-v1 contract: breaking wire version.
constexpr int32 kProtocolVersion = 1;
// One frame is capped at 20 MiB by the contract; the reader buffer allows one
// full frame plus slack before declaring the stream poisoned.
constexpr int32 kMaxReaderBufferBytes = NeoStackRuntimeWire::MaxFrameBytes + (64 * 1024);
constexpr float kRequestSweepIntervalSeconds = 5.0f;
constexpr int32 kMaxQueuedFrames = 2048;
constexpr int64 kMaxQueuedWireBytes = 2ll * NeoStackRuntimeWire::MaxFrameBytes;
TAutoConsoleVariable<float> CVarRuntimeDispatchBudgetMs(TEXT("neostack.Runtime.DispatchBudgetMs"), 2.0f,
	TEXT("Game-thread runtime event budget per frame in milliseconds. A single callback cannot be preempted."));
TAutoConsoleVariable<int32> CVarRuntimeDispatchMaxFrames(TEXT("neostack.Runtime.DispatchMaxFrames"), 64,
	TEXT("Maximum runtime wire frames dispatched per editor frame. Frames remain ordered; none are dropped."));

FString SerializeCondensed(const TSharedRef<FJsonObject>& Object)
{
	FString Output;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output);
	FJsonSerializer::Serialize(Object, Writer);
	return Output;
}
}

FRuntimeHostClient::FRuntimeHostClient() = default;

FRuntimeHostClient::~FRuntimeHostClient()
{
	// Destruction must come through Disconnect() on the game thread; this is
	// the last-resort cleanup for owners that dropped the pointer directly.
	bStopRequested = true;
	CleanupProcess();
}

bool FRuntimeHostClient::Connect(const FLaunchConfig& Config, FString* OutError)
{
	using namespace RuntimeHostClientPrivate;
	check(IsInGameThread());
	if (bDisconnecting)
	{
		if (OutError) *OutError = TEXT("Runtime host client is shutting down");
		return false;
	}
	bSupportsProviderReload = false;
	bSupportsProviderReloadReceipt = false;
	bSupportsPromptPresentation = false;
	bSupportsAuthSelection = false;
	bSupportsAuthInput = false;
	if (State != EState::Disconnected && State != EState::Error)
	{
		if (OutError) *OutError = TEXT("Runtime host client is already connected");
		return false;
	}
	bDaemonMode = false;
	DaemonToken.Empty();

	FString ExecutablePath = Config.ExecutablePath;
	FPaths::NormalizeFilename(ExecutablePath);
	if (!FPaths::FileExists(ExecutablePath))
	{
		if (OutError)
		{
#if PLATFORM_WINDOWS
			*OutError = FString::Printf(TEXT("Runtime host executable is missing or was quarantined: %s. Check Windows Security or antivirus protection history, then reinstall the NeoStack plugin."), *ExecutablePath);
#else
			*OutError = FString::Printf(TEXT("Runtime host executable not found: %s"), *ExecutablePath);
#endif
		}
		return false;
	}

	const FString StateRoot = FPaths::ConvertRelativePathToFull(Config.StateRoot);
	ClientVersion = Config.ClientVersion.IsEmpty() ? TEXT("unreal-dev") : Config.ClientVersion;

	// The state root doubles as the child's working directory; CreateProcess
	// fails instantly on a missing cwd, and hostd only creates the directory
	// once it is already running.
	if (!IFileManager::Get().MakeDirectory(*StateRoot, /*Tree=*/true))
	{
		if (OutError) *OutError = FString::Printf(TEXT("Cannot create state root: %s"), *StateRoot);
		return false;
	}

	// Reconnecting an Error-state client must not retain its old producer,
	// queued terminal condition, or dispatcher.
	if (ReaderThread || ProcessHandle.IsValid() || FrameDispatchTicker.IsValid()) CleanupProcess();
	ResetShutdownObservation();
	State = EState::Spawning;
	bStopRequested = false;
	ReadBuffer.Empty();

	// stdin: child reads (ReadPipe inheritable), parent writes (WritePipe local)
	void* StdinReadPipe = nullptr;
	void* StdoutWritePipe = nullptr;
	if (!FRuntimeHostWriter::CreateInputPipe(StdinReadPipe, StdinWritePipe))
	{
		SetError(TEXT("Failed to create stdin pipe"));
		if (OutError) *OutError = TEXT("Failed to create stdin pipe");
		return false;
	}
	// stdout: child writes (WritePipe inheritable), parent reads (ReadPipe local)
	if (!FPlatformProcess::CreatePipe(StdoutReadPipe, StdoutWritePipe, false))
	{
		FPlatformProcess::ClosePipe(StdinReadPipe, StdinWritePipe);
		StdinWritePipe = nullptr;
		SetError(TEXT("Failed to create stdout pipe"));
		if (OutError) *OutError = TEXT("Failed to create stdout pipe");
		return false;
	}
	// stderr: diagnostics only — the wire lives on stdout.
	void* StderrWritePipe = nullptr;
	if (!FPlatformProcess::CreatePipe(StderrReadPipe, StderrWritePipe, false))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostClient: no stderr pipe; sidecar diagnostics won't be visible"));
		StderrReadPipe = nullptr;
	}

	FString Arguments = FString::Printf(TEXT("--state-root \"%s\""), *StateRoot);
	if (!Config.RuntimeRoot.IsEmpty())
	{
		Arguments += FString::Printf(TEXT(" --runtime-root \"%s\""),
			*FPaths::ConvertRelativePathToFull(Config.RuntimeRoot));
	}
	if (!Config.ExtraAgentsPath.IsEmpty())
	{
		Arguments += FString::Printf(TEXT(" --extra-agents \"%s\""), *Config.ExtraAgentsPath);
	}

#if ENGINE_MAJOR_VERSION >= 5 && ENGINE_MINOR_VERSION >= 7
	{
		UE::HAL::FProcessStartInfo StartInfo;
		StartInfo.Uri = *ExecutablePath;
		StartInfo.Arguments = *Arguments;
		StartInfo.WorkingDirectory = *StateRoot;
		StartInfo.bHidden = true;
		StartInfo.bInheritHandles = false;
		StartInfo.StdIn = UE::HAL::FReadHandle{ StdinReadPipe };
		StartInfo.StdOut = UE::HAL::FWriteHandle{ StdoutWritePipe };
		StartInfo.StdErr = StderrWritePipe
			? UE::HAL::FWriteHandle{ StderrWritePipe }
			: UE::HAL::FWriteHandle{ StdoutWritePipe };
		auto Result = FPlatformProcess::CreateProc(StartInfo);
		ProcessHandle = Result.Get<FProcHandle>();
	}
#else
	if (StderrWritePipe)
	{
		FPlatformProcess::ClosePipe(nullptr, StderrWritePipe);
		StderrWritePipe = nullptr;
		FPlatformProcess::ClosePipe(StderrReadPipe, nullptr);
		StderrReadPipe = nullptr;
	}
	ProcessHandle = FPlatformProcess::CreateProc(
		*ExecutablePath,
		*Arguments,
		false, // bLaunchDetached
		true,  // bLaunchHidden
		true,  // bLaunchReallyHidden
		nullptr,
		0,
		*StateRoot,
		StdoutWritePipe,
		StdinReadPipe);
#endif

	// Close the child-side handles; the parent keeps its ends.
	FPlatformProcess::ClosePipe(StdinReadPipe, nullptr);
	FPlatformProcess::ClosePipe(nullptr, StdoutWritePipe);
	if (StderrWritePipe)
	{
		FPlatformProcess::ClosePipe(nullptr, StderrWritePipe);
	}

	if (!ProcessHandle.IsValid())
	{
		CleanupProcess();
#if PLATFORM_WINDOWS
		const FString SpawnError = TEXT("Windows could not start the NeoStack runtime host. Security software may have blocked or quarantined it; check protection history, then reinstall or verify the plugin.");
#else
		const FString SpawnError = TEXT("Failed to spawn the runtime host sidecar");
#endif
		SetError(SpawnError);
		if (OutError) *OutError = SpawnError;
		return false;
	}
	PeerMaxRequestFrameBytes = NeoStackRuntimeWire::LegacyMaxFrameBytes;
	if (!StartWriter())
	{
		CleanupProcess();
		SetError(TEXT("Failed to start the runtime host writer"));
		if (OutError) *OutError = TEXT("Failed to start the runtime host writer");
		return false;
	}

	// Drain stderr on a worker thread so sidecar diagnostics reach the log.
	if (StderrReadPipe)
	{
		void* LocalStderrPipe = StderrReadPipe;
		std::atomic<bool>* StopFlag = &bStopRequested;
		StderrDrainFuture = Async(EAsyncExecution::Thread, [LocalStderrPipe, StopFlag]()
		{
			FString Carry;
			while (!StopFlag->load())
			{
				TArray<uint8> Chunk;
				if (FPlatformProcess::ReadPipeToArray(LocalStderrPipe, Chunk) && Chunk.Num() > 0)
				{
					const FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(Chunk.GetData()), Chunk.Num());
					Carry.Append(Converter.Get(), Converter.Length());
					FString Line;
					int32 NewlineIndex = INDEX_NONE;
					while (Carry.FindChar(TEXT('\n'), NewlineIndex))
					{
						Line = Carry.Left(NewlineIndex).TrimEnd();
						Carry.RightChopInline(NewlineIndex + 1);
						if (!Line.IsEmpty())
						{
							UE_LOG(LogNeoStackAI, Log, TEXT("hostd: %s"), *Line);
						}
					}
				}
				else
				{
					FPlatformProcess::Sleep(0.05f);
				}
			}
		});
	}

	StartFrameDispatcher();
	ReaderThread = FRunnableThread::Create(this, TEXT("NeoStackRuntimeHostReader"));
	if (!ReaderThread)
	{
		CleanupProcess();
		SetError(TEXT("Failed to start the runtime host reader thread"));
		if (OutError) *OutError = TEXT("Failed to start the runtime host reader thread");
		return false;
	}

	SweepTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([WeakSelf = TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe>(AsShared())](float)
		{
			if (const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Self = WeakSelf.Pin())
			{
				Self->SweepExpiredRequests();
				return true;
			}
			return false;
		}),
		kRequestSweepIntervalSeconds);

	State = EState::AwaitingHello;
	if (!SendHello())
	{
		CleanupProcess(); SetError(TEXT("Failed to admit the runtime host hello"));
		if (OutError) *OutError = TEXT("Failed to admit the runtime host hello");
		return false;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostClient: spawned %s (state root %s)"), *ExecutablePath, *StateRoot);
	return true;
}

bool FRuntimeHostClient::ConnectDaemon(const FDaemonEndpoint& Endpoint, const FString& InClientVersion, FString* OutError)
{
	using namespace RuntimeHostClientPrivate;
	check(IsInGameThread());
	if (bDisconnecting)
	{
		if (OutError) *OutError = TEXT("Runtime host client is shutting down");
		return false;
	}
	if (State != EState::Disconnected && State != EState::Error && State != EState::Connecting)
	{
		if (OutError) *OutError = TEXT("Runtime host client is already connected");
		return false;
	}
	if (Endpoint.Port <= 0 || Endpoint.Port > 65535 || Endpoint.Token.IsEmpty())
	{
		if (OutError) *OutError = TEXT("The runtime daemon manifest names no usable endpoint");
		return false;
	}
	bSupportsProviderReload = false;
	bSupportsProviderReloadReceipt = false;
	bSupportsPromptPresentation = false;
	bSupportsAuthSelection = false;
	bSupportsAuthInput = false;
	bSupportsAttach = false;
	bSupportsDaemon = false;
	RuntimeVersion.Empty();
	// Held requests from a spawn wait survive this reset; an errored client's
	// old producer, queued terminal condition and dispatcher do not.
	TArray<FDeferredRequest> Held = MoveTemp(DeferredRequests);
	DeferredRequests.Reset();
	if (ReaderThread || ProcessHandle.IsValid() || FrameDispatchTicker.IsValid() || Socket) CleanupProcess();
	DeferredRequests = MoveTemp(Held);
	ResetShutdownObservation();
	State = EState::Spawning;
	bStopRequested = false;
	bPeerClosed = false;
	ReadBuffer.Empty();

	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		SetError(TEXT("No socket subsystem is available for the runtime daemon"));
		if (OutError) *OutError = TEXT("No socket subsystem is available for the runtime daemon");
		return false;
	}
	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
	bool bValidAddress = false;
	Address->SetIp(*Endpoint.Host, bValidAddress);
	Address->SetPort(Endpoint.Port);
	FSocket* NewSocket = bValidAddress
		? Sockets->CreateSocket(NAME_Stream, TEXT("NeoStackRuntimeDaemon"), Address->GetProtocolType())
		: nullptr;
	if (!NewSocket || !NewSocket->Connect(*Address))
	{
		if (NewSocket) Sockets->DestroySocket(NewSocket);
		const FString Message = FString::Printf(TEXT("The agent runtime daemon at %s:%d refused the connection"), *Endpoint.Host, Endpoint.Port);
		// Not an error state: the caller decides whether to spawn a fresh daemon.
		State = EState::Disconnected;
		if (OutError) *OutError = Message;
		return false;
	}
	NewSocket->SetNoDelay(true);
	NewSocket->SetNonBlocking(true);
	Socket = NewSocket;
	bDaemonMode = true;
	DaemonToken = Endpoint.Token;
	ClientVersion = InClientVersion.IsEmpty() ? TEXT("unreal-dev") : InClientVersion;
	PeerMaxRequestFrameBytes = NeoStackRuntimeWire::LegacyMaxFrameBytes;
	if (!StartSocketWriter())
	{
		CleanupProcess();
		SetError(TEXT("Failed to start the runtime daemon writer"));
		if (OutError) *OutError = TEXT("Failed to start the runtime daemon writer");
		return false;
	}
	StartFrameDispatcher();
	ReaderThread = FRunnableThread::Create(this, TEXT("NeoStackRuntimeDaemonReader"));
	if (!ReaderThread)
	{
		CleanupProcess();
		SetError(TEXT("Failed to start the runtime daemon reader thread"));
		if (OutError) *OutError = TEXT("Failed to start the runtime daemon reader thread");
		return false;
	}
	SweepTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([WeakSelf = TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe>(AsShared())](float)
		{
			if (const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Self = WeakSelf.Pin())
			{
				Self->SweepExpiredRequests();
				return true;
			}
			return false;
		}),
		kRequestSweepIntervalSeconds);
	State = EState::AwaitingHello;
	if (!SendHello())
	{
		CleanupProcess(); SetError(TEXT("Failed to admit the runtime daemon hello"));
		if (OutError) *OutError = TEXT("Failed to admit the runtime daemon hello");
		return false;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostClient: connected to the runtime daemon at %s:%d"), *Endpoint.Host, Endpoint.Port);
	ReplayDeferredRequests();
	return true;
}

bool FRuntimeHostClient::BeginDaemonWait(TFunction<bool(FDaemonEndpoint&)> Resolve, TFunction<bool()> StillStarting,
	double WindowSeconds, const FString& InClientVersion)
{
	check(IsInGameThread());
	if (bDisconnecting || (State != EState::Disconnected && State != EState::Error))
	{
		return false;
	}
	if (ReaderThread || ProcessHandle.IsValid() || FrameDispatchTicker.IsValid() || Socket) CleanupProcess();
	bDaemonMode = true;
	ClientVersion = InClientVersion;
	State = EState::Connecting;
	const double Deadline = FPlatformTime::Seconds() + FMath::Max(1.0, WindowSeconds);
	const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> WeakSelf = AsShared();
	DaemonWaitTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		[WeakSelf, Resolve = MoveTemp(Resolve), StillStarting = MoveTemp(StillStarting), Deadline](float)
		{
			const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> Self = WeakSelf.Pin();
			if (!Self || Self->State != EState::Connecting || Self->bDisconnecting) return false;
			FDaemonEndpoint Endpoint;
			if (Resolve(Endpoint))
			{
				FString Error;
				if (Self->FinishDaemonWait(Endpoint, &Error)) return false;
				// A published manifest whose listener refuses is a daemon
				// mid-exit; keep polling until the window closes.
				UE_LOG(LogNeoStackAI, Verbose, TEXT("RuntimeHostClient: daemon not yet accepting: %s"), *Error);
			}
			// A spawn that lost the election exits at once; the winner's
			// manifest may already be there, so resolve once more before giving up.
			const bool bStarting = StillStarting ? StillStarting() : true;
			if (!bStarting && Resolve(Endpoint))
			{
				FString Error;
				if (Self->FinishDaemonWait(Endpoint, &Error)) return false;
			}
			if (!bStarting)
			{
				Self->FailDaemonWait(TEXT("The agent runtime daemon exited before it started listening"));
				return false;
			}
			if (FPlatformTime::Seconds() >= Deadline)
			{
				Self->FailDaemonWait(TEXT("The agent runtime daemon did not start listening in time"));
				return false;
			}
			return true;
		}), 0.25f);
	return true;
}

bool FRuntimeHostClient::FinishDaemonWait(const FDaemonEndpoint& Endpoint, FString* OutError)
{
	check(IsInGameThread());
	// ConnectDaemon replays the held requests once the hello is admitted.
	const bool bConnected = ConnectDaemon(Endpoint, ClientVersion, OutError);
	if (!bConnected && State == EState::Disconnected)
	{
		// Refused: stay in the wait and keep the ticker, so the poll continues
		// until the manifest's listener accepts or the window closes.
		State = EState::Connecting;
		return false;
	}
	if (DaemonWaitTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DaemonWaitTicker);
		DaemonWaitTicker.Reset();
	}
	return bConnected;
}

void FRuntimeHostClient::FailDaemonWait(const FString& Message)
{
	check(IsInGameThread());
	if (DaemonWaitTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DaemonWaitTicker);
		DaemonWaitTicker.Reset();
	}
	SetError(Message);
	FailDeferredRequests(TEXT("DAEMON_UNAVAILABLE"), Message);
	FailAllPending(TEXT("DAEMON_UNAVAILABLE"), Message);
	OnDisconnected.Broadcast(TEXT("daemon-unavailable"));
}

void FRuntimeHostClient::FailDeferredRequests(const FString& Code, const FString& Message)
{
	check(IsInGameThread());
	TArray<FDeferredRequest> Failed = MoveTemp(DeferredRequests);
	DeferredRequests.Reset();
	for (FDeferredRequest& Deferred : Failed)
	{
		if (Deferred.Callback)
		{
			const TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
			Error->SetStringField(TEXT("code"), Code);
			Error->SetStringField(TEXT("message"), Message);
			Error->SetBoolField(TEXT("retryable"), true);
			Deferred.Callback(false, Error);
		}
	}
}

void FRuntimeHostClient::ReplayDeferredRequests()
{
	check(IsInGameThread());
	TArray<FDeferredRequest> Replay = MoveTemp(DeferredRequests);
	DeferredRequests.Reset();
	for (FDeferredRequest& Deferred : Replay)
	{
		SendRequest(Deferred.Method, Deferred.Params, MoveTemp(Deferred.Callback), Deferred.TimeoutSeconds);
	}
}

bool FRuntimeHostClient::StartSocketWriter()
{
	check(IsInGameThread());
	if (Writer || !Socket) return false;
	++WriterGeneration;
	Writer = MakeUnique<FRuntimeHostWriter>();
	if (Writer->Start(Socket)) return true;
	Writer.Reset();
	return false;
}

void FRuntimeHostClient::Disconnect(EDisconnectMode Mode)
{
	check(IsInGameThread());
	if (bDisconnecting || State == EState::Disconnected)
	{
		return;
	}
	// Pending callbacks may send, connect, or disconnect again. Close public
	// admission before the grace period and keep ownership until cleanup ends.
	bDisconnecting = true;
	if (DaemonWaitTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DaemonWaitTicker);
		DaemonWaitTicker.Reset();
	}

	if (State == EState::Ready && Socket && Mode == EDisconnectMode::Detach)
	{
		// The daemon keeps running; only let frames already admitted (a
		// session.detach, a permission answer) leave before the socket closes.
		const double Deadline = FPlatformTime::Seconds() + 0.2;
		while (Writer && Writer->GetSnapshot().OutstandingFrames > 0 && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.01f);
		}
	}
	else if (State == EState::Ready && (StdinWritePipe || Socket))
	{
		// Best-effort graceful stop; the sidecar settles sessions and exits.
		const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
		Frame->SetStringField(TEXT("t"), TEXT("request"));
		const uint64 ShutdownNumber = NextRequestNumber++;
		Frame->SetStringField(TEXT("requestId"), FString::Printf(TEXT("shutdown-%llu"), ShutdownNumber));
		Frame->SetStringField(TEXT("method"), TEXT("runtime.shutdown"));
		Frame->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
		const double Deadline = FPlatformTime::Seconds() + 1.5;
		// Publish before writer admission: a fast peer may reply immediately.
		// Disconnect intent alone is not proof of a graceful sidecar exit.
		ShutdownRequestNumber.store(ShutdownNumber, std::memory_order_release);
		if (WriteFrame(Frame, Deadline))
		{
			// Bounded settle window before the hard kill so hostd can finish
			// in-flight journal writes; short because this runs on the game
			// thread at editor shutdown.
			while (ProcessHandle.IsValid() && FPlatformProcess::IsProcRunning(ProcessHandle)
				&& FPlatformTime::Seconds() < Deadline)
			{
				FPlatformProcess::Sleep(0.05f);
			}
		}
		else ShutdownRequestNumber.store(0, std::memory_order_release);
	}

	// An Error-state client already delivered its loss via OnFatal /
	// OnDisconnected; re-broadcasting from this cleanup pass would re-enter
	// the bridge's failover against whatever client is current by then.
	const bool bAlreadyReported = (State == EState::Error);
	FailDeferredRequests(TEXT("DISCONNECTED"), TEXT("The runtime host client is shutting down"));
	FailAllPending(TEXT("DISCONNECTED"), TEXT("The runtime host client is shutting down"));
	CleanupProcess();
	State = EState::Disconnected;
	bDisconnecting = false;
	if (!bAlreadyReported)
	{
		OnDisconnected.Broadcast(TEXT("disconnected"));
	}
}

bool FRuntimeHostClient::SendRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params,
	FResponseCallback Callback, float TimeoutSeconds, FString* OutError)
{
	check(IsInGameThread());
	if (OutError) OutError->Reset();
	// AwaitingHello is sendable: the contract only requires the HOST's hello
	// to precede requests; frames queue in the pipe until the runtime's
	// handshake reply, and the timeout sweep covers a runtime that never
	// answers. While a spawned daemon is still starting, requests are held
	// with their timeout unstarted and replayed once the hello is admitted.
	if (!bDisconnecting && State == EState::Connecting)
	{
		FDeferredRequest Deferred;
		Deferred.Method = Method;
		Deferred.Params = Params;
		Deferred.Callback = MoveTemp(Callback);
		Deferred.TimeoutSeconds = TimeoutSeconds;
		DeferredRequests.Add(MoveTemp(Deferred));
		return true;
	}
	if (bDisconnecting || (State != EState::Ready && State != EState::AwaitingHello))
	{
		if (OutError) *OutError = TEXT("The runtime host is not connected");
		if (Callback)
		{
			const TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
			Error->SetStringField(TEXT("code"), TEXT("NOT_CONNECTED"));
			Error->SetStringField(TEXT("message"), TEXT("The runtime host is not connected"));
			Error->SetBoolField(TEXT("retryable"), true);
			Callback(false, Error);
		}
		return false;
	}

	const FString RequestId = FString::Printf(TEXT("ue-%llu"), NextRequestNumber++);
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("request"));
	Frame->SetStringField(TEXT("requestId"), RequestId);
	Frame->SetStringField(TEXT("method"), Method);
	Frame->SetObjectField(TEXT("params"), Params ? Params : MakeShared<FJsonObject>());
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	// Install callback ownership before admission. A very fast worker/response may
	// complete immediately; no transport failure may observe a missing pending owner.
	if (Callback)
	{
		FPendingRequest Pending;
		Pending.Callback = MoveTemp(Callback);
		Pending.Deadline = Deadline;
		PendingRequests.Add(RequestId, MoveTemp(Pending));
	}
	FString AdmissionCode;
	if (!WriteFrame(Frame, Deadline, &AdmissionCode))
	{
		const FString Message = AdmissionCode == TEXT("FRAME_TOO_LARGE") ? FrameTooLargeMessage()
			: AdmissionCode == TEXT("RUNTIME_BUSY") ? TEXT("The runtime send queue is full. This request was not sent; try again shortly.")
			: TEXT("This request was not admitted to the runtime send queue (closed transport or invalid deadline).");
		if (OutError) *OutError = Message;
		FPendingRequest Pending;
		if (PendingRequests.RemoveAndCopyValue(RequestId, Pending) && Pending.Callback)
		{
			const TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
			Error->SetStringField(TEXT("code"), AdmissionCode);
			Error->SetStringField(TEXT("message"), Message);
			Error->SetBoolField(TEXT("retryable"), AdmissionCode == TEXT("RUNTIME_BUSY"));
			Pending.Callback(false, Error);
		}
		return false;
	}
	return true;
}

bool FRuntimeHostClient::StartWriter()
{
	check(IsInGameThread());
	if (Writer) return false;
	++WriterGeneration;
	Writer = MakeUnique<FRuntimeHostWriter>();
	if (Writer->Start(StdinWritePipe)) return true;
	Writer.Reset();
	return false;
}

FString FRuntimeHostClient::FrameTooLargeMessage() const
{
	return FString::Printf(TEXT("This message and its attachments exceed the runtime's %.0f MiB encoded request limit. Send fewer or smaller attachments.%s"),
		PeerMaxRequestFrameBytes / (1024.0 * 1024.0),
		PeerMaxRequestFrameBytes < NeoStackRuntimeWire::MaxFrameBytes
			? (State == EState::AwaitingHello ? TEXT(" Wait for the runtime to connect, then try again.")
				: TEXT(" Update the runtime and reconnect to enable requests up to 20 MiB.")) : TEXT(""));
}

bool FRuntimeHostClient::ValidateDeferredRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params, FString* OutError) const
{
	using namespace RuntimeHostClientPrivate;
	check(IsInGameThread());
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("request"));
	Frame->SetStringField(TEXT("requestId"), TEXT("ue-18446744073709551615"));
	Frame->SetStringField(TEXT("method"), Method);
	Frame->SetObjectField(TEXT("params"), Params ? Params : MakeShared<FJsonObject>());
	const FString Json = SerializeCondensed(Frame);
	if (FTCHARToUTF8(*Json).Length() <= PeerMaxRequestFrameBytes) return true;
	if (OutError) *OutError = FrameTooLargeMessage();
	return false;
}

bool FRuntimeHostClient::WriteFrame(const TSharedRef<FJsonObject>& Frame, double Deadline, FString* OutCode)
{
	using namespace RuntimeHostClientPrivate;
	check(IsInGameThread());
	if (OutCode) *OutCode = TEXT("FRAME_REJECTED");
	if (!Writer || (!StdinWritePipe && !Socket))
	{
		return false;
	}
	FString Line = SerializeCondensed(Frame);
	Line.AppendChar(TEXT('\n'));
	// Preserve exact UTF-8 and one explicit newline; writer admission owns the copy.
	const FTCHARToUTF8 Converter(*Line);
	// Account for the JSONL newline separately. Old runtimes advertise no limit
	// and retain the 4 MiB budget, so never silently send them a larger request.
	if (Converter.Length() - 1 > PeerMaxRequestFrameBytes)
	{
		if (OutCode) *OutCode = TEXT("FRAME_TOO_LARGE");
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>(Converter.Get()), Converter.Length());
	const auto Admission = Writer->Enqueue(MoveTemp(Bytes), Deadline);
	if (OutCode && Admission == FRuntimeHostWriter::EAdmission::Full) *OutCode = TEXT("RUNTIME_BUSY");
	return Admission == FRuntimeHostWriter::EAdmission::Accepted;
}

bool FRuntimeHostClient::SendHello()
{
	using namespace RuntimeHostClientPrivate;
	const TSharedRef<FJsonObject> Capabilities = MakeShared<FJsonObject>();
	{
		TArray<TSharedPtr<FJsonValue>> Versions;
		Versions.Add(MakeShared<FJsonValueNumber>(1));
		Capabilities->SetArrayField(TEXT("journalSchemaVersions"), Versions);
		Capabilities->SetBoolField(TEXT("sessionLoad"), true);
		Capabilities->SetBoolField(TEXT("hostCalls"), false);
		Capabilities->SetBoolField(TEXT("providerReload"), true);
	}
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("hello"));
	Frame->SetNumberField(TEXT("protocolVersion"), kProtocolVersion);
	Frame->SetStringField(TEXT("surface"), TEXT("unreal"));
	Frame->SetStringField(TEXT("clientVersion"), ClientVersion);
	Frame->SetObjectField(TEXT("capabilities"), Capabilities);
	if (!DaemonToken.IsEmpty())
	{
		Frame->SetStringField(TEXT("token"), DaemonToken);
	}
	return WriteFrame(Frame, FPlatformTime::Seconds() + 15.0);
}

uint32 FRuntimeHostClient::Run()
{
	using namespace RuntimeHostClientPrivate;
	UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostClient: reader thread started"));

	while (!bStopRequested)
	{
		if (!StdoutReadPipe && !Socket)
		{
			break;
		}
		TArray<uint8> Chunk;
		bool bGotData = false;
		if (Socket)
		{
			if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(10)))
			{
				continue;
			}
			Chunk.SetNumUninitialized(64 * 1024);
			int32 Read = 0;
			const bool bReceived = Socket->Recv(Chunk.GetData(), Chunk.Num(), Read);
			if (!bReceived || Read <= 0)
			{
				ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
				const ESocketErrors Error = Sockets ? Sockets->GetLastErrorCode() : SE_NO_ERROR;
				if (!bReceived && (Error == SE_EWOULDBLOCK || Error == SE_TRY_AGAIN))
				{
					continue;
				}
				// Readable with nothing to read: the daemon closed its end
				// (exit, or it dropped this connection).
				bPeerClosed = true;
				UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostClient: the runtime daemon closed the connection"));
				FQueuedFrame Terminal; Terminal.ReaderError = TEXT("The agent runtime connection closed");
				EnqueueFrame(MoveTemp(Terminal));
				break;
			}
			Chunk.SetNum(Read, EAllowShrinking::No);
			bGotData = true;
		}
		else if (FPlatformProcess::ReadPipeToArray(StdoutReadPipe, Chunk) && Chunk.Num() > 0)
		{
			bGotData = true;
		}
		if (bGotData)
		{
			ReadBuffer.Append(Chunk);
			if (ReadBuffer.Num() > kMaxReaderBufferBytes)
			{
				const FString Message = FString::Printf(
					TEXT("Runtime host frame exceeded %d bytes — connection dropped"), kMaxReaderBufferBytes);
				UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostClient: %s"), *Message);
				FQueuedFrame Terminal; Terminal.ReaderError = Message; Terminal.bOversized = true;
				EnqueueFrame(MoveTemp(Terminal));
				ReadBuffer.Empty();
				break;
			}

			// Newline scan at the byte level (multi-byte UTF-8 sequences may
			// cross read boundaries); parse on this thread. An ordered queue applies
			// backpressure instead of scheduling unbounded game-thread tasks.
			int32 ScanStart = 0;
			int32 LineStart = 0;
			while (ScanStart < ReadBuffer.Num())
			{
				if (ReadBuffer[ScanStart] == static_cast<uint8>('\n'))
				{
					int32 LineEnd = ScanStart;
					if (LineEnd > LineStart && ReadBuffer[LineEnd - 1] == static_cast<uint8>('\r'))
					{
						LineEnd--;
					}
					if (LineEnd > LineStart)
					{
						const FUTF8ToTCHAR Converter(
							reinterpret_cast<const ANSICHAR*>(ReadBuffer.GetData() + LineStart),
							LineEnd - LineStart);
						const FString Line(Converter.Length(), Converter.Get());
						TSharedPtr<FJsonObject> Parsed;
						const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
						if (FJsonSerializer::Deserialize(Reader, Parsed) && Parsed.IsValid())
						{
							ObserveReaderShutdownResponse(Parsed);
							FQueuedFrame Queued;
							Queued.Frame = MoveTemp(Parsed);
							Queued.WireBytes = LineEnd - LineStart;
							if (!EnqueueFrame(MoveTemp(Queued))) return 0;
						}
						else
						{
							UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostClient: dropping non-JSON frame line"));
						}
					}
					LineStart = ScanStart + 1;
				}
				ScanStart++;
			}
			if (LineStart > 0)
			{
				ReadBuffer.RemoveAt(0, LineStart, EAllowShrinking::No);
			}
		}
		else
		{
			// Pipe path only: the socket path already waited above.
			if (!FPlatformProcess::IsProcRunning(ProcessHandle))
			{
				HandleReaderProcessExit();
				break;
			}
			FPlatformProcess::Sleep(0.01f);
		}
	}

	UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostClient: reader thread stopped"));
	return 0;
}

void FRuntimeHostClient::ResetShutdownObservation()
{
	check(IsInGameThread());
	check(!ReaderThread);
	ShutdownRequestNumber.store(0, std::memory_order_release);
	AcknowledgedShutdownRequestNumber.store(0, std::memory_order_release);
}

void FRuntimeHostClient::ObserveReaderShutdownResponse(const TSharedPtr<FJsonObject>& Frame)
{
	const uint64 Expected = ShutdownRequestNumber.load(std::memory_order_acquire);
	if (!Expected || !Frame) return;
	FString Type, RequestId;
	bool bOk = false;
	if (Frame->TryGetStringField(TEXT("t"), Type) && Type.Equals(TEXT("response"), ESearchCase::CaseSensitive)
		&& Frame->TryGetStringField(TEXT("requestId"), RequestId)
		&& RequestId.Equals(FString::Printf(TEXT("shutdown-%llu"), Expected), ESearchCase::CaseSensitive)
		&& Frame->HasTypedField<EJson::Boolean>(TEXT("ok")) && Frame->TryGetBoolField(TEXT("ok"), bOk) && bOk)
	{
		// Reader-side observation is needed while GT Disconnect waits for exit;
		// the normal ordered frame remains queued for its existing dispatcher.
		AcknowledgedShutdownRequestNumber.store(Expected, std::memory_order_release);
	}
}

void FRuntimeHostClient::HandleReaderProcessExit()
{
	const uint64 Expected = ShutdownRequestNumber.load(std::memory_order_acquire);
	if (Expected && AcknowledgedShutdownRequestNumber.load(std::memory_order_acquire) == Expected)
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("RuntimeHostClient: sidecar exited after acknowledging shutdown"));
		return;
	}
	UE_LOG(LogNeoStackAI, Warning, TEXT("RuntimeHostClient: sidecar process exited"));
	FQueuedFrame Terminal; Terminal.ReaderError = TEXT("The runtime host sidecar exited unexpectedly");
	EnqueueFrame(MoveTemp(Terminal));
}

bool FRuntimeHostClient::EnqueueFrame(FQueuedFrame&& Frame)
{
	using namespace RuntimeHostClientPrivate;
	// Keep the reader's queue bounded even if the editor stalls. Pipe
	// backpressure is preferable to losing canonical records.
	while (!bStopRequested && (QueuedFrameCount.load() >= kMaxQueuedFrames || QueuedFrameBytes.load() + Frame.WireBytes > kMaxQueuedWireBytes))
		FPlatformProcess::Sleep(0.001f);
	if (bStopRequested) return false;
	QueuedFrameBytes.fetch_add(Frame.WireBytes);
	QueuedFrameCount.fetch_add(1);
	PendingFrames.Enqueue(MoveTemp(Frame));
	return true;
}

void FRuntimeHostClient::StartFrameDispatcher()
{
	using namespace RuntimeHostClientPrivate;
	check(IsInGameThread());
	const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> WeakSelf = AsShared();
	FrameDispatchTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakSelf](float)
	{
		if (const auto Self = WeakSelf.Pin())
		{
			Self->DrainPendingFrames(FMath::Clamp(CVarRuntimeDispatchMaxFrames.GetValueOnGameThread(), 1, 1024),
				FMath::Clamp(CVarRuntimeDispatchBudgetMs.GetValueOnGameThread(), 0.1f, 16.0f) / 1000.0);
			return !Self->bStopRequested.load();
		}
		return false;
	}));
}

int32 FRuntimeHostClient::DrainPendingFrames(int32 MaxFrames, double BudgetSeconds)
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_RuntimeDispatch);
	const double Started = FPlatformTime::Seconds();
	CheckWriterFailure();
	int32 Dispatched = 0;
	FQueuedFrame Queued;
	while (!bStopRequested && State != EState::Error && State != EState::Disconnected
		&& Dispatched < MaxFrames && PendingFrames.Dequeue(Queued))
	{
		QueuedFrameCount.fetch_sub(1);
		QueuedFrameBytes.fetch_sub(Queued.WireBytes);
		++Dispatched;
		if (!Queued.ReaderError.IsEmpty())
		{
			SetError(Queued.ReaderError);
			FailAllPending(Queued.bOversized ? TEXT("FRAME_TOO_LARGE") : TEXT("SIDECAR_EXITED"), Queued.ReaderError);
			if (Queued.bOversized) OnFatal.Broadcast(TEXT("FRAME_TOO_LARGE"), Queued.ReaderError);
			else OnDisconnected.Broadcast(bPeerClosed.load() ? TEXT("socket-closed") : TEXT("sidecar-exited"));
		}
		else HandleFrameOnGameThread(Queued.Frame);
		// A callback may disconnect the bridge. The ticker's pinned Self keeps
		// this client alive; check the stop flag before dispatching another entry.
		if (FPlatformTime::Seconds() - Started >= BudgetSeconds) break;
	}
	return Dispatched;
}

void FRuntimeHostClient::CheckWriterFailure()
{
	check(IsInGameThread());
	if (!Writer || State == EState::Error || State == EState::Disconnected || bStopRequested.load()) return;
	const auto Failure = Writer->GetSnapshot().Failure;
	if (Failure == FRuntimeHostWriter::EFailure::None) return;
	// A queued deadline also terminates this transport: it must never execute later
	// after its caller has timed out. Already admitted writes may have reached hostd;
	// no automatic retry or rollback is safe, including after a partial frame.
	const FString Code = Failure == FRuntimeHostWriter::EFailure::DeadlineExpired ? TEXT("WRITE_TIMEOUT") : TEXT("WRITE_FAILED");
	const FString Message = Failure == FRuntimeHostWriter::EFailure::DeadlineExpired
		? TEXT("The runtime stopped accepting queued requests before their deadline. Delivery is uncertain; no request was replayed.")
		: TEXT("The runtime input pipe failed. Delivery is uncertain; no request was replayed.");
	FailWriterTransport(Code, Message);
}

void FRuntimeHostClient::FailWriterTransport(const FString& Code, const FString& Message)
{
	const uint64 FailedGeneration = WriterGeneration;
	// Also covers locally rejected mandatory host replies: stop prior admitted
	// frames before publishing loss, even when no bridge is subscribed to it.
	if (Writer) Writer->StopAndJoin();
	SetError(Message);
	FailAllPending(Code, Message);
	// A failure callback may close or reconnect this same client. Never publish an
	// old transport loss against its replacement after returning from user code.
	if (WriterGeneration == FailedGeneration && State == EState::Error)
		OnDisconnected.Broadcast(TEXT("writer-failed"));
}

void FRuntimeHostClient::HandleFrameOnGameThread(const TSharedPtr<FJsonObject>& Frame)
{
	using namespace RuntimeHostClientPrivate;
	check(IsInGameThread());
	if (!Frame.IsValid())
	{
		return;
	}
	FString FrameType;
	if (!Frame->TryGetStringField(TEXT("t"), FrameType))
	{
		return;
	}

	if (FrameType == TEXT("hello"))
	{
		double ServerProtocol = 0;
		Frame->TryGetNumberField(TEXT("protocolVersion"), ServerProtocol);
		if (static_cast<int32>(ServerProtocol) != kProtocolVersion)
		{
			const FString Message = FString::Printf(
				TEXT("Runtime host protocol mismatch: %d"), static_cast<int32>(ServerProtocol));
			SetError(Message);
			FailAllPending(TEXT("PROTOCOL_MISMATCH"), Message);
			OnFatal.Broadcast(TEXT("PROTOCOL_MISMATCH"), Message);
			return;
		}
		if (State == EState::AwaitingHello)
		{
			PeerMaxRequestFrameBytes = NeoStackRuntimeWire::LegacyMaxFrameBytes;
			const TSharedPtr<FJsonObject>* Capabilities = nullptr;
			bSupportsProviderReload = Frame->TryGetObjectField(TEXT("capabilities"), Capabilities)
				&& Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->TryGetBoolField(TEXT("providerReload"), bSupportsProviderReload)
				&& bSupportsProviderReload;
			double ReceiptVersion = 0;
			bSupportsProviderReloadReceipt = bSupportsProviderReload && Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->TryGetField(TEXT("providerReloadReceiptVersion"))
				&& (*Capabilities)->TryGetField(TEXT("providerReloadReceiptVersion"))->Type == EJson::Number
				&& (*Capabilities)->TryGetNumberField(TEXT("providerReloadReceiptVersion"), ReceiptVersion) && ReceiptVersion == 1;
			bSupportsPromptPresentation = Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->HasTypedField<EJson::Boolean>(TEXT("promptPresentationV1"))
				&& (*Capabilities)->GetBoolField(TEXT("promptPresentationV1"));
			double AuthSelectionVersion = 0;
			bSupportsAuthSelection = Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->HasTypedField<EJson::Number>(TEXT("authSelectionVersion"))
				&& (*Capabilities)->TryGetNumberField(TEXT("authSelectionVersion"), AuthSelectionVersion)
				&& AuthSelectionVersion == 1;
			double AuthInputVersion = 0;
			bSupportsAuthInput = Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->HasTypedField<EJson::Number>(TEXT("authInputVersion"))
				&& (*Capabilities)->TryGetNumberField(TEXT("authInputVersion"), AuthInputVersion)
				&& AuthInputVersion == 1;
			ConnectionIdentity = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
			bSupportsAttach = Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->HasTypedField<EJson::Boolean>(TEXT("supportsAttach"))
				&& (*Capabilities)->GetBoolField(TEXT("supportsAttach"));
			bSupportsDaemon = Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->HasTypedField<EJson::Boolean>(TEXT("supportsDaemon"))
				&& (*Capabilities)->GetBoolField(TEXT("supportsDaemon"));
			Frame->TryGetStringField(TEXT("runtimeVersion"), RuntimeVersion);
			if (bDaemonMode && !bSupportsDaemon)
			{
				// A listener that is not a daemon (or an older runtime) cannot
				// keep sessions across this connection; refuse rather than
				// pretend they will survive.
				const FString Message = TEXT("The agent runtime at this endpoint is not a detached daemon");
				SetError(Message);
				FailAllPending(TEXT("DAEMON_UNSUPPORTED"), Message);
				OnFatal.Broadcast(TEXT("DAEMON_UNSUPPORTED"), Message);
				return;
			}
			double AdvertisedLimit = 0;
			if (Capabilities && (*Capabilities).IsValid()
				&& (*Capabilities)->HasTypedField<EJson::Number>(TEXT("maximumRequestFrameBytes"))
				&& (*Capabilities)->TryGetNumberField(TEXT("maximumRequestFrameBytes"), AdvertisedLimit)
				&& FMath::IsFinite(AdvertisedLimit) && AdvertisedLimit >= 1 && FMath::FloorToDouble(AdvertisedLimit) == AdvertisedLimit)
			{
				PeerMaxRequestFrameBytes = static_cast<int32>(FMath::Min(AdvertisedLimit, static_cast<double>(NeoStackRuntimeWire::MaxFrameBytes)));
			}
			State = EState::Ready;
			UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostClient: connected (runtime %s)"),
				*Frame->GetStringField(TEXT("runtimeVersion")));
			OnConnected.Broadcast();
		}
		return;
	}
	if (FrameType == TEXT("response"))
	{
		FString RequestId;
		Frame->TryGetStringField(TEXT("requestId"), RequestId);
		FPendingRequest Pending;
		if (PendingRequests.RemoveAndCopyValue(RequestId, Pending) && Pending.Callback)
		{
			bool bOk = false;
			Frame->TryGetBoolField(TEXT("ok"), bOk);
			const TSharedPtr<FJsonObject>* Payload = nullptr;
			Frame->TryGetObjectField(bOk ? TEXT("result") : TEXT("error"), Payload);
			Pending.Callback(bOk, Payload ? *Payload : nullptr);
		}
		return;
	}
	if (FrameType == TEXT("event"))
	{
		FString SessionId;
		Frame->TryGetStringField(TEXT("sessionId"), SessionId);
		const TSharedPtr<FJsonObject>* Record = nullptr;
		if (Frame->TryGetObjectField(TEXT("record"), Record))
		{
			double LocalSeq = 0;
			CurrentEventLocalSeq.Reset();
			if (Frame->HasTypedField<EJson::Number>(TEXT("localSeq")) && Frame->TryGetNumberField(TEXT("localSeq"), LocalSeq) && LocalSeq >= 0)
			{
				CurrentEventLocalSeq = static_cast<uint64>(LocalSeq);
			}
			OnSessionEvent.Broadcast(SessionId, *Record);
			CurrentEventLocalSeq.Reset();
		}
		return;
	}
	if (FrameType == TEXT("session-state"))
	{
		FString SessionId;
		Frame->TryGetStringField(TEXT("sessionId"), SessionId);
		OnSessionState.Broadcast(SessionId, Frame);
		return;
	}
	if (FrameType == TEXT("host-call"))
	{
		// v1 declares hostCalls:false; answer defensively so the runtime
		// never waits forever on a capability we did not advertise.
		FString CallId;
		Frame->TryGetStringField(TEXT("callId"), CallId);
		const TSharedRef<FJsonObject> ErrorObject = MakeShared<FJsonObject>();
		ErrorObject->SetStringField(TEXT("code"), TEXT("HOST_CALLS_UNSUPPORTED"));
		ErrorObject->SetStringField(TEXT("message"), TEXT("This host did not advertise hostCalls"));
		ErrorObject->SetBoolField(TEXT("retryable"), false);
		const TSharedRef<FJsonObject> Reply = MakeShared<FJsonObject>();
		Reply->SetStringField(TEXT("t"), TEXT("host-result"));
		Reply->SetStringField(TEXT("callId"), CallId);
		Reply->SetObjectField(TEXT("error"), ErrorObject);
		if (!WriteFrame(Reply, FPlatformTime::Seconds() + 15.0))
			FailWriterTransport(TEXT("WRITE_FAILED"), TEXT("The runtime host response could not be admitted; prior request delivery is uncertain."));
		return;
	}
	if (FrameType == TEXT("progress"))
	{
		FString AgentId;
		FString Phase;
		FString Label;
		Frame->TryGetStringField(TEXT("agentId"), AgentId);
		Frame->TryGetStringField(TEXT("phase"), Phase);
		Frame->TryGetStringField(TEXT("label"), Label);
		double Received = 0;
		double Total = 0;
		Frame->TryGetNumberField(TEXT("received"), Received);
		Frame->TryGetNumberField(TEXT("total"), Total);
		if (!Label.IsEmpty())
		{
			OnProgress.Broadcast(AgentId, Phase, Label,
				static_cast<uint64>(FMath::Max(0.0, Received)),
				static_cast<uint64>(FMath::Max(0.0, Total)));
		}
		return;
	}
	if (FrameType == TEXT("fatal"))
	{
		const TSharedPtr<FJsonObject>* ErrorObject = nullptr;
		FString Code = TEXT("FATAL");
		FString Message = TEXT("The runtime host reported a fatal error");
		if (Frame->TryGetObjectField(TEXT("error"), ErrorObject))
		{
			(*ErrorObject)->TryGetStringField(TEXT("code"), Code);
			(*ErrorObject)->TryGetStringField(TEXT("message"), Message);
		}
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostClient: fatal %s: %s"), *Code, *Message);
		SetError(Message);
		FailAllPending(Code, Message);
		OnFatal.Broadcast(Code, Message);
		return;
	}
	UE_LOG(LogNeoStackAI, Verbose, TEXT("RuntimeHostClient: ignoring unknown frame type %s"), *FrameType);
}

void FRuntimeHostClient::FailAllPending(const FString& Code, const FString& Message)
{
	check(IsInGameThread());
	TMap<FString, FPendingRequest> Failed = MoveTemp(PendingRequests);
	PendingRequests.Reset();
	for (TPair<FString, FPendingRequest>& Pair : Failed)
	{
		if (Pair.Value.Callback)
		{
			const TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
			Error->SetStringField(TEXT("code"), Code);
			Error->SetStringField(TEXT("message"), Message);
			Error->SetBoolField(TEXT("retryable"), false);
			Pair.Value.Callback(false, Error);
		}
	}
}

void FRuntimeHostClient::SweepExpiredRequests()
{
	check(IsInGameThread());
	const double Now = FPlatformTime::Seconds();
	TArray<FString> Expired;
	for (const TPair<FString, FPendingRequest>& Pair : PendingRequests)
	{
		if (Pair.Value.Deadline <= Now)
		{
			Expired.Add(Pair.Key);
		}
	}
	for (const FString& RequestId : Expired)
	{
		FPendingRequest Pending;
		if (PendingRequests.RemoveAndCopyValue(RequestId, Pending) && Pending.Callback)
		{
			const TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
			Error->SetStringField(TEXT("code"), TEXT("TIMEOUT"));
			Error->SetStringField(TEXT("message"), TEXT("The runtime host did not respond in time"));
			Error->SetBoolField(TEXT("retryable"), true);
			Pending.Callback(false, Error);
		}
	}
}

void FRuntimeHostClient::SetError(const FString& Message)
{
	State = EState::Error;
	UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostClient: %s"), *Message);
}

void FRuntimeHostClient::CleanupProcess()
{
	PeerMaxRequestFrameBytes = NeoStackRuntimeWire::LegacyMaxFrameBytes;
	++WriterGeneration;
	bStopRequested = true;
	bSupportsProviderReload = false;
	bSupportsProviderReloadReceipt = false;
	bSupportsPromptPresentation = false;
	bSupportsAuthSelection = false;
	bSupportsAuthInput = false;
	if (FrameDispatchTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(FrameDispatchTicker);
		FrameDispatchTicker.Reset();
	}
	if (SweepTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(SweepTickerHandle);
		SweepTickerHandle.Reset();
	}
	// Interrupt and join before closing stdin, the process, or any borrowed handle.
	// In particular, an overlapped buffer must outlive completion of CancelIoEx.
	if (Writer) { Writer->StopAndJoin(); Writer.Reset(); }
	if (ReaderThread)
	{
		ReaderThread->Kill(true);
		delete ReaderThread;
		ReaderThread = nullptr;
	}
	if (StderrDrainFuture.IsValid())
	{
		StderrDrainFuture.Wait();
	}
	if (ProcessHandle.IsValid())
	{
		if (FPlatformProcess::IsProcRunning(ProcessHandle))
		{
			FPlatformProcess::TerminateProc(ProcessHandle, true);
		}
		FPlatformProcess::CloseProc(ProcessHandle);
	}
	if (Socket)
	{
		// Reader and writer have joined: nothing else touches the socket.
		Socket->Close();
		if (ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
		{
			Sockets->DestroySocket(Socket);
		}
		Socket = nullptr;
	}
	if (DaemonWaitTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DaemonWaitTicker);
		DaemonWaitTicker.Reset();
	}
	bPeerClosed = false;
	if (StdinWritePipe)
	{
		FPlatformProcess::ClosePipe(nullptr, StdinWritePipe);
		StdinWritePipe = nullptr;
	}
	if (StdoutReadPipe)
	{
		FPlatformProcess::ClosePipe(StdoutReadPipe, nullptr);
		StdoutReadPipe = nullptr;
	}
	if (StderrReadPipe)
	{
		FPlatformProcess::ClosePipe(StderrReadPipe, nullptr);
		StderrReadPipe = nullptr;
	}
	ReadBuffer.Empty();
	// The producer has joined: no old frame can enter a subsequent connection.
	PendingFrames.Empty();
	QueuedFrameCount.store(0);
	QueuedFrameBytes.store(0);
}
