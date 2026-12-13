// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackSessionJournal.h"

#include "Async/Async.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeLock.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace NeoStackSessionJournalPrivate
{

int64 NowUnixMs()
{
	return FDateTime::UtcNow().ToUnixTimestampDecimal() * 1000.0;
}

FString SerializeCondensed(const TSharedRef<FJsonObject>& Object)
{
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Object, Writer);
	return Out;
}

constexpr const TCHAR* DeletionIntentSuffix = TEXT(".delete-pending");

FString DeletionIntentPathForJournal(const FString& JournalPath)
{
	return JournalPath + DeletionIntentSuffix;
}

bool PersistDeletionIntent(const FString& JournalPath)
{
	const FString IntentPath = DeletionIntentPathForJournal(JournalPath);
	if (IFileManager::Get().FileExists(*IntentPath))
	{
		return true;
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(IntentPath), /*Tree*/ true);
	return FFileHelper::SaveStringToFile(TEXT("delete\n"), *IntentPath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void ClearDeletionIntent(const FString& JournalPath)
{
	IFileManager::Get().Delete(*DeletionIntentPathForJournal(JournalPath),
		/*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
}

bool DeleteJournalFile(const FString& Path)
{
	IFileManager& Files = IFileManager::Get();
	const bool bDeleted = Files.Delete(*Path, /*RequireExists*/ false,
		/*EvenReadOnly*/ true, /*Quiet*/ true);
	if (!bDeleted && Files.FileExists(*Path))
	{
		return false;
	}
	ClearDeletionIntent(Path);
	return true;
}

FCriticalSection ActiveJournalsMutex;
TMap<FString, int32> ActiveJournalCounts;

void RegisterActiveJournal(const FString& SessionId)
{
	FScopeLock Lock(&ActiveJournalsMutex);
	ActiveJournalCounts.FindOrAdd(SessionId)++;
}

void UnregisterActiveJournal(const FString& SessionId)
{
	FScopeLock Lock(&ActiveJournalsMutex);
	if (int32* Count = ActiveJournalCounts.Find(SessionId))
	{
		if (--(*Count) <= 0)
		{
			ActiveJournalCounts.Remove(SessionId);
		}
	}
}

bool DeleteInactiveJournal(const FString& Path, const FString& SessionId)
{
	// Keep the registry lock through Delete: otherwise a new journal can
	// register after the check but before the unlink and lose its live file.
	FScopeLock Lock(&ActiveJournalsMutex);
	if (ActiveJournalCounts.Contains(SessionId))
	{
		return false;
	}
	return DeleteJournalFile(Path);
}

bool UnregisterAndDeleteJournal(const FString& Path, const FString& SessionId)
{
	FScopeLock Lock(&ActiveJournalsMutex);
	if (int32* Count = ActiveJournalCounts.Find(SessionId))
	{
		if (--(*Count) <= 0)
		{
			ActiveJournalCounts.Remove(SessionId);
		}
	}
	if (ActiveJournalCounts.Contains(SessionId))
	{
		return false;
	}
	return DeleteJournalFile(Path);
}

} // namespace

struct FNeoStackSessionJournal::FIoState
{
	FCriticalSection Mutex;
	TUniquePtr<IFileHandle> Handle;
	bool bDirtySinceFlush = false;
	bool bFlushScheduled = false;
#if WITH_DEV_AUTOMATION_TESTS
	TSharedPtr<FFlushTestGate, ESPMode::ThreadSafe> FlushGate;
	int32 ScheduledFlushCount = 0;
#endif
};

FNeoStackSessionJournal::FNeoStackSessionJournal()
	: IoState(MakeShared<FIoState, ESPMode::ThreadSafe>())
{
}

bool FNeoStackSessionJournal::IsOpen() const
{
	FScopeLock Lock(&IoState->Mutex);
	return IoState->Handle.IsValid();
}

FString FNeoStackSessionJournal::SessionsDirectory()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("Sessions"));
}

FString FNeoStackSessionJournal::FilePathFor(const FString& SessionId)
{
	return FPaths::Combine(SessionsDirectory(), SessionId + TEXT(".ndjson"));
}

FString FNeoStackSessionJournal::DeletionIntentPathFor(const FString& SessionId)
{
	using namespace NeoStackSessionJournalPrivate;
	return DeletionIntentPathForJournal(FilePathFor(SessionId));
}

FNeoStackSessionJournal::~FNeoStackSessionJournal()
{
	Close();
}

bool FNeoStackSessionJournal::Create(const FString& InSessionId, const FString& AgentId, const FString& AcpSessionId, const FString& Cwd)
{
	using namespace NeoStackSessionJournalPrivate;
	check(!IoState->Handle.IsValid());
	SessionId = InSessionId;
	RegisterActiveJournal(SessionId);
	bActiveRegistered = true;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*SessionsDirectory());

	const FString FilePath = FilePathFor(SessionId);
	if (PlatformFile.FileExists(*FilePath))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] refusing to create, file already exists: %s"), *SessionId, *FilePath);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}
	// bAllowRead: the mirror backfill reads the journal while a live
	// session is still appending to it.
	IoState->Handle.Reset(PlatformFile.OpenWrite(*FilePath, /*bAppend*/ true, /*bAllowRead*/ true));
	if (!IoState->Handle.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] cannot open for write: %s"), *SessionId, *FilePath);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}

	TSharedRef<FJsonObject> Meta = MakeShared<FJsonObject>();
	Meta->SetNumberField(TEXT("schema"), SchemaVersion);
	Meta->SetStringField(TEXT("sessionId"), SessionId);
	Meta->SetStringField(TEXT("agentId"), AgentId);
	Meta->SetStringField(TEXT("acpSessionId"), AcpSessionId);
	Meta->SetStringField(TEXT("cwd"), Cwd);
	Meta->SetNumberField(TEXT("createdAt"), static_cast<double>(NowUnixMs()));

	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("meta"));
	Record->SetObjectField(TEXT("meta"), Meta);
	return Append(Record) != INDEX_NONE;
}

bool FNeoStackSessionJournal::OpenExisting(const FString& InSessionId)
{
	using namespace NeoStackSessionJournalPrivate;
	check(!IoState->Handle.IsValid());
	SessionId = InSessionId;
	RegisterActiveJournal(SessionId);
	bActiveRegistered = true;

	const FString FilePath = FilePathFor(SessionId);
	FString Content;
	if (!FFileHelper::LoadFileToString(Content, *FilePath))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] cannot open existing journal: %s"), *SessionId, *FilePath);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}

	// Continue seq from the last complete record in the file.
	TArray<FString> Lines;
	Content.ParseIntoArrayLines(Lines);
	for (int32 Index = Lines.Num() - 1; Index >= 0; --Index)
	{
		TSharedPtr<FJsonObject> Record;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Lines[Index]);
		double LastSeq = 0.0;
		if (FJsonSerializer::Deserialize(Reader, Record) && Record.IsValid() && Record->TryGetNumberField(TEXT("seq"), LastSeq))
		{
			Seq = static_cast<int64>(LastSeq);
			break;
		}
	}
	if (Seq < 0)
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] no valid records in existing journal"), *SessionId);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	IoState->Handle.Reset(PlatformFile.OpenWrite(*FilePath, /*bAppend*/ true, /*bAllowRead*/ true));
	if (!IoState->Handle.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] cannot reopen for append: %s"), *SessionId, *FilePath);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}
	return true;
}

bool FNeoStackSessionJournal::CreateFromServerRows(const FString& InSessionId, const TArray<TSharedPtr<FJsonValue>>& Rows)
{
	using namespace NeoStackSessionJournalPrivate;
	check(!IoState->Handle.IsValid());
	SessionId = InSessionId;
	RegisterActiveJournal(SessionId);
	bActiveRegistered = true;

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*SessionsDirectory());

	const FString FilePath = FilePathFor(SessionId);
	if (PlatformFile.FileExists(*FilePath))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] refusing to seed, file already exists: %s"), *SessionId, *FilePath);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}
	IoState->Handle.Reset(PlatformFile.OpenWrite(*FilePath, /*bAppend*/ true, /*bAllowRead*/ true));
	if (!IoState->Handle.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] cannot open for seed: %s"), *SessionId, *FilePath);
		UnregisterActiveJournal(SessionId);
		bActiveRegistered = false;
		return false;
	}

	for (const TSharedPtr<FJsonValue>& Value : Rows)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		double RowSeq = 0.0;
		if (!Value.IsValid() || !Value->TryGetObject(Row) ||
			!(*Row)->TryGetNumberField(TEXT("seq"), RowSeq))
		{
			continue;
		}
		// Wire row → journal line: {seq, ts, kind, ...payload fields}.
		const TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
		Line->SetNumberField(TEXT("seq"), RowSeq);
		double Ts = 0.0;
		(*Row)->TryGetNumberField(TEXT("ts"), Ts);
		Line->SetNumberField(TEXT("ts"), Ts);
		FString Kind;
		(*Row)->TryGetStringField(TEXT("kind"), Kind);
		Line->SetStringField(TEXT("kind"), Kind);
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		if ((*Row)->TryGetObjectField(TEXT("payload"), Payload))
		{
			for (const auto& Field : (*Payload)->Values)
			{
				Line->SetField(Field.Key, Field.Value);
			}
		}
		const FString Text = SerializeCondensed(Line) + TEXT("\n");
		FTCHARToUTF8 Utf8(*Text, Text.Len());
		if (!IoState->Handle->Write(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()))
		{
			UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] seed write failed at seq %.0f"), *SessionId, RowSeq);
			Close();
			return false;
		}
		Seq = FMath::Max(Seq, static_cast<int64>(RowSeq));
	}
	IoState->bDirtySinceFlush = true;
	FlushToDisk();
	return Seq >= 0;
}

int64 FNeoStackSessionJournal::Append(const TSharedRef<FJsonObject>& Record)
{
	using namespace NeoStackSessionJournalPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_JournalAppend);
	FScopeLock Lock(&IoState->Mutex);
	if (!IoState->Handle.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] append on closed journal"), *SessionId);
		return INDEX_NONE;
	}

	const int64 RecordSeq = Seq + 1;
	Record->SetNumberField(TEXT("seq"), static_cast<double>(RecordSeq));
	Record->SetNumberField(TEXT("ts"), static_cast<double>(NowUnixMs()));

	const FString Line = SerializeCondensed(Record) + TEXT("\n");
	FTCHARToUTF8 Utf8(*Line, Line.Len());
	if (!IoState->Handle->Write(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[journal:%s] write failed at seq %lld (disk full?)"), *SessionId, RecordSeq);
		return INDEX_NONE;
	}
	// The write lands synchronously in the OS page cache. Physical sync is a
	// worker operation, but the generic file handle still requires this mutex:
	// its Flush implementation may inspect mutable Write bookkeeping/buffers.
	IoState->bDirtySinceFlush = true;
	Seq = RecordSeq;
	return RecordSeq;
}

void FNeoStackSessionJournal::FlushToDisk()
{
	bool bShouldFlush = false;
	{
		FScopeLock Lock(&IoState->Mutex);
		bShouldFlush = IoState->Handle.IsValid() && IoState->bDirtySinceFlush && !IoState->bFlushScheduled;
		if (bShouldFlush)
		{
			IoState->bFlushScheduled = true;
#if WITH_DEV_AUTOMATION_TESTS
			++IoState->ScheduledFlushCount;
#endif
		}
	}
	if (bShouldFlush)
	{
		const TSharedRef<FIoState, ESPMode::ThreadSafe> State = IoState;
		const FString FlushSessionId = SessionId;
		Async(EAsyncExecution::ThreadPool, [State, FlushSessionId]()
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_JournalFlush);
#if WITH_DEV_AUTOMATION_TESTS
			TSharedPtr<FFlushTestGate, ESPMode::ThreadSafe> Gate;
			{ FScopeLock Lock(&State->Mutex); Gate = State->FlushGate; }
			if (Gate) { Gate->Entered->Trigger(); Gate->Release->Wait(); }
#endif
			{
				FScopeLock Lock(&State->Mutex);
				if (State->Handle.IsValid() && State->bDirtySinceFlush)
				{
					if (State->Handle->Flush())
					{
						State->bDirtySinceFlush = false;
					}
					else
					{
						UE_LOG(LogNeoStackAI, Warning, TEXT("[journal:%s] flush failed; dirty data will be retried"), *FlushSessionId);
					}
				}
				State->bFlushScheduled = false;
			}
#if WITH_DEV_AUTOMATION_TESTS
			if (Gate) Gate->Finished->Trigger();
#endif
		});
	}
}

bool FNeoStackSessionJournal::Delete()
{
	using namespace NeoStackSessionJournalPrivate;
	const FString Path = FilePathFor(SessionId);
	if (!PersistDeletionIntent(Path))
	{
		UE_LOG(LogNeoStackAI, Error,
			TEXT("[journal:%s] could not persist deletion intent; journal retained for retry"),
			*SessionId);
		return false;
	}
	const FString ClosingSessionId = SessionId;
	const bool bWasActiveRegistered = bActiveRegistered;
	bActiveRegistered = false;
	{ FScopeLock Lock(&IoState->Mutex); IoState->bDirtySinceFlush = false; }
	bDeleteScheduled = true;
	const TSharedRef<FIoState, ESPMode::ThreadSafe> State = IoState;
	Async(EAsyncExecution::ThreadPool, [State, Path, ClosingSessionId, bWasActiveRegistered]()
	{
		FScopeLock Lock(&State->Mutex);
		State->Handle.Reset();
		const bool bDeleted = bWasActiveRegistered
			? UnregisterAndDeleteJournal(Path, ClosingSessionId)
			: DeleteInactiveJournal(Path, ClosingSessionId);
		if (!bDeleted)
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("[journal:%s] unlink failed; durable deletion marker retained"),
				*ClosingSessionId);
		}
	});
	// Success means the intent is durable. The unlink intentionally remains on
	// the worker so an authoritative remote delete cannot hitch the game thread.
	return true;
}

bool FNeoStackSessionJournal::DeleteClosed(const FString& InSessionId)
{
	using namespace NeoStackSessionJournalPrivate;
	const FString Path = FilePathFor(InSessionId);
	return PersistDeletionIntent(Path) && DeleteInactiveJournal(Path, InSessionId);
}

int32 FNeoStackSessionJournal::RetryPendingDeletions(const FString& Directory)
{
	using namespace NeoStackSessionJournalPrivate;
	TArray<FString> Names;
	IFileManager& Files = IFileManager::Get();
	Files.FindFiles(Names,
		*FPaths::Combine(Directory, FString(TEXT("*.ndjson")) + DeletionIntentSuffix),
		/*Files*/ true, /*Directories*/ false);
	int32 Removed = 0;
	for (const FString& Name : Names)
	{
		if (!Name.EndsWith(DeletionIntentSuffix))
		{
			continue;
		}
		const FString JournalName = Name.LeftChop(FCString::Strlen(DeletionIntentSuffix));
		const FString SessionId = FPaths::GetBaseFilename(JournalName);
		if (DeleteInactiveJournal(FPaths::Combine(Directory, JournalName), SessionId))
		{
			++Removed;
		}
	}
	return Removed;
}

int32 FNeoStackSessionJournal::PruneClosedSessions(
	const TSet<FString>& ActiveSessionIds,
	int64 MaxBytes)
{
	return PruneDirectory(SessionsDirectory(), ActiveSessionIds, MaxBytes);
}

int32 FNeoStackSessionJournal::PruneDirectory(
	const FString& Directory,
	const TSet<FString>& ActiveSessionIds,
	int64 MaxBytes)
{
	using namespace NeoStackSessionJournalPrivate;
	// Deletion tombstones are stronger than the size cap and survive editor
	// restarts. Retry them before selecting ordinary closed-journal candidates.
	RetryPendingDeletions(Directory);
	struct FJournalFile
	{
		FString Path;
		FString SessionId;
		int64 Size = 0;
		FDateTime Modified;
	};
	TArray<FString> Names;
	IFileManager& Files = IFileManager::Get();
	Files.FindFiles(Names, *FPaths::Combine(Directory, TEXT("*.ndjson")),
		/*Files*/ true, /*Directories*/ false);
	TArray<FJournalFile> Closed;
	int64 TotalBytes = 0;
	for (const FString& Name : Names)
	{
		const FString Path = FPaths::Combine(Directory, Name);
		const int64 Size = FMath::Max<int64>(0, Files.FileSize(*Path));
		TotalBytes += Size;
		const FString SessionId = FPaths::GetBaseFilename(Name);
		if (!ActiveSessionIds.Contains(SessionId))
		{
			Closed.Add({Path, SessionId, Size, Files.GetTimeStamp(*Path)});
		}
	}
	Closed.Sort([](const FJournalFile& A, const FJournalFile& B)
	{
		return A.Modified < B.Modified;
	});
	int32 Removed = 0;
	for (const FJournalFile& Candidate : Closed)
	{
		if (TotalBytes <= MaxBytes)
		{
			break;
		}
		if (DeleteInactiveJournal(Candidate.Path, Candidate.SessionId))
		{
			TotalBytes -= Candidate.Size;
			++Removed;
		}
	}
	return Removed;
}

bool FNeoStackSessionJournal::ReadRecords(const FString& InSessionId, TArray<TSharedPtr<FJsonValue>>& OutRecords)
{
	// The mirror backfills from a journal whose writer handle is still open.
	// On Windows a reader must explicitly share with that writer
	// (FILE_SHARE_WRITE) or CreateFile fails with a sharing violation. The
	// writer already opens with bAllowRead.
	FString Content;
	if (!FFileHelper::LoadFileToString(Content, *FilePathFor(InSessionId),
			FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
	{
		return false;
	}
	TArray<FString> Lines;
	Content.ParseIntoArrayLines(Lines);
	OutRecords.Reserve(OutRecords.Num() + Lines.Num());
	for (const FString& Line : Lines)
	{
		TSharedPtr<FJsonObject> Record;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
		if (FJsonSerializer::Deserialize(Reader, Record) && Record.IsValid())
		{
			OutRecords.Add(MakeShared<FJsonValueObject>(Record));
		}
	}
	return true;
}

void FNeoStackSessionJournal::Close(bool bScheduleFlush)
{
	using namespace NeoStackSessionJournalPrivate;
	if (bDeleteScheduled)
	{
		return;
	}
	const FString ClosingSessionId = SessionId;
	const bool bWasActiveRegistered = bActiveRegistered;
	bActiveRegistered = false;
	bool bHasHandle = false;
	{
		FScopeLock Lock(&IoState->Mutex);
		bHasHandle = IoState->Handle.IsValid();
		IoState->bDirtySinceFlush = false;
		if (bHasHandle && !bScheduleFlush)
		{
			IoState->Handle.Reset();
		}
	}
	if (bHasHandle && !bScheduleFlush && bWasActiveRegistered)
	{
		UnregisterActiveJournal(ClosingSessionId);
	}
	if (bHasHandle && bScheduleFlush)
	{
		const TSharedRef<FIoState, ESPMode::ThreadSafe> State = IoState;
		Async(EAsyncExecution::ThreadPool, [State, ClosingSessionId, bWasActiveRegistered]()
		{
			FScopeLock Lock(&State->Mutex);
			if (State->Handle.IsValid())
			{
				State->Handle->Flush();
				State->Handle.Reset();
			}
			if (bWasActiveRegistered)
			{
				UnregisterActiveJournal(ClosingSessionId);
			}
		});
	}
	else if (!bHasHandle && bWasActiveRegistered)
	{
		UnregisterActiveJournal(ClosingSessionId);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void FNeoStackSessionJournal::SetFlushGateForTest(const TSharedPtr<FFlushTestGate, ESPMode::ThreadSafe>& Gate)
{
	FScopeLock Lock(&IoState->Mutex);
	IoState->FlushGate = Gate;
}

int32 FNeoStackSessionJournal::ScheduledFlushCountForTest() const
{
	FScopeLock Lock(&IoState->Mutex);
	return IoState->ScheduledFlushCount;
}
#endif
