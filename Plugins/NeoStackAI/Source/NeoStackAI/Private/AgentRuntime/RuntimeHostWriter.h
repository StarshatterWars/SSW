// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeHostWireLimits.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "HAL/Event.h"
#include <atomic>

class FSocket;

/** One bounded, ordered stdin (or socket) owner. No callbacks or JSON objects cross into its worker. */
class FRuntimeHostWriter final : private FRunnable
{
public:
	static constexpr int32 MaxFrameBytes = NeoStackRuntimeWire::MaxFrameBytes + 1;
	struct FLimits
	{
		int32 Frames = 128;
		int64 Bytes = NeoStackRuntimeWire::MaxQueuedWriteBytes;
	};
	enum class EAdmission : uint8 { Accepted, Closed, Full, TooLarge, InvalidDeadline };
	enum class EFailure : uint8 { None, PipeFailure, DeadlineExpired };
	struct FSnapshot
	{
		int32 OutstandingFrames = 0;
		int64 OutstandingBytes = 0;
		bool bWriting = false;
		bool bBackpressured = false;
		EFailure Failure = EFailure::None;
	};

	/** Creates child-readable / parent-writable handles, closed with FPlatformProcess::ClosePipe.
	 * Windows uses an overlapped local named pipe; a synchronous UE anonymous write end is unsafe.
	 * The write handle is borrowed by the writer and MUST stay open until StopAndJoin returns. */
	static bool CreateInputPipe(void*& ChildRead, void*& ParentWrite);
	FRuntimeHostWriter();
	explicit FRuntimeHostWriter(const FLimits& InLimits);
	~FRuntimeHostWriter();
	FRuntimeHostWriter(const FRuntimeHostWriter&) = delete;
	FRuntimeHostWriter& operator=(const FRuntimeHostWriter&) = delete;
	bool Start(void* ParentWrite);
	/** Same ring and admission over a connected, non-blocking loopback socket
	 *  (the detached daemon). The socket is borrowed and must outlive StopAndJoin. */
	bool Start(FSocket* InSocket);
	/** Admission never waits for pipe progress; limit accounting includes the active frame.
	 * Bytes are consumed only on Accepted. Deadline is absolute FPlatformTime::Seconds(). */
	EAdmission Enqueue(TArray<uint8>&& Bytes, double Deadline);
	FSnapshot GetSnapshot() const;
	/** Interrupts an active write, drops unsent frames, joins, then releases worker resources.
	 * Never close the pipe or unload this code before this returns. Idempotent. */
	void StopAndJoin();

private:
	struct FFrame { TArray<uint8> Bytes; double Deadline = 0; };
	virtual uint32 Run() override;
	virtual void Stop() override;
	EFailure Write(const FFrame& Frame);
	EFailure WriteSocket(const FFrame& Frame);
	void Finish(EFailure Failure);
	FLimits Limits;
	mutable FCriticalSection Mutex;
	TArray<FFrame> Ring;
	int32 Head = 0, Tail = 0, Queued = 0;
	FSnapshot Snapshot;
	bool bAccepting = false;
	void* Pipe = nullptr;
	FSocket* Socket = nullptr;
	FEvent* Wake = nullptr;
	FRunnableThread* Thread = nullptr;
	std::atomic<bool> bStopped{false};
};

#if PLATFORM_MAC
/** Objective-C handle accessor kept in a Mac-only translation unit. */
int32 NeoStackRuntimeWriteDescriptor(void* Pipe);
#endif
