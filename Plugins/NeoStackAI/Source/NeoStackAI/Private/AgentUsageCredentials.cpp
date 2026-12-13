// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentUsageCredentials.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/RunnableThread.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#if PLATFORM_MAC
#include <signal.h>
#endif

namespace
{
FString StoppedError(const FAgentUsageCredentialControl& Control)
{
	return Control.Cancelled.load() ? TEXT("Usage credential read cancelled.") : TEXT("Usage credential read timed out. Refresh to try again.");
}

bool IsBoundedCredentialJson(const FString& Json)
{
	if (Json.Len() > FAgentUsageCredentialWorker::MaxCredentialBytes) return false;
	// Bound nested value destruction on the owned worker's finite stack. This
	// only limits shape; the engine JSON reader still performs all validation.
	int32 Depth = 0; bool InString = false, Escaped = false;
	for (TCHAR Character : Json)
	{
		if (InString)
		{
			if (Escaped) Escaped = false;
			else if (Character == TEXT('\\')) Escaped = true;
			else if (Character == TEXT('"')) InString = false;
		}
		else if (Character == TEXT('"')) InString = true;
		else if (Character == TEXT('{') || Character == TEXT('[')) { if (++Depth > 32) return false; }
		else if (Character == TEXT('}') || Character == TEXT(']')) { if (--Depth < 0) return false; }
	}
	return Depth == 0 && !InString;
}

#if PLATFORM_MAC
bool ReadClaudeKeychain(const FAgentUsageCredentialControl& Control, FString& Json, FString& Error)
{
	// Same CLI/service as the existing path. This loop runs only on the owned
	// worker, and never logs credential output or forwards the process stderr.
	void* OutRead = nullptr; void* OutWrite = nullptr; void* ErrRead = nullptr; void* ErrWrite = nullptr;
	if (!FPlatformProcess::CreatePipe(OutRead, OutWrite) || !FPlatformProcess::CreatePipe(ErrRead, ErrWrite))
	{
		FPlatformProcess::ClosePipe(OutRead, OutWrite); FPlatformProcess::ClosePipe(ErrRead, ErrWrite);
		Error = TEXT("Could not read Claude Keychain credentials."); return false;
	}
	uint32 ProcessId = 0;
	FProcHandle Process = FPlatformProcess::CreateProc(TEXT("/usr/bin/security"),
		TEXT("find-generic-password -s \"Claude Code-credentials\" -w"), true, true, true, &ProcessId, 0, nullptr, OutWrite, nullptr, ErrWrite);
	FPlatformProcess::ClosePipe(nullptr, OutWrite); OutWrite = nullptr;
	FPlatformProcess::ClosePipe(nullptr, ErrWrite); ErrWrite = nullptr;
	TArray<uint8> Bytes, Chunk;
	int32 TotalBytes = 0;
	bool bOkay = Process.IsValid();
	while (bOkay)
	{
		if (Control.IsStopped()) { Error = StoppedError(Control); bOkay = false; break; }
		bool bAny = false;
		for (int32 Stream = 0; Stream < 2; ++Stream)
		{
			// Installed macOS implementation performs one nonblocking <=32 KiB read.
			if (FPlatformProcess::ReadPipeToArray(Stream == 0 ? OutRead : ErrRead, Chunk))
			{
				bAny = true;
				if (Chunk.Num() > FAgentUsageCredentialWorker::MaxCredentialBytes - TotalBytes)
				{ Error = TEXT("Claude Keychain output exceeded the 256 KiB limit."); bOkay = false; break; }
				TotalBytes += Chunk.Num();
				if (Stream == 0) Bytes.Append(Chunk);
			}
		}
		if (!bOkay) break;
		if (!FPlatformProcess::IsProcRunning(Process) && !bAny) break;
		if (!bAny) FPlatformProcess::Sleep(0.02f);
	}
	int32 ReturnCode = -1;
	if (Process.IsValid())
	{
		if (!bOkay && FPlatformProcess::IsProcRunning(Process))
		{
			// UE's Mac TerminateProc is SIGTERM only; force this exact owned child
			// to exit so a Keychain prompt cannot outlive cancellation/shutdown.
			kill(static_cast<pid_t>(ProcessId), SIGKILL);
		}
		if (bOkay) bOkay = FPlatformProcess::GetProcReturnCode(Process, &ReturnCode) && ReturnCode == 0;
		FPlatformProcess::CloseProc(Process); // Core owns OS reaping, with no plugin callback.
	}
	FPlatformProcess::ClosePipe(OutRead, nullptr); FPlatformProcess::ClosePipe(ErrRead, nullptr);
	if (!bOkay || Bytes.IsEmpty()) return false;
	FFileHelper::BufferToString(Json, Bytes.GetData(), Bytes.Num()); Json.TrimStartAndEndInline();
	return !Json.IsEmpty();
}
#endif
}

FAgentUsageCredentialWorker::FAgentUsageCredentialWorker(FReader InReader) : Reader(MoveTemp(InReader))
{
	if (!Reader) Reader = &FAgentUsageCredentialWorker::Read;
	Wake = FPlatformProcess::GetSynchEventFromPool(false);
	Thread = FRunnableThread::Create(this, TEXT("NeoStackUsageCredentials"), 256 * 1024, TPri_BelowNormal);
}

FAgentUsageCredentialWorker::~FAgentUsageCredentialWorker()
{
	Shutdown();
	FPlatformProcess::ReturnSynchEventToPool(Wake);
}

bool FAgentUsageCredentialWorker::Enqueue(const TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>& Job)
{
	FScopeLock Lock(&Mutex);
	if (!Thread || Stopping.load() || Retained >= MaxJobs) return false;
	++Retained; Pending.Add(Job); Wake->Trigger(); return true;
}

TArray<TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>> FAgentUsageCredentialWorker::TakeCompleted()
{
	FScopeLock Lock(&Mutex);
	TArray<TSharedRef<FAgentUsageCredentialJob, ESPMode::ThreadSafe>> Result = MoveTemp(Completed);
	Retained -= Result.Num(); return Result;
}

void FAgentUsageCredentialWorker::Shutdown()
{
	Stopping.store(true);
	{
		FScopeLock Lock(&Mutex);
		for (auto& Job : Pending) Job->Control->Cancelled.store(true);
		if (Active) Active->Control->Cancelled.store(true);
	}
	Wake->Trigger();
	if (Thread) { Thread->WaitForCompletion(); delete Thread; Thread = nullptr; }
	FScopeLock Lock(&Mutex);
	Pending.Empty(); Completed.Empty(); Active.Reset(); Retained = 0; Reader = {};
}

uint32 FAgentUsageCredentialWorker::Run()
{
	while (!Stopping.load())
	{
		TSharedPtr<FAgentUsageCredentialJob, ESPMode::ThreadSafe> Job;
		{
			FScopeLock Lock(&Mutex);
			if (!Pending.IsEmpty()) { Job = Pending[0]; Pending.RemoveAt(0); Active = Job; }
		}
		if (!Job) { Wake->Wait(); continue; }
		if (Job->Control->IsStopped()) Job->Result.ErrorMessage = StoppedError(*Job->Control);
		else Job->Result = Reader(Job->bClaude, *Job->Control);
		if (Job->Control->IsStopped()) { Job->Result = {}; Job->Result.ErrorMessage = StoppedError(*Job->Control); }
		{
			FScopeLock Lock(&Mutex);
			Active.Reset(); Completed.Add(Job.ToSharedRef());
		}
	}
	return 0;
}

bool FAgentUsageCredentialWorker::ReadFile(const FString& Path, const FAgentUsageCredentialControl& Control, FString& OutJson, FString& OutError)
{
	check(!IsInGameThread());
	OutJson.Reset(); OutError.Reset();
	if (Control.IsStopped()) { OutError = StoppedError(Control); return false; }
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!File) return false;
	const int64 Size = File->TotalSize();
	if (Size < 0 || Size > MaxCredentialBytes)
	{ OutError = TEXT("Credential file exceeded the 256 KiB limit."); return false; }
	TArray<uint8> Bytes; Bytes.SetNumUninitialized(static_cast<int32>(Size));
	for (int32 Offset = 0; Offset < Bytes.Num();)
	{
		if (Control.IsStopped()) { OutError = StoppedError(Control); return false; }
		const int32 Count = FMath::Min(16 * 1024, Bytes.Num() - Offset);
		File->Serialize(Bytes.GetData() + Offset, Count);
		if (File->IsError()) return false;
		Offset += Count;
	}
	if (Control.IsStopped()) { OutError = StoppedError(Control); return false; }
	if (IFileManager::Get().FileSize(*Path) != Size)
	{ OutError = TEXT("Credential file changed while reading. Refresh to try again."); return false; }
	if (Bytes.Num()) FFileHelper::BufferToString(OutJson, Bytes.GetData(), Bytes.Num());
	return true;
}

FAgentUsageCredentialResult FAgentUsageCredentialWorker::Read(bool bClaude, const FAgentUsageCredentialControl& Control)
{
	check(!IsInGameThread());
	FAgentUsageCredentialResult Result;
	FString Path, Json;
	if (bClaude) Path = FPaths::Combine(FPlatformProcess::UserHomeDir(), TEXT(".claude"), TEXT(".credentials.json"));
	else
	{
		const FString CodexHome = FPlatformMisc::GetEnvironmentVariable(TEXT("CODEX_HOME"));
		Path = FPaths::Combine(CodexHome.IsEmpty() ? FPaths::Combine(FPlatformProcess::UserHomeDir(), TEXT(".codex")) : CodexHome, TEXT("auth.json"));
	}
	bool bFound = ReadFile(Path, Control, Json, Result.ErrorMessage);
#if PLATFORM_MAC
	if (!bFound && bClaude && Result.ErrorMessage.IsEmpty() && !Control.IsStopped()) bFound = ReadClaudeKeychain(Control, Json, Result.ErrorMessage);
#endif
	if (Control.IsStopped()) { Result.ErrorMessage = StoppedError(Control); return Result; }
	if (!bFound)
	{
		if (Result.ErrorMessage.IsEmpty()) Result.ErrorMessage = bClaude
			? TEXT("No local Claude Code credentials found. Sign in to Claude Code, then refresh usage.")
			: TEXT("No local Codex credentials found. Sign in to Codex, then refresh usage.");
		return Result;
	}
	return Parse(bClaude, Json);
}

FAgentUsageCredentialResult FAgentUsageCredentialWorker::Parse(bool bClaude, const FString& Json)
{
	FAgentUsageCredentialResult Result;
	TSharedPtr<FJsonObject> Root;
	if (!IsBoundedCredentialJson(Json) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root)
	{
		Result.ErrorMessage = bClaude ? TEXT("Could not read Claude Code credentials. Sign in again in Claude Code, then refresh usage.")
			: TEXT("Could not read Codex credentials. Sign in again in Codex, then refresh usage."); return Result;
	}
	if (!bClaude && Root->TryGetStringField(TEXT("OPENAI_API_KEY"), Result.AccessToken) && !Result.AccessToken.IsEmpty())
	{ Result.bIsValid = true; return Result; }
	const TSharedPtr<FJsonObject>* Tokens = nullptr;
	if (!Root->TryGetObjectField(bClaude ? TEXT("claudeAiOauth") : TEXT("tokens"), Tokens) || !Tokens || !*Tokens)
	{
		Result.ErrorMessage = bClaude ? TEXT("Claude Code account credentials are missing. Sign in to Claude Code, then refresh usage.")
			: TEXT("Codex account credentials are missing. Sign in to Codex, then refresh usage."); return Result;
	}
	if (!(*Tokens)->TryGetStringField(bClaude ? TEXT("accessToken") : TEXT("access_token"), Result.AccessToken) || Result.AccessToken.IsEmpty())
	{
		Result.ErrorMessage = bClaude ? TEXT("Claude Code access token is empty. Sign in again in Claude Code, then refresh usage.")
			: TEXT("Codex access token is empty. Sign in again in Codex, then refresh usage."); return Result;
	}
	if (bClaude)
	{
		(*Tokens)->TryGetNumberField(TEXT("expiresAt"), Result.ExpiresAtEpochMs);
		(*Tokens)->TryGetStringField(TEXT("rateLimitTier"), Result.RateLimitTier);
	}
	else (*Tokens)->TryGetStringField(TEXT("account_id"), Result.AccountId);
	Result.bIsValid = true; return Result;
}
