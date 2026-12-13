// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostClient.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include <atomic>

namespace NeoStackRuntimeDaemonTest
{
/** Runs the game-thread work a test would otherwise wait on a frame for. */
inline void PumpGameThread(float Seconds = 0.05f)
{
	FTSTicker::GetCoreTicker().Tick(Seconds);
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

inline bool WaitUntil(TFunctionRef<bool()> Predicate, double Seconds = 5.0, TFunctionRef<void()> Pump = [] {})
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	do
	{
		if (Predicate()) return true;
		Pump();
		PumpGameThread();
		FPlatformProcess::Sleep(0.005f);
	}
	while (FPlatformTime::Seconds() < Deadline);
	Pump();
	PumpGameThread();
	return Predicate();
}

inline FString Serialize(const TSharedRef<FJsonObject>& Object)
{
	FString Output;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output);
	FJsonSerializer::Serialize(Object, Writer);
	return Output;
}

inline TSharedPtr<FJsonObject> ParseJson(const FString& Text)
{
	TSharedPtr<FJsonObject> Parsed;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Parsed);
	return Parsed;
}

/**
 * A scripted runtime daemon on a loopback socket. Serves any number of
 * clients at once: answers each hello (token checked), routes every request
 * to `Handler` on its own thread, records every frame it received, and can
 * push frames to every client or drop them all on demand. Handlers must be
 * pure JSON responders: they run off the game thread.
 */
class FFakeDaemon final : public FRunnable
{
public:
	/** Returns the full response frame, or null to leave the request unanswered. */
	using FHandler = TFunction<TSharedPtr<FJsonObject>(const FString& Method, const TSharedPtr<FJsonObject>& Params, const FString& RequestId)>;

	FString Token = TEXT("fake-daemon-token");
	FString RuntimeVersion = TEXT("sha256:fake-daemon");
	bool bSupportsDaemon = true;
	bool bSupportsAttach = true;
	FHandler Handler;
	int32 Port = 0;
	std::atomic<int32> Accepted{0};
	std::atomic<int32> Connected{0};

	static TSharedPtr<FJsonObject> Response(const FString& RequestId, bool bOk, const TSharedPtr<FJsonObject>& Payload)
	{
		const TSharedPtr<FJsonObject> Frame = MakeShared<FJsonObject>();
		Frame->SetStringField(TEXT("t"), TEXT("response"));
		Frame->SetStringField(TEXT("requestId"), RequestId);
		Frame->SetBoolField(TEXT("ok"), bOk);
		Frame->SetObjectField(bOk ? TEXT("result") : TEXT("error"), Payload ? Payload : MakeShared<FJsonObject>());
		return Frame;
	}

	static TSharedPtr<FJsonObject> Error(const FString& RequestId, const FString& Code, const FString& Message)
	{
		const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("code"), Code);
		Payload->SetStringField(TEXT("message"), Message);
		Payload->SetBoolField(TEXT("retryable"), false);
		return Response(RequestId, false, Payload);
	}

	static TSharedPtr<FJsonObject> SessionState(const FString& SessionId, const TCHAR* RuntimeState, const TCHAR* TurnState)
	{
		const TSharedPtr<FJsonObject> Frame = MakeShared<FJsonObject>();
		Frame->SetStringField(TEXT("t"), TEXT("session-state"));
		Frame->SetStringField(TEXT("sessionId"), SessionId);
		Frame->SetStringField(TEXT("runtimeState"), RuntimeState);
		Frame->SetStringField(TEXT("turnState"), TurnState);
		return Frame;
	}

	bool Start()
	{
		ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
		bool bValid = false;
		Address->SetIp(TEXT("127.0.0.1"), bValid);
		Address->SetPort(0);
		Listener = Sockets->CreateSocket(NAME_Stream, TEXT("NeoStackFakeDaemon"), Address->GetProtocolType());
		if (!Listener || !Listener->Bind(*Address) || !Listener->Listen(8)) return false;
		Listener->SetNonBlocking(true);
		const TSharedRef<FInternetAddr> Bound = Sockets->CreateInternetAddr();
		Listener->GetAddress(*Bound);
		Port = Bound->GetPort();
		Thread = FRunnableThread::Create(this, TEXT("NeoStackFakeDaemon"));
		return Thread != nullptr;
	}

	void Shutdown()
	{
		bStop = true;
		if (Thread) { Thread->WaitForCompletion(); delete Thread; Thread = nullptr; }
		ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		for (int32 Index = Clients.Num() - 1; Index >= 0; --Index) DropClient(Sockets, Index);
		if (Listener) { Listener->Close(); Sockets->DestroySocket(Listener); Listener = nullptr; }
	}

	~FFakeDaemon() override { Shutdown(); }

	/** Queue a frame for every connected client (any thread). */
	void Push(const TSharedPtr<FJsonObject>& Frame) { Outgoing.Enqueue(Serialize(Frame.ToSharedRef())); }
	/** Drop every connected client as a daemon exit or dropped connection would. */
	void CloseClient() { bCloseClient = true; }

	TArray<TSharedPtr<FJsonObject>> Requests(const FString& Method) const
	{
		FScopeLock Lock(&Mutex);
		TArray<TSharedPtr<FJsonObject>> Matching;
		for (const TSharedPtr<FJsonObject>& Frame : Received)
		{
			if (Frame->GetStringField(TEXT("t")) == TEXT("request") && Frame->GetStringField(TEXT("method")) == Method) Matching.Add(Frame);
		}
		return Matching;
	}

	TArray<TSharedPtr<FJsonObject>> Hellos() const
	{
		FScopeLock Lock(&Mutex);
		TArray<TSharedPtr<FJsonObject>> Matching;
		for (const TSharedPtr<FJsonObject>& Frame : Received)
		{
			if (Frame->GetStringField(TEXT("t")) == TEXT("hello")) Matching.Add(Frame);
		}
		return Matching;
	}

	/** Publishes this fake as the daemon under `StateRoot`. */
	FString WriteManifest(const FString& StateRoot, uint32 Pid, uint64 StartedAtMs = 1000, int32 PagePort = 0) const
	{
		const TSharedRef<FJsonObject> Manifest = MakeShared<FJsonObject>();
		Manifest->SetNumberField(TEXT("schemaVersion"), 1);
		Manifest->SetNumberField(TEXT("pid"), Pid);
		Manifest->SetNumberField(TEXT("port"), Port);
		if (PagePort > 0) Manifest->SetNumberField(TEXT("pagePort"), PagePort);
		Manifest->SetStringField(TEXT("token"), Token);
		Manifest->SetStringField(TEXT("hostdVersion"), RuntimeVersion);
		Manifest->SetNumberField(TEXT("protocolVersion"), 1);
		Manifest->SetNumberField(TEXT("startedAtMs"), static_cast<double>(StartedAtMs));
		const FString Path = FPaths::Combine(StateRoot, TEXT("daemon.json"));
		FFileHelper::SaveStringToFile(Serialize(Manifest), *Path);
		return Path;
	}

	FRuntimeHostClient::FDaemonEndpoint Endpoint() const
	{
		FRuntimeHostClient::FDaemonEndpoint Result;
		Result.Port = Port;
		Result.Token = Token;
		return Result;
	}

	uint32 Run() override
	{
		ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		while (!bStop)
		{
			bool bPending = false;
			if (Listener->HasPendingConnection(bPending) && bPending)
			{
				if (FSocket* Socket = Listener->Accept(TEXT("NeoStackFakeDaemonClient")))
				{
					Socket->SetNonBlocking(true);
					Socket->SetNoDelay(true);
					Clients.Add({Socket, {}});
					++Accepted;
					++Connected;
				}
			}
			if (bCloseClient)
			{
				bCloseClient = false;
				for (int32 Index = Clients.Num() - 1; Index >= 0; --Index) DropClient(Sockets, Index);
			}
			FString Line;
			while (Outgoing.Dequeue(Line))
			{
				Line.AppendChar(TEXT('\n'));
				const FTCHARToUTF8 Bytes(*Line);
				for (FClientState& State : Clients)
				{
					int32 Sent = 0;
					State.Socket->Send(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length(), Sent);
				}
			}
			if (Clients.IsEmpty())
			{
				FPlatformProcess::Sleep(0.005f);
				continue;
			}
			bool bAnyRead = false;
			for (int32 Index = Clients.Num() - 1; Index >= 0; --Index)
			{
				FClientState& State = Clients[Index];
				if (!State.Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(1))) continue;
				uint8 Chunk[16 * 1024];
				int32 Read = 0;
				if (!State.Socket->Recv(Chunk, sizeof(Chunk), Read) || Read <= 0)
				{
					const ESocketErrors Error = Sockets->GetLastErrorCode();
					if (Read < 0 && Error == SE_EWOULDBLOCK) continue;
					DropClient(Sockets, Index);
					continue;
				}
				bAnyRead = true;
				State.Buffer.Append(Chunk, Read);
				int32 Newline = INDEX_NONE;
				while (State.Buffer.Find(static_cast<uint8>('\n'), Newline))
				{
					const FUTF8ToTCHAR Converter(reinterpret_cast<const ANSICHAR*>(State.Buffer.GetData()), Newline);
					const FString Text(Converter.Length(), Converter.Get());
					State.Buffer.RemoveAt(0, Newline + 1, EAllowShrinking::No);
					HandleLine(State.Socket, Text);
				}
			}
			if (!bAnyRead) FPlatformProcess::Sleep(0.002f);
		}
		return 0;
	}

	void Stop() override { bStop = true; }

private:
	struct FClientState
	{
		FSocket* Socket = nullptr;
		TArray<uint8> Buffer;
	};

	void DropClient(ISocketSubsystem* Sockets, int32 Index)
	{
		if (!Clients.IsValidIndex(Index)) return;
		FSocket* Socket = Clients[Index].Socket;
		Clients.RemoveAt(Index);
		if (Socket)
		{
			Socket->Close();
			Sockets->DestroySocket(Socket);
			--Connected;
		}
	}

	void Send(FSocket* Socket, const TSharedPtr<FJsonObject>& Frame)
	{
		if (!Frame.IsValid() || !Socket) return;
		FString Line = Serialize(Frame.ToSharedRef());
		Line.AppendChar(TEXT('\n'));
		const FTCHARToUTF8 Bytes(*Line);
		int32 Sent = 0;
		Socket->Send(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length(), Sent);
	}

	void HandleLine(FSocket* Socket, const FString& Text)
	{
		const TSharedPtr<FJsonObject> Frame = ParseJson(Text);
		if (!Frame.IsValid()) return;
		{
			FScopeLock Lock(&Mutex);
			Received.Add(Frame);
		}
		const FString Type = Frame->GetStringField(TEXT("t"));
		if (Type == TEXT("hello"))
		{
			FString Sent;
			Frame->TryGetStringField(TEXT("token"), Sent);
			if (Sent != Token)
			{
				const TSharedPtr<FJsonObject> Fatal = MakeShared<FJsonObject>();
				Fatal->SetStringField(TEXT("t"), TEXT("fatal"));
				const TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
				Error->SetStringField(TEXT("code"), TEXT("UNAUTHORIZED"));
				Error->SetStringField(TEXT("message"), TEXT("the hello token does not match"));
				Error->SetBoolField(TEXT("retryable"), false);
				Fatal->SetObjectField(TEXT("error"), Error);
				Send(Socket, Fatal);
				bCloseClient = true;
				return;
			}
			const TSharedPtr<FJsonObject> Hello = MakeShared<FJsonObject>();
			Hello->SetStringField(TEXT("t"), TEXT("hello"));
			Hello->SetNumberField(TEXT("protocolVersion"), 1);
			Hello->SetStringField(TEXT("runtimeVersion"), RuntimeVersion);
			const TSharedPtr<FJsonObject> Capabilities = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> Versions;
			Versions.Add(MakeShared<FJsonValueNumber>(1));
			Capabilities->SetArrayField(TEXT("journalSchemaVersions"), Versions);
			Capabilities->SetBoolField(TEXT("sessionLoad"), true);
			Capabilities->SetBoolField(TEXT("hostCalls"), false);
			Capabilities->SetBoolField(TEXT("providerReload"), false);
			Capabilities->SetNumberField(TEXT("maximumRequestFrameBytes"), 20 * 1024 * 1024);
			if (bSupportsAttach) Capabilities->SetBoolField(TEXT("supportsAttach"), true);
			if (bSupportsDaemon) Capabilities->SetBoolField(TEXT("supportsDaemon"), true);
			Hello->SetObjectField(TEXT("capabilities"), Capabilities);
			Send(Socket, Hello);
			return;
		}
		if (Type == TEXT("request"))
		{
			const FString Method = Frame->GetStringField(TEXT("method"));
			const FString RequestId = Frame->GetStringField(TEXT("requestId"));
			const TSharedPtr<FJsonObject>* Params = nullptr;
			Frame->TryGetObjectField(TEXT("params"), Params);
			const TSharedPtr<FJsonObject> Reply = Handler ? Handler(Method, Params ? *Params : nullptr, RequestId) : nullptr;
			if (Reply.IsValid()) Send(Socket, Reply);
		}
	}

	FSocket* Listener = nullptr;
	TArray<FClientState> Clients;
	FRunnableThread* Thread = nullptr;
	std::atomic<bool> bStop{false};
	std::atomic<bool> bCloseClient{false};
	TQueue<FString, EQueueMode::Mpsc> Outgoing;
	mutable FCriticalSection Mutex;
	TArray<TSharedPtr<FJsonObject>> Received;
};

/** A scratch state root under the project's intermediate dir, removed on destruction. */
struct FScratchStateRoot
{
	FString Path;
	FScratchStateRoot()
	{
		Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("NeoStackTests"),
			TEXT("daemon-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		IFileManager::Get().MakeDirectory(*Path, true);
	}
	~FScratchStateRoot()
	{
		IFileManager::Get().DeleteDirectory(*Path, false, true);
	}
};
}
#endif
