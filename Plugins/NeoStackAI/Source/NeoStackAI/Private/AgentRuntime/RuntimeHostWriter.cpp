// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeHostWriter.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_LINUX || PLATFORM_MAC
#include <cerrno>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace
{
#if PLATFORM_LINUX || PLATFORM_MAC
int WriteDescriptor(void* Pipe)
{
#if PLATFORM_MAC
	return NeoStackRuntimeWriteDescriptor(Pipe);
#else
	// Installed UE 5.8 exposes this handle accessor; do not assume void* is an fd.
	return static_cast<FPipeHandle*>(Pipe)->GetHandle();
#endif
}
#endif
}

bool FRuntimeHostWriter::CreateInputPipe(void*& ChildRead, void*& ParentWrite)
{
	ChildRead = ParentWrite = nullptr;
#if PLATFORM_WINDOWS
	const FString Name = TEXT("\\\\.\\pipe\\NeoStackRuntime-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	HANDLE WriteHandle = ::CreateNamedPipeW(*Name, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
		PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 64 * 1024, 64 * 1024, 0, nullptr);
	if (WriteHandle == INVALID_HANDLE_VALUE) return false;
	// Only the child read handle is inheritable. Parent never performs a blocking connect/wait.
	SECURITY_ATTRIBUTES Attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, true};
	HANDLE ReadHandle = ::CreateFileW(*Name, GENERIC_READ, 0, &Attributes, OPEN_EXISTING, 0, nullptr);
	if (ReadHandle == INVALID_HANDLE_VALUE) { ::CloseHandle(WriteHandle); return false; }
	// CreateFile connected this single local instance before ConnectNamedPipe. ERROR_PIPE_CONNECTED
	// is the documented success race; any other result refuses the fixture/connection.
	OVERLAPPED Connection{};
	Connection.hEvent = ::CreateEventW(nullptr, true, false, nullptr);
	const bool Immediate = Connection.hEvent && !!::ConnectNamedPipe(WriteHandle, &Connection);
	const DWORD ConnectionError = Immediate ? ERROR_SUCCESS : ::GetLastError();
	const bool Connected = Connection.hEvent && (Immediate || ConnectionError == ERROR_PIPE_CONNECTED);
	if (!Connected)
	{
		if (Connection.hEvent && ConnectionError == ERROR_IO_PENDING)
		{ ::CancelIoEx(WriteHandle, &Connection); DWORD Ignored = 0; ::GetOverlappedResult(WriteHandle, &Connection, &Ignored, true); }
		::CloseHandle(ReadHandle); ::CloseHandle(WriteHandle);
	}
	if (Connection.hEvent) ::CloseHandle(Connection.hEvent);
	if (!Connected) return false;
	ChildRead = ReadHandle; ParentWrite = WriteHandle;
	return true;
#elif PLATFORM_LINUX || PLATFORM_MAC
	if (!FPlatformProcess::CreatePipe(ChildRead, ParentWrite, true)) return false;
	const int Descriptor = WriteDescriptor(ParentWrite);
	const int Flags = ::fcntl(Descriptor, F_GETFL);
	if (Flags >= 0 && ::fcntl(Descriptor, F_SETFL, Flags | O_NONBLOCK) == 0) return true;
	FPlatformProcess::ClosePipe(ChildRead, ParentWrite); ChildRead = ParentWrite = nullptr;
	return false;
#else
	return false;
#endif
}

FRuntimeHostWriter::FRuntimeHostWriter() : FRuntimeHostWriter(FLimits{}) {}
FRuntimeHostWriter::FRuntimeHostWriter(const FLimits& InLimits) : Limits(InLimits)
{
	// Keep even a malformed injected configuration bounded.
	Limits.Frames = FMath::Clamp(Limits.Frames, 1, 128);
	Limits.Bytes = FMath::Clamp<int64>(Limits.Bytes, 1, NeoStackRuntimeWire::MaxQueuedWriteBytes);
	Ring.SetNum(Limits.Frames);
	Wake = FPlatformProcess::GetSynchEventFromPool(false);
}
FRuntimeHostWriter::~FRuntimeHostWriter()
{
	StopAndJoin();
	FPlatformProcess::ReturnSynchEventToPool(Wake);
}

bool FRuntimeHostWriter::Start(void* ParentWrite)
{
	if (Thread || Pipe || Socket || !ParentWrite || bStopped.load()) return false;
	Pipe = ParentWrite;
	bAccepting = true;
	Thread = FRunnableThread::Create(this, TEXT("NeoStackRuntimeHostWriter"));
	if (!Thread) { Pipe = nullptr; bAccepting = false; return false; }
	return true;
}

bool FRuntimeHostWriter::Start(FSocket* InSocket)
{
	if (Thread || Pipe || Socket || !InSocket || bStopped.load()) return false;
	Socket = InSocket;
	bAccepting = true;
	Thread = FRunnableThread::Create(this, TEXT("NeoStackRuntimeHostWriter"));
	if (!Thread) { Socket = nullptr; bAccepting = false; return false; }
	return true;
}

FRuntimeHostWriter::EAdmission FRuntimeHostWriter::Enqueue(TArray<uint8>&& Bytes, double Deadline)
{
	if (Bytes.IsEmpty() || Bytes.Num() > MaxFrameBytes) return EAdmission::TooLarge;
	if (!FMath::IsFinite(Deadline) || Deadline <= FPlatformTime::Seconds()) return EAdmission::InvalidDeadline;
	{
		FScopeLock Lock(&Mutex);
		if (!bAccepting || bStopped.load()) return EAdmission::Closed;
		if (Snapshot.OutstandingFrames >= Limits.Frames || Bytes.Num() > Limits.Bytes - Snapshot.OutstandingBytes) return EAdmission::Full;
		Snapshot.OutstandingBytes += Bytes.Num();
		++Snapshot.OutstandingFrames;
		Ring[Tail] = {MoveTemp(Bytes), Deadline};
		Tail = (Tail + 1) % Limits.Frames;
		++Queued;
	}
	Wake->Trigger();
	return EAdmission::Accepted;
}

FRuntimeHostWriter::FSnapshot FRuntimeHostWriter::GetSnapshot() const
{
	FScopeLock Lock(&Mutex);
	return Snapshot;
}

void FRuntimeHostWriter::Stop()
{
	bStopped.store(true);
	{ FScopeLock Lock(&Mutex); bAccepting = false; }
	Wake->Trigger();
}

void FRuntimeHostWriter::StopAndJoin()
{
	Stop();
	if (Thread) { Thread->WaitForCompletion(); delete Thread; Thread = nullptr; }
	Finish(EFailure::None);
	Pipe = nullptr;
	Socket = nullptr;
}

void FRuntimeHostWriter::Finish(EFailure Failure)
{
	FScopeLock Lock(&Mutex);
	bAccepting = false;
	if (Snapshot.Failure == EFailure::None) Snapshot.Failure = Failure;
	for (FFrame& Frame : Ring) Frame = {};
	Queued = 0; Head = Tail = 0;
	Snapshot.OutstandingBytes = 0; Snapshot.OutstandingFrames = 0; Snapshot.bWriting = false; Snapshot.bBackpressured = false;
}

uint32 FRuntimeHostWriter::Run()
{
#if PLATFORM_LINUX || PLATFORM_MAC
	// A child closing stdin must produce EPIPE, never a process-wide SIGPIPE crash.
	// This mask belongs only to this dedicated thread; pending SIGPIPE dies with it.
	// No :: on sigemptyset/sigaddset: macOS <sys/signal.h> defines them as macros.
	sigset_t Signals; sigemptyset(&Signals); sigaddset(&Signals, SIGPIPE);
	if (::pthread_sigmask(SIG_BLOCK, &Signals, nullptr) != 0) { Finish(EFailure::PipeFailure); return 0; }
#endif
	while (!bStopped.load())
	{
		FFrame Frame;
		{
			FScopeLock Lock(&Mutex);
			if (Queued > 0)
			{
				Frame = MoveTemp(Ring[Head]); Ring[Head] = {};
				Head = (Head + 1) % Limits.Frames; --Queued;
				Snapshot.bWriting = true;
			}
		}
		if (Frame.Bytes.IsEmpty()) { Wake->Wait(); continue; }
		const EFailure Failure = Write(Frame);
		if (Failure != EFailure::None) { Finish(Failure); return 0; }
		{
			FScopeLock Lock(&Mutex);
			--Snapshot.OutstandingFrames;
			Snapshot.OutstandingBytes -= Frame.Bytes.Num();
			Snapshot.bWriting = false;
			Snapshot.bBackpressured = false;
		}
	}
	Finish(EFailure::None);
	return 0;
}

FRuntimeHostWriter::EFailure FRuntimeHostWriter::WriteSocket(const FFrame& Frame)
{
	// Non-blocking socket: a would-block is backpressure, bounded by the
	// frame's deadline exactly like the pipe path; anything else ends the transport.
	int32 Offset = 0;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	while (Offset < Frame.Bytes.Num() && !bStopped.load())
	{
		if (FPlatformTime::Seconds() >= Frame.Deadline) return EFailure::DeadlineExpired;
		int32 Sent = 0;
		if (Socket->Send(Frame.Bytes.GetData() + Offset, Frame.Bytes.Num() - Offset, Sent) && Sent > 0)
		{
			Offset += Sent;
			continue;
		}
		const ESocketErrors Error = Sockets ? Sockets->GetLastErrorCode() : SE_NO_ERROR;
		if (Error == SE_EWOULDBLOCK || Error == SE_TRY_AGAIN || (Sent == 0 && Error == SE_NO_ERROR))
		{
			{ FScopeLock Lock(&Mutex); Snapshot.bBackpressured = true; }
			Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(10));
			continue;
		}
		return EFailure::PipeFailure;
	}
	return EFailure::None;
}

FRuntimeHostWriter::EFailure FRuntimeHostWriter::Write(const FFrame& Frame)
{
	if (Socket) return WriteSocket(Frame);
	int32 Offset = 0;
#if PLATFORM_WINDOWS
	OVERLAPPED Overlapped{};
	Overlapped.hEvent = ::CreateEventW(nullptr, true, false, nullptr);
	if (!Overlapped.hEvent) return EFailure::PipeFailure;
	EFailure Failure = EFailure::None;
	while (Offset < Frame.Bytes.Num() && !bStopped.load())
	{
		if (FPlatformTime::Seconds() >= Frame.Deadline) { Failure = EFailure::DeadlineExpired; break; }
		::ResetEvent(Overlapped.hEvent);
		DWORD Written = 0;
		bool Complete = !!::WriteFile(Pipe, Frame.Bytes.GetData() + Offset, Frame.Bytes.Num() - Offset, &Written, &Overlapped);
		if (!Complete && ::GetLastError() == ERROR_IO_PENDING)
		{
			while (!bStopped.load() && FPlatformTime::Seconds() < Frame.Deadline)
			{
				const DWORD Wait = ::WaitForSingleObject(Overlapped.hEvent, 10);
				if (Wait == WAIT_OBJECT_0) { Complete = !!::GetOverlappedResult(Pipe, &Overlapped, &Written, false); break; }
				if (Wait != WAIT_TIMEOUT) break;
				{ FScopeLock Lock(&Mutex); Snapshot.bBackpressured = true; }
			}
			if (!Complete)
			{
				// Buffer/OVERLAPPED remain alive until kernel cancellation completes. Never close a
				// handle under an active writer, reuse this buffer, or send the next frame afterward.
				::CancelIoEx(Pipe, &Overlapped);
				DWORD Ignored = 0; ::GetOverlappedResult(Pipe, &Overlapped, &Ignored, true);
			}
		}
		if (bStopped.load()) break;
		if (!Complete || Written == 0)
		{
			Failure = FPlatformTime::Seconds() >= Frame.Deadline ? EFailure::DeadlineExpired : EFailure::PipeFailure;
			break;
		}
		Offset += static_cast<int32>(Written);
	}
	::CloseHandle(Overlapped.hEvent);
	return Failure;
#elif PLATFORM_LINUX || PLATFORM_MAC
	const int Descriptor = WriteDescriptor(Pipe);
	while (Offset < Frame.Bytes.Num() && !bStopped.load())
	{
		if (FPlatformTime::Seconds() >= Frame.Deadline) return EFailure::DeadlineExpired;
		const ssize_t Written = ::write(Descriptor, Frame.Bytes.GetData() + Offset, Frame.Bytes.Num() - Offset);
		if (Written > 0) { Offset += static_cast<int32>(Written); continue; }
		if (Written < 0 && errno == EINTR) continue;
		if (Written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
		{
			{ FScopeLock Lock(&Mutex); Snapshot.bBackpressured = true; }
			Wake->Wait(10); continue;
		}
		return EFailure::PipeFailure;
	}
	return EFailure::None;
#else
	return EFailure::PipeFailure;
#endif
}
