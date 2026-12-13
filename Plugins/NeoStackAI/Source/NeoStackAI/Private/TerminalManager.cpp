// Copyright 2026 Betide Studio. All Rights Reserved.

#include "TerminalManager.h"
#include "NativeChat/NativeChatTerminalDispatch.h"
#include "Misc/ScopeLock.h"
#include "Misc/Guid.h"

#if PLATFORM_MAC || PLATFORM_LINUX
#include <unistd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <errno.h>
#if PLATFORM_MAC
#include <util.h>
#else
#include <pty.h>
#endif
#elif PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

// ConPTY API — dynamically loaded since UE's Windows headers may not expose them
// (requires NTDDI_WIN10_RS5 / Windows 10 1809+)

// HPCON may not be typedef'd in UE's restricted Windows headers
#ifndef PSEUDOCONSOLE_INHERIT_CURSOR
typedef void* HPCON;
#endif

// PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE = ProcThreadAttributeValue(22, FALSE, TRUE, FALSE)
// Expanded: (22 & 0x0000FFFF) | (0x00020000) = 0x00020016
#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif

typedef HRESULT (WINAPI *PFN_CreatePseudoConsole)(COORD, HANDLE, HANDLE, DWORD, HPCON*);
typedef HRESULT (WINAPI *PFN_ResizePseudoConsole)(HPCON, COORD);
typedef void    (WINAPI *PFN_ClosePseudoConsole)(HPCON);

static PFN_CreatePseudoConsole GCreatePseudoConsole = nullptr;
static PFN_ResizePseudoConsole GResizePseudoConsole = nullptr;
static PFN_ClosePseudoConsole  GClosePseudoConsole = nullptr;
static bool GConPTYLoaded = false;

template<typename T>
static T GetProcAs(HMODULE Mod, const char* Name)
{
	return reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(Mod, Name)));
}

static bool LoadConPTY()
{
	static FCriticalSection LoadLock;
	FScopeLock Guard(&LoadLock);
	if (GConPTYLoaded) return GCreatePseudoConsole != nullptr;
	GConPTYLoaded = true;

	HMODULE Kernel32 = GetModuleHandleW(L"kernel32.dll");
	if (!Kernel32) return false;

	GCreatePseudoConsole = GetProcAs<PFN_CreatePseudoConsole>(Kernel32, "CreatePseudoConsole");
	GResizePseudoConsole = GetProcAs<PFN_ResizePseudoConsole>(Kernel32, "ResizePseudoConsole");
	GClosePseudoConsole  = GetProcAs<PFN_ClosePseudoConsole> (Kernel32, "ClosePseudoConsole");

	return GCreatePseudoConsole && GResizePseudoConsole && GClosePseudoConsole;
}

// ConPTY receives a synchronous read handle. Only our write end is overlapped,
// so waiting on a full input pipe is bounded without sharing a blocked thread.
static bool CreateTerminalInputPipe(HANDLE& ReadHandle, HANDLE& WriteHandle)
{
	const FString Name = TEXT("\\\\.\\pipe\\NeoStackTerminal-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	WriteHandle = CreateNamedPipeW(*Name, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
		PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, nullptr);
	if (WriteHandle == INVALID_HANDLE_VALUE) { WriteHandle = nullptr; return false; }
	ReadHandle = CreateFileW(*Name, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	bool Connected = false;
	if (ReadHandle != INVALID_HANDLE_VALUE)
	{
		OVERLAPPED Connection = {};
		Connection.hEvent = CreateEventW(nullptr, 1, 0, nullptr);
		if (Connection.hEvent)
		{
			Connected = ConnectNamedPipe(WriteHandle, &Connection) != 0;
			const DWORD ConnectError = Connected ? ERROR_SUCCESS : GetLastError();
			if (!Connected) Connected = ConnectError == ERROR_PIPE_CONNECTED;
			// CreateFile above already connected our only client. A pending
			// connection is unexpected; cancel before the stack state expires.
			if (ConnectError == ERROR_IO_PENDING) { CancelIoEx(WriteHandle, &Connection); DWORD Ignored=0; GetOverlappedResult(WriteHandle, &Connection, &Ignored, 1); }
			CloseHandle(Connection.hEvent);
		}
	}
	if (!Connected)
	{
		if (ReadHandle && ReadHandle != INVALID_HANDLE_VALUE) CloseHandle(ReadHandle);
		CloseHandle(WriteHandle); ReadHandle = WriteHandle = nullptr;
	}
	return Connected;
}
#endif

DEFINE_LOG_CATEGORY_STATIC(LogTerminal, Log, All);

// ── FTerminalReaderRunnable ────────────────────────────────────────

FTerminalReaderRunnable::FTerminalReaderRunnable(FTerminalSession* InSession)
    : Session(InSession)
{
}

void FTerminalReaderRunnable::Stop()
{
	if (Session)
	{
		Session->bStopRequested.Store(true);
	}
}

uint32 FTerminalReaderRunnable::Run()
{
#if PLATFORM_MAC || PLATFORM_LINUX
	constexpr int32 ReadBufSize = 8192;
	uint8 ReadBuf[ReadBufSize];

	// Accumulation buffer for batching output (~16ms worth)
	TArray<uint8> AccumBuffer;
	AccumBuffer.Reserve(32768);
	double LastFlushTime = FPlatformTime::Seconds();
	constexpr double FlushIntervalSec = 0.016; // ~60fps

	while (!Session->bStopRequested.Load())
	{
		// Use select() with a short timeout so we can check bStopRequested
		fd_set ReadSet;
		FD_ZERO(&ReadSet);
		FD_SET(Session->MasterFd, &ReadSet);

		struct timeval Timeout;
		Timeout.tv_sec = 0;
		Timeout.tv_usec = 16000; // 16ms

		int SelectResult = select(Session->MasterFd + 1, &ReadSet, nullptr, nullptr, &Timeout);
		if (SelectResult < 0 && errno != EINTR) break;

		if (SelectResult > 0 && FD_ISSET(Session->MasterFd, &ReadSet))
		{
			ssize_t BytesRead = read(Session->MasterFd, ReadBuf, ReadBufSize);
			if (BytesRead > 0)
			{
				AccumBuffer.Append(ReadBuf, BytesRead);
			}
			else if (BytesRead == 0 || (BytesRead < 0 && errno != EAGAIN && errno != EINTR))
			{
				// PTY closed or error — flush remaining and exit
				break;
			}
		}

		// Flush accumulated buffer periodically or if it's getting large
		double Now = FPlatformTime::Seconds();
		if (AccumBuffer.Num() > 0 && (Now - LastFlushTime >= FlushIntervalSec || AccumBuffer.Num() > 32768))
		{
		if (!Session->Dispatch->Output(AccumBuffer)) Session->bStopRequested.Store(true);

			AccumBuffer.Reset();
			LastFlushTime = Now;
		}
	}

	// Flush any remaining data
	if (AccumBuffer.Num() > 0)
	{
		if (!Session->Dispatch->Output(AccumBuffer)) Session->bStopRequested.Store(true);
	}

	// Wait for child process and get exit code
	int32 ExitCode = -1;
	if (Session->ChildPid > 0)
	{
		int Status = 0;
		const pid_t Result = waitpid(Session->ChildPid, &Status, WNOHANG);
		if (Result == Session->ChildPid && WIFEXITED(Status))
		{
			ExitCode = WEXITSTATUS(Status);
		}
		if (Result == Session->ChildPid) Session->ChildPid = -1; // never signal a re-used PID during later cleanup
	}

	Session->Dispatch->Exit(ExitCode);

#elif PLATFORM_WINDOWS
	constexpr DWORD ReadBufSize = 8192;
	uint8 ReadBuf[ReadBufSize];

	TArray<uint8> AccumBuffer;
	AccumBuffer.Reserve(32768);
	double LastFlushTime = FPlatformTime::Seconds();
	constexpr double FlushIntervalSec = 0.016;

	while (!Session->bStopRequested.Load())
	{
		DWORD BytesAvailable = 0;
		if (PeekNamedPipe(Session->ReadPipe, nullptr, 0, nullptr, &BytesAvailable, nullptr) && BytesAvailable > 0)
		{
			DWORD BytesRead = 0;
			DWORD ToRead = FMath::Min(BytesAvailable, ReadBufSize);
			if (ReadFile(Session->ReadPipe, ReadBuf, ToRead, &BytesRead, nullptr) && BytesRead > 0)
			{
				AccumBuffer.Append(ReadBuf, BytesRead);
			}
		}
		else
		{
			// Check if process is still alive
			DWORD WaitResult = WaitForSingleObject(Session->ProcessHandle, 0);
			if (WaitResult == WAIT_OBJECT_0)
			{
				// Process exited — drain remaining output
				DWORD BytesRead = 0;
				while (PeekNamedPipe(Session->ReadPipe, nullptr, 0, nullptr, &BytesAvailable, nullptr) && BytesAvailable > 0)
				{
					DWORD ToRead = FMath::Min(BytesAvailable, ReadBufSize);
					if (ReadFile(Session->ReadPipe, ReadBuf, ToRead, &BytesRead, nullptr) && BytesRead > 0)
					{
						AccumBuffer.Append(ReadBuf, BytesRead);
					}
                    else break;
                    if (AccumBuffer.Num() >= 32768)
                    {
                        if (!Session->Dispatch->Output(AccumBuffer)) break;
                        AccumBuffer.Reset();
                    }
				}
				break;
			}
			FPlatformProcess::Sleep(0.016f);
		}

		double Now = FPlatformTime::Seconds();
		if (AccumBuffer.Num() > 0 && (Now - LastFlushTime >= FlushIntervalSec || AccumBuffer.Num() > 32768))
		{
		if (!Session->Dispatch->Output(AccumBuffer)) Session->bStopRequested.Store(true);

			AccumBuffer.Reset();
			LastFlushTime = Now;
		}
	}

	// Flush remaining
	if (AccumBuffer.Num() > 0)
	{
		if (!Session->Dispatch->Output(AccumBuffer)) Session->bStopRequested.Store(true);
	}

	int32 ExitCode = -1;
	if (Session->ProcessHandle)
	{
		DWORD WinExitCode = 0;
		GetExitCodeProcess(Session->ProcessHandle, &WinExitCode);
		ExitCode = static_cast<int32>(WinExitCode);
	}

	Session->Dispatch->Exit(ExitCode);
#endif

	return 0;
}

// ── FTerminalManager ───────────────────────────────────────────────

FTerminalManager& FTerminalManager::Get()
{
	static FTerminalManager Instance;
	return Instance;
}

FString FTerminalManager::StartTerminal(const FString& WorkingDir, const FString& Shell)
{
	if (bShuttingDown.Load())
	{
		UE_LOG(LogTerminal, Warning, TEXT("Cannot start terminal — shutdown in progress"));
		return FString();
	}

	{
		FScopeLock Lock(&SessionsLock);
		if (bShuttingDown.Load() || Sessions.Num() + PendingStarts >= MaxTerminals)
		{
			UE_LOG(LogTerminal, Warning, TEXT("Cannot start terminal — max sessions reached (%d)"), MaxTerminals);
			return FString();
		}
        ++PendingStarts;
	}

	auto Session = MakeShared<FTerminalSession, ESPMode::ThreadSafe>();
	Session->TerminalId = FGuid::NewGuid().ToString();
	Session->WorkingDirectory = WorkingDir;
	Session->Shell = Shell;

	if (!CreatePTY(*Session))
	{
        FScopeLock Lock(&SessionsLock); --PendingStarts;
		UE_LOG(LogTerminal, Error, TEXT("Failed to create PTY for terminal session"));
		return FString();
	}

	FString TerminalId = Session->TerminalId;

	// Start reader thread — session owns both runnable and thread
	Session->Dispatch = MakeShared<FTerminalDispatchState, ESPMode::ThreadSafe>(TerminalId, OnTerminalOutput, OnTerminalExit);
	FTerminalReaderRunnable* Runnable = new FTerminalReaderRunnable(&Session.Get());
	Session->ReaderRunnable = Runnable;
	Session->ReaderThread = FRunnableThread::Create(Runnable, *FString::Printf(TEXT("TerminalReader_%s"), *TerminalId.Left(8)));

    bool Accepted = false;
	{
		FScopeLock Lock(&SessionsLock);
        --PendingStarts;
        Accepted = !bShuttingDown.Load() && Session->ReaderThread;
        if (Accepted) Sessions.Add(TerminalId, Session);
	}
    if (!Accepted) { CleanupSession(*Session); return FString(); }

	UE_LOG(LogTerminal, Log, TEXT("Terminal started: %s (shell: %s, cwd: %s)"), *TerminalId, *Shell, *WorkingDir);
	return TerminalId;
}

bool FTerminalManager::WriteTerminal(const FString& TerminalId, const FString& Data)
{
    if (Data.Len() > 65536) return false;
    TSharedPtr<FTerminalSession, ESPMode::ThreadSafe> Owned;
    { FScopeLock Lock(&SessionsLock); if (auto* Found = Sessions.Find(TerminalId)) Owned = *Found; }
    if (!Owned) return false;
    FScopeLock IOGuard(&Owned->IOLock);
    if (Owned->bStopRequested.Load()) return false;
    FTerminalSession& Session = *Owned;

#if PLATFORM_MAC || PLATFORM_LINUX
	if (Session.MasterFd < 0) return false;

	FTCHARToUTF8 Utf8(*Data, Data.Len());
	const char* Buf = Utf8.Get();
	int32 Len = Utf8.Length();
	int32 Written = 0;

    const double Deadline = FPlatformTime::Seconds() + 2.0;
	while (Written < Len && !Session.bStopRequested.Load())
	{
        if (FPlatformTime::Seconds() >= Deadline) return false;
		ssize_t Result = write(Session.MasterFd, Buf + Written, Len - Written);
		if (Result < 0)
		{
            if (errno == EINTR) continue;
            if (errno == EAGAIN) { FPlatformProcess::Sleep(0.001f); continue; }
			return false;
		}
        if (Result == 0) return false;
		Written += Result;
	}
	return Written == Len;

#elif PLATFORM_WINDOWS
	if (!Session.WritePipe) return false;

	FTCHARToUTF8 Utf8(*Data, Data.Len());
    OVERLAPPED Operation = {};
    Operation.hEvent = CreateEventW(nullptr, 1, 0, nullptr);
    if (!Operation.hEvent) return false;
    DWORD BytesWritten = 0;
    BOOL Complete = WriteFile(Session.WritePipe, Utf8.Get(), Utf8.Length(), &BytesWritten, &Operation);
    if (!Complete && GetLastError() == ERROR_IO_PENDING)
    {
        if (WaitForSingleObject(Operation.hEvent, 2000) != WAIT_OBJECT_0)
            CancelIoEx(Session.WritePipe, &Operation);
        Complete = GetOverlappedResult(Session.WritePipe, &Operation, &BytesWritten, 1);
    }
    CloseHandle(Operation.hEvent);
    return Complete && BytesWritten == static_cast<DWORD>(Utf8.Length());
#else
	return false;
#endif
}

bool FTerminalManager::ResizeTerminal(const FString& TerminalId, int32 Cols, int32 Rows)
{
    if (Cols < 2 || Rows < 2 || Cols > 1000 || Rows > 1000) return false;
    TSharedPtr<FTerminalSession, ESPMode::ThreadSafe> Owned;
    { FScopeLock Lock(&SessionsLock); if (auto* Found = Sessions.Find(TerminalId)) Owned = *Found; }
    if (!Owned) return false;
    FScopeLock IOGuard(&Owned->IOLock);
    if (Owned->bStopRequested.Load()) return false;
    FTerminalSession& Session = *Owned;

#if PLATFORM_MAC || PLATFORM_LINUX
	if (Session.MasterFd < 0) return false;

	struct winsize WS;
	WS.ws_col = static_cast<unsigned short>(Cols);
	WS.ws_row = static_cast<unsigned short>(Rows);
	WS.ws_xpixel = 0;
	WS.ws_ypixel = 0;
	return ioctl(Session.MasterFd, TIOCSWINSZ, &WS) == 0;

#elif PLATFORM_WINDOWS
	if (!Session.PseudoConsole) return false;

	COORD Size;
	Size.X = static_cast<SHORT>(Cols);
	Size.Y = static_cast<SHORT>(Rows);
	if (!GResizePseudoConsole) return false;
	HRESULT Hr = GResizePseudoConsole(static_cast<HPCON>(Session.PseudoConsole), Size);
	return SUCCEEDED(Hr);
#else
	return false;
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
int32 FTerminalManager::SessionCountForTest()
{
	FScopeLock Lock(&SessionsLock);return Sessions.Num()+PendingStarts;
}
bool FTerminalManager::InspectForTest(const FString& TerminalId,FTerminalInspectionForTest& Out,FProcHandle& OutProcess)
{
	if(OutProcess.IsValid())return false;
	FScopeLock Lock(&SessionsLock);const auto* Session=Sessions.Find(TerminalId);if(!Session)return false;
	Out.WorkingDirectory=(*Session)->WorkingDirectory;Out.Shell=(*Session)->Shell;
#if PLATFORM_WINDOWS
	HANDLE Duplicate=nullptr;
	if(!DuplicateHandle(GetCurrentProcess(),(*Session)->ProcessHandle,GetCurrentProcess(),&Duplicate,SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,0,0))return false;
	OutProcess=FProcHandle(Duplicate);Out.ProcessId=GetProcessId(Duplicate);return Out.ProcessId!=0;
#else
	return false;
#endif
}
#endif

void FTerminalManager::CloseTerminal(const FString& TerminalId)
{
	TSharedPtr<FTerminalSession, ESPMode::ThreadSafe> Session;

	{
		FScopeLock Lock(&SessionsLock);
		Sessions.RemoveAndCopyValue(TerminalId, Session);
	}

	if (Session.IsValid())
	{
		CleanupSession(*Session);
		UE_LOG(LogTerminal, Log, TEXT("Terminal closed: %s"), *TerminalId);
	}
}

void FTerminalManager::CloseAll()
{
	bShuttingDown.Store(true);

	TMap<FString, TSharedPtr<FTerminalSession, ESPMode::ThreadSafe>> Snapshot;

	{
		FScopeLock Lock(&SessionsLock);
		Snapshot = MoveTemp(Sessions);
		Sessions.Empty();
	}

	for (auto& Pair : Snapshot)
	{
		CleanupSession(*Pair.Value);
	}

	UE_LOG(LogTerminal, Log, TEXT("All terminals closed (%d sessions)"), Snapshot.Num());
}

bool FTerminalManager::CreatePTY(FTerminalSession& Session)
{
#if PLATFORM_MAC || PLATFORM_LINUX
	struct winsize WS;
	WS.ws_col = 80;
	WS.ws_row = 24;
	WS.ws_xpixel = 0;
	WS.ws_ypixel = 0;

	int MasterFd = -1;
	pid_t Pid = forkpty(&MasterFd, nullptr, nullptr, &WS);

	if (Pid < 0)
	{
		UE_LOG(LogTerminal, Error, TEXT("forkpty() failed: %s"), UTF8_TO_TCHAR(strerror(errno)));
		return false;
	}

	if (Pid == 0)
	{
		// ── Child process ──
		// Set working directory
		FTCHARToUTF8 Utf8Cwd(*Session.WorkingDirectory);
		if (Utf8Cwd.Length() > 0)
		{
			chdir(Utf8Cwd.Get());
		}

		// Set TERM for color/escape support
		setenv("TERM", "xterm-256color", 1);

		// Determine shell
		FString ShellToUse = Session.Shell;
		if (ShellToUse.IsEmpty())
		{
			const char* EnvShell = getenv("SHELL");
			if (EnvShell && EnvShell[0])
			{
				ShellToUse = UTF8_TO_TCHAR(EnvShell);
			}
			else
			{
				ShellToUse = TEXT("/bin/zsh");
			}
		}

		FTCHARToUTF8 Utf8Shell(*ShellToUse);
		// Exec the shell as a login shell (prefix argv[0] with -)
		FString LoginArg = FString::Printf(TEXT("-%s"), *FPaths::GetCleanFilename(ShellToUse));
		FTCHARToUTF8 Utf8LoginArg(*LoginArg);

		const char* Args[] = { Utf8LoginArg.Get(), nullptr };
		execvp(Utf8Shell.Get(), const_cast<char* const*>(Args));

		// If exec fails, exit child
		_exit(127);
	}

	// ── Parent process ──
	Session.MasterFd = MasterFd;
	Session.ChildPid = Pid;

	// Set master fd to non-blocking for select() usage
	int Flags = fcntl(MasterFd, F_GETFL);
	if (Flags >= 0)
	{
		fcntl(MasterFd, F_SETFL, Flags | O_NONBLOCK);
	}

	return true;

#elif PLATFORM_WINDOWS
	// Dynamically load ConPTY functions (Windows 10 1809+)
	if (!LoadConPTY())
	{
		UE_LOG(LogTerminal, Error, TEXT("ConPTY API not available — requires Windows 10 1809+"));
		return false;
	}

	// Create pipes for ConPTY
	HANDLE InPipeRead = nullptr, InPipeWrite = nullptr;
	HANDLE OutPipeRead = nullptr, OutPipeWrite = nullptr;

    if (!CreateTerminalInputPipe(InPipeRead, InPipeWrite) ||
        !CreatePipe(&OutPipeRead, &OutPipeWrite, nullptr, 0))
	{
        if (InPipeWrite && InPipeWrite != INVALID_HANDLE_VALUE) CloseHandle(InPipeWrite);
        if (InPipeRead && InPipeRead != INVALID_HANDLE_VALUE) CloseHandle(InPipeRead);
        if (OutPipeRead) CloseHandle(OutPipeRead);
        if (OutPipeWrite) CloseHandle(OutPipeWrite);
		UE_LOG(LogTerminal, Error, TEXT("CreatePipe() failed for ConPTY"));
		return false;
	}

	// Create pseudo console
	COORD Size = { 80, 24 };
	HPCON PseudoConsole = nullptr;
	HRESULT Hr = GCreatePseudoConsole(Size, InPipeRead, OutPipeWrite, 0, &PseudoConsole);
	if (FAILED(Hr))
	{
		UE_LOG(LogTerminal, Error, TEXT("CreatePseudoConsole() failed: 0x%08X"), Hr);
		CloseHandle(InPipeRead);
		CloseHandle(InPipeWrite);
		CloseHandle(OutPipeRead);
		CloseHandle(OutPipeWrite);
		return false;
	}

	// Set up startup info with pseudo console
	SIZE_T AttrListSize = 0;
	InitializeProcThreadAttributeList(nullptr, 1, 0, &AttrListSize);
	TArray<uint8> AttrListBuf;
	AttrListBuf.SetNumZeroed(AttrListSize);
	LPPROC_THREAD_ATTRIBUTE_LIST AttrList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(AttrListBuf.GetData());
	const bool AttributesInitialized = InitializeProcThreadAttributeList(AttrList, 1, 0, &AttrListSize) != 0;
	if (!AttributesInitialized || !UpdateProcThreadAttribute(AttrList, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, PseudoConsole, sizeof(HPCON), nullptr, nullptr))
	{
		if (AttributesInitialized) DeleteProcThreadAttributeList(AttrList);
		CloseHandle(OutPipeRead); CloseHandle(OutPipeWrite);
		GClosePseudoConsole(PseudoConsole);
		CloseHandle(InPipeRead); CloseHandle(InPipeWrite);
		return false;
	}

	STARTUPINFOEXW StartupInfo = {};
	StartupInfo.StartupInfo.cb = sizeof(STARTUPINFOEXW);
	// Prevent CreateProcess from duplicating redirected editor std handles into
	// the shell. Null handles let ConPTY attach all three streams to this PTY.
	// bInheritHandles=false alone does not suppress this Windows compatibility path.
	StartupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	StartupInfo.StartupInfo.hStdInput = nullptr;
	StartupInfo.StartupInfo.hStdOutput = nullptr;
	StartupInfo.StartupInfo.hStdError = nullptr;
	StartupInfo.lpAttributeList = AttrList;

	// Determine shell
	FString ShellToUse = Session.Shell;
	if (ShellToUse.IsEmpty())
	{
		ShellToUse = FPlatformMisc::GetEnvironmentVariable(TEXT("COMSPEC"));
		if (ShellToUse.IsEmpty())
		{
			ShellToUse = TEXT("cmd.exe");
		}
	}

	// Create process
	PROCESS_INFORMATION ProcInfo = {};
	BOOL Created = CreateProcessW(
		nullptr,
		const_cast<LPWSTR>(*ShellToUse),
		nullptr, nullptr,
		0, // bInheritHandles = FALSE
		EXTENDED_STARTUPINFO_PRESENT,
		nullptr,
		Session.WorkingDirectory.IsEmpty() ? nullptr : *Session.WorkingDirectory,
		&StartupInfo.StartupInfo,
		&ProcInfo
	);

	DeleteProcThreadAttributeList(AttrList);

	if (!Created)
	{
		UE_LOG(LogTerminal, Error, TEXT("CreateProcess() failed for shell: %s"), *ShellToUse);
		CloseHandle(OutPipeRead);
		CloseHandle(OutPipeWrite);
		GClosePseudoConsole(PseudoConsole);
		CloseHandle(InPipeRead);
		CloseHandle(InPipeWrite);
		return false;
	}

	// Close handles we don't need in parent
	CloseHandle(ProcInfo.hThread);
	CloseHandle(InPipeRead);
	CloseHandle(OutPipeWrite);

	Session.PseudoConsole = PseudoConsole;
	Session.ProcessHandle = ProcInfo.hProcess;
	Session.ReadPipe = OutPipeRead;
	Session.WritePipe = InPipeWrite;

	return true;
#else
	UE_LOG(LogTerminal, Error, TEXT("Terminal not supported on this platform"));
	return false;
#endif
}

void FTerminalManager::CleanupSession(FTerminalSession& Session)
{
	// Step 1: Signal the reader thread to stop and wait for it BEFORE closing handles.
	// This prevents the reader from accessing closed fds/handles.
	Session.bStopRequested.Store(true);
    if (Session.Dispatch) Session.Dispatch->Deactivate();
    // No map lock is held while waiting for bounded in-flight IO or a reader.
    FScopeLock IOGuard(&Session.IOLock);

	if (Session.ReaderThread)
	{
		Session.ReaderThread->WaitForCompletion();
		delete Session.ReaderThread;
		Session.ReaderThread = nullptr;
	}

	if (Session.ReaderRunnable)
	{
		delete Session.ReaderRunnable;
		Session.ReaderRunnable = nullptr;
	}

	// Step 2: Kill child process and close platform handles.
#if PLATFORM_MAC || PLATFORM_LINUX
	// Kill entire process group (shell + children like npm, webpack, etc.)
	if (Session.ChildPid > 0)
	{
		kill(-Session.ChildPid, SIGTERM); // Negative PID = process group
		int Status = 0;
		for (int i = 0; i < 10; ++i)
		{
			if (waitpid(Session.ChildPid, &Status, WNOHANG) != 0) break;
			FPlatformProcess::Sleep(0.05f);
		}
		if (waitpid(Session.ChildPid, &Status, WNOHANG) == 0)
		{
			kill(-Session.ChildPid, SIGKILL);
			waitpid(Session.ChildPid, &Status, 0);
		}
	}

	if (Session.MasterFd >= 0)
	{
		close(Session.MasterFd);
		Session.MasterFd = -1;
	}

#elif PLATFORM_WINDOWS
	// No reader remains. Close the output channel before ClosePseudoConsole:
	// older Windows versions can otherwise wait forever flushing that channel.
	if (Session.ReadPipe) { CloseHandle(Session.ReadPipe); Session.ReadPipe = nullptr; }
	if (Session.PseudoConsole)
	{
		if (GClosePseudoConsole) GClosePseudoConsole(static_cast<HPCON>(Session.PseudoConsole));
		Session.PseudoConsole = nullptr;
	}

	if (Session.ProcessHandle)
	{
		TerminateProcess(Session.ProcessHandle, 0);
		WaitForSingleObject(Session.ProcessHandle, 5000);
		CloseHandle(Session.ProcessHandle);
		Session.ProcessHandle = nullptr;
	}

	if (Session.ReadPipe)
	{
		CloseHandle(Session.ReadPipe);
		Session.ReadPipe = nullptr;
	}

	if (Session.WritePipe)
	{
		CloseHandle(Session.WritePipe);
		Session.WritePipe = nullptr;
	}
#endif
}
