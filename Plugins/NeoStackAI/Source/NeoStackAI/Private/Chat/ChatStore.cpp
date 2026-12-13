// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Chat/ChatStore.h"
#include "AgentRuntime/PromptPresentation.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "NativeChat/NativeChatJson.h"
#include "Algo/Reverse.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "NeoStackAIModule.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Hash/Blake3.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
FString RoleToString(EACPMessageRole Role)
{
	switch (Role)
	{
	case EACPMessageRole::User: return TEXT("user");
	case EACPMessageRole::Assistant: return TEXT("assistant");
	case EACPMessageRole::System: return TEXT("system");
	default: return TEXT("unknown");
	}
}

EACPMessageRole RoleFromString(const FString& Role)
{
	if (Role == TEXT("assistant")) return EACPMessageRole::Assistant;
	if (Role == TEXT("system")) return EACPMessageRole::System;
	return EACPMessageRole::User;
}

FString BlockTypeToString(EACPContentBlockType Type)
{
	switch (Type)
	{
	case EACPContentBlockType::Text: return TEXT("text");
	case EACPContentBlockType::Thought: return TEXT("thought");
	case EACPContentBlockType::ToolCall: return TEXT("tool_call");
	case EACPContentBlockType::ToolResult: return TEXT("tool_result");
	case EACPContentBlockType::Image: return TEXT("image");
	case EACPContentBlockType::Error: return TEXT("error");
	case EACPContentBlockType::System: return TEXT("system");
	default: return TEXT("text");
	}
}

// 2s, 4, 8, … capped at 60. Shift rather than Pow so a long-lived editor
// cannot walk the exponent into an infinity.
double OpenRetryDelaySeconds(int32 ConsecutiveFailures)
{
	const int32 Shift = FMath::Clamp(ConsecutiveFailures - 1, 0, 5);
	return FMath::Min(2.0 * static_cast<double>(1 << Shift), 60.0);
}

EACPContentBlockType BlockTypeFromString(const FString& Type)
{
	if (Type == TEXT("thought")) return EACPContentBlockType::Thought;
	if (Type == TEXT("tool_call")) return EACPContentBlockType::ToolCall;
	if (Type == TEXT("tool_result")) return EACPContentBlockType::ToolResult;
	if (Type == TEXT("image")) return EACPContentBlockType::Image;
	if (Type == TEXT("error")) return EACPContentBlockType::Error;
	if (Type == TEXT("system")) return EACPContentBlockType::System;
	return EACPContentBlockType::Text;
}

}

FNeoStackChatStore& FNeoStackChatStore::Get()
{
	static FNeoStackChatStore Instance;
	return Instance;
}

FNeoStackChatStore::~FNeoStackChatStore() = default;

bool FNeoStackChatStore::DiscardDatabase()
{
	if (!Database.IsValid())
	{
		return true;
	}
	// ~FSQLiteDatabase asserts `checkf(!Database, "Destructor called while an
	// SQLite database was still open")`, so the handle must be closed before
	// the TUniquePtr lets go of it, including on the error paths.
	// A failed Open() needs no Close: UE closes and nulls a partially opened
	// handle itself. Close() only nulls on SQLITE_OK, so a refusal (a prepared
	// statement outliving its scope) leaves the handle live and we must NOT
	// destroy it — say so, and let the caller try again later.
	if (Database->IsValid() && !Database->Close())
	{
		return false;
	}
	Database.Reset();
	StoreGeneration = FGuid::NewGuid();
	bSnapshotRevisionReady = false;
	bSnapshotActivationAttempted = false;
	return true;
}

double FNeoStackChatStore::ScheduleOpenRetry()
{
	++ConsecutiveOpenFailures;
	const double Delay = OpenRetryDelaySeconds(ConsecutiveOpenFailures);
	// Measure the backoff from after the failed I/O: MakeDirectory and Open can
	// block for a long time on the drives this backoff exists for, so a deadline
	// computed beforehand could already have passed by the time we return.
	NextOpenAttemptSeconds = FPlatformTime::Seconds() + Delay;
	return Delay;
}

void FNeoStackChatStore::Shutdown()
{
	FScopeLock Scope(&Lock);
	if (!DiscardDatabase())
	{
		UE_LOG(LogNeoStackAI, Error,
			TEXT("ChatStore: database refused to close during shutdown; leaking the handle rather than "
				 "tripping the open-database assert in ~FSQLiteDatabase."));
		(void)Database.Release();
	}
	bInitialized = false;
	// A re-Initialize after shutdown must not inherit a pending backoff.
	NextOpenAttemptSeconds = 0.0;
	ConsecutiveOpenFailures = 0;
}

bool FNeoStackChatStore::Initialize()
{
	FScopeLock Scope(&Lock);
	return OpenIfNeeded();
}

bool FNeoStackChatStore::IsAvailable()
{
	FScopeLock Scope(&Lock);
	return OpenIfNeeded();
}

bool FNeoStackChatStore::OpenIfNeeded()
{
	if (bInitialized && Database.IsValid() && Database->IsValid())
	{
		return true;
	}

	// Backoff gate. Cheap and first: this is the branch every store call takes
	// while the database is unavailable, and the whole point is that it costs
	// nothing. 2s doubling to a 60s ceiling — long enough that a broken
	// database stops dominating the frame, short enough that a user who fixes
	// it (deletes a stale -wal, closes a second editor) gets it back without
	// restarting.
	const double Now = FPlatformTime::Seconds();
	if (Now < NextOpenAttemptSeconds)
	{
		return false;
	}

	const FString DbPath = GetDatabasePath();

	// Clear any handle a previous attempt could not close. Assigning over a
	// live TUniquePtr destroys the old database, which is exactly the assert
	// being avoided — so this has to happen before MakeUnique, not after.
	if (!DiscardDatabase())
	{
		const double Delay = ScheduleOpenRetry();
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("ChatStore: a previous database handle will not close, so it cannot be replaced "
				 "(a prepared statement outlived its scope). Retrying in %.0fs."),
			Delay);
		return false;
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(DbPath), true);

	Database = MakeUnique<FSQLiteDatabase>();
	if (!Database->Open(*DbPath, ESQLiteDatabaseOpenMode::ReadWriteCreate))
	{
		const FString LastError = Database->GetLastError();
		Database.Reset(); // Open() already closed and nulled the handle.
		bInitialized = false;

		const double Delay = ScheduleOpenRetry();

		// Log once, with the causes worth checking; repeating it per call
		// would bury the log.
		if (ConsecutiveOpenFailures == 1)
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("ChatStore: failed to open %s: %s. Chat history will not persist this session. "
					 "Common causes: the project lives on OneDrive/Dropbox/a network share (SQLite WAL "
					 "cannot lock there), a stale chat_history.sqlite-wal/-shm from a previous crash, or a "
					 "second editor open on this project. Retrying in the background."),
				*DbPath, *LastError);
		}
		else
		{
			UE_LOG(LogNeoStackAI, Verbose,
				TEXT("ChatStore: open still failing (attempt %d), next retry in %.0fs: %s"),
				ConsecutiveOpenFailures, Delay, *LastError);
		}
		return false;
	}

	bInitialized = CreateSchema();
	if (bInitialized)
	{
		StoreGeneration = FGuid::NewGuid();
		// Shutdown may have released a handle which refused to close; in that
		// case DiscardDatabase saw no owned handle and could not reset readiness.
		// Every newly opened handle requires its own activation/schema proof.
		bSnapshotRevisionReady = false;
		bSnapshotActivationAttempted = false;
	}
	if (!bInitialized)
	{
		// Open succeeded but the schema step did not — the WAL pragma is the
		// one that fails on a synced drive. Back off on this path too, or the
		// hammering just moves one line down. The handle is live here, so
		// DiscardDatabase must close it before the TUniquePtr releases it; it
		// holds the handle if it cannot.
		const FString SchemaError = Database.IsValid() ? Database->GetLastError() : FString();
		(void)DiscardDatabase();
		const double Delay = ScheduleOpenRetry();

		// Log this path: it is the one a synced drive takes — the file opens,
		// then journal_mode=WAL cannot take its lock — and so the most
		// diagnosable failure here.
		if (ConsecutiveOpenFailures == 1)
		{
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("ChatStore: opened %s but could not set up its schema: %s. Chat history will not "
					 "persist this session. This is what a project on OneDrive/Dropbox/a network share "
					 "looks like — SQLite's WAL journal cannot lock there. Retrying in the background."),
				*DbPath, *SchemaError);
		}
		else
		{
			UE_LOG(LogNeoStackAI, Verbose,
				TEXT("ChatStore: schema setup still failing (attempt %d), next retry in %.0fs: %s"),
				ConsecutiveOpenFailures, Delay, *SchemaError);
		}
		return false;
	}

	if (ConsecutiveOpenFailures > 0)
	{
		UE_LOG(LogNeoStackAI, Log,
			TEXT("ChatStore: opened %s after %d failed attempt(s); chat history is persisting again."),
			*DbPath, ConsecutiveOpenFailures);
	}
	ConsecutiveOpenFailures = 0;
	NextOpenAttemptSeconds = 0.0;
	return true;
}

bool FNeoStackChatStore::CreateSchema()
{
	check(Database.IsValid());

	// Request WAL with NORMAL synchronization. SQLite can successfully execute
	// this pragma while retaining rollback journaling when the active VFS lacks
	// shared memory (for example UE's unreal-fs). Do not infer the effective mode
	// or per-commit synchronization cost from Execute's success alone.
	return Database->Execute(TEXT("PRAGMA journal_mode=WAL;"))
		&& Database->Execute(TEXT("PRAGMA synchronous=NORMAL;"))
		&& Database->Execute(TEXT("PRAGMA foreign_keys=ON;"))
		&& Database->Execute(TEXT(
			"CREATE TABLE IF NOT EXISTS chat_sessions ("
			"session_id TEXT PRIMARY KEY,"
			"agent_name TEXT NOT NULL,"
			"agent_session_id TEXT,"
			"title TEXT,"
			"created_at TEXT,"
			"last_modified_at TEXT,"
			"message_count INTEGER NOT NULL DEFAULT 0,"
			"model_id TEXT,"
			"has_custom_title INTEGER NOT NULL DEFAULT 0,"
			"is_deleted INTEGER NOT NULL DEFAULT 0"
			");"))
		&& Database->Execute(TEXT("CREATE INDEX IF NOT EXISTS idx_chat_sessions_modified ON chat_sessions(last_modified_at DESC);"))
		// Legacy one-blob-per-session table; still read (and lazily migrated)
		// by LoadMessages for databases written before chat_messages_v2.
		&& Database->Execute(TEXT(
			"CREATE TABLE IF NOT EXISTS chat_messages ("
			"session_id TEXT PRIMARY KEY,"
			"messages_json TEXT NOT NULL,"
			"preview TEXT,"
			"updated_at TEXT,"
			"FOREIGN KEY(session_id) REFERENCES chat_sessions(session_id) ON DELETE CASCADE"
			");"))
		&& Database->Execute(TEXT(
			"CREATE TABLE IF NOT EXISTS chat_messages_v2 ("
			"session_id TEXT NOT NULL,"
			"message_index INTEGER NOT NULL,"
			"message_json TEXT NOT NULL,"
			"updated_at TEXT,"
			"PRIMARY KEY(session_id, message_index),"
			"FOREIGN KEY(session_id) REFERENCES chat_sessions(session_id) ON DELETE CASCADE"
			");"))
		&& Database->Execute(TEXT(
			"CREATE TABLE IF NOT EXISTS provider_bindings ("
			"session_id TEXT PRIMARY KEY,"
			"provider_id TEXT,"
			"transport TEXT,"
			"agent_config_id TEXT,"
			"resume_cursor_json TEXT,"
			"runtime_payload_json TEXT,"
			"status TEXT,"
			"last_seen_at TEXT,"
			"FOREIGN KEY(session_id) REFERENCES chat_sessions(session_id) ON DELETE CASCADE"
			");"));
}

FString FNeoStackChatStore::GetDatabasePath() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (!SnapshotTestDatabasePath.IsEmpty()) return SnapshotTestDatabasePath;
#endif
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("chat_history.sqlite"));
}

bool FNeoStackChatStore::UpsertSession(const FACPSessionMetadata& Metadata)
{
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded() || !UpsertSessionInternal(Metadata)) return false;
	++ProducerWriteEpochs.FindOrAdd(Metadata.SessionId);
	return true;
}

bool FNeoStackChatStore::UpsertSessionInternal(const FACPSessionMetadata& Metadata, bool bRequireDone)
{

	// Streaming/replay snapshots can predate an asynchronous rename, including
	// a previous custom title. Only RenameStoredSession changes a stored custom
	// title; ordinary snapshot upserts must not undo that committed user action.
	FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT(
		"INSERT INTO chat_sessions "
		"(session_id, agent_name, agent_session_id, title, created_at, last_modified_at, message_count, model_id, has_custom_title, is_deleted) "
		"VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, 0) "
		"ON CONFLICT(session_id) DO UPDATE SET "
		"agent_name=excluded.agent_name,"
		"agent_session_id=excluded.agent_session_id,"
		"title=CASE WHEN chat_sessions.has_custom_title=1 THEN chat_sessions.title ELSE excluded.title END,"
		"created_at=excluded.created_at,"
		"last_modified_at=excluded.last_modified_at,"
		"message_count=excluded.message_count,"
		"model_id=excluded.model_id,"
		"has_custom_title=CASE WHEN chat_sessions.has_custom_title=1 THEN 1 ELSE excluded.has_custom_title END,"
		"is_deleted=0;"));
	if (!Statement.IsValid()) return false;

	Statement.SetBindingValueByIndex(1, Metadata.SessionId);
	Statement.SetBindingValueByIndex(2, Metadata.AgentName);
	Statement.SetBindingValueByIndex(3, Metadata.AgentSessionId);
	Statement.SetBindingValueByIndex(4, Metadata.Title);
	Statement.SetBindingValueByIndex(5, Metadata.CreatedAt.ToIso8601());
	Statement.SetBindingValueByIndex(6, Metadata.LastModifiedAt.ToIso8601());
	Statement.SetBindingValueByIndex(7, Metadata.MessageCount);
	Statement.SetBindingValueByIndex(8, Metadata.ModelId);
	Statement.SetBindingValueByIndex(9, Metadata.bHasCustomTitle ? 1 : 0);
	return bRequireDone ? StepSnapshotStatement(Statement) == ESQLitePreparedStatementStepResult::Done : Statement.Execute();
}

bool FNeoStackChatStore::MarkSessionDeleted(const FString& SessionId)
{
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded()) return false;

	// Persist a tombstone even when a queued create has not reached SQLite.
	FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT("INSERT INTO chat_sessions(session_id,agent_name,is_deleted) VALUES(?1,'',1) ON CONFLICT(session_id) DO UPDATE SET is_deleted=1;"));
	if (!Statement.IsValid()) return false;
	Statement.SetBindingValueByIndex(1, SessionId);
	if (StepSnapshotStatement(Statement) != ESQLitePreparedStatementStepResult::Done) return false;
	++ProducerWriteEpochs.FindOrAdd(SessionId);
	return true;
}

bool FNeoStackChatStore::RenameStoredSession(const FACPSessionMetadata& KnownMetadata, const FString& NewTitle)
{
	if (KnownMetadata.SessionId.IsEmpty() || NewTitle.TrimStartAndEnd().IsEmpty()) return false;
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded() || !Database->Execute(TEXT("BEGIN IMMEDIATE;"))) return false;
	FNeoStackStoredHistoryBaseline BeforeMutation;
	const auto* ProducerOwner = ProducerWriteOwnership.Find(KnownMetadata.SessionId);
	const bool bOwnedBefore = ProducerOwner && ProducerOwner->Epoch == ProducerWriteEpochs.FindRef(KnownMetadata.SessionId)
		&& CaptureHistoryBaselineInternal(KnownMetadata.SessionId, BeforeMutation) == ENeoStackStoredSnapshotResult::Ready
		&& ProducerOwner->Baseline.StoreGeneration == BeforeMutation.StoreGeneration
		&& ProducerOwner->Baseline.MutationRevision == BeforeMutation.MutationRevision;

	bool bOk = false;
	{
		// Catalog rows need not have been opened locally. DO NOTHING preserves a
		// tombstone, and the guarded UPDATE cannot resurrect it.
		auto Insert = Database->PrepareStatement(TEXT(
			"INSERT INTO chat_sessions (session_id, agent_name, agent_session_id, title, created_at, last_modified_at, message_count, model_id, has_custom_title, is_deleted) "
			"VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, 0, 0) ON CONFLICT(session_id) DO NOTHING;"));
		if (Insert.IsValid())
		{
			Insert.SetBindingValueByIndex(1, KnownMetadata.SessionId);
			Insert.SetBindingValueByIndex(2, KnownMetadata.AgentName);
			Insert.SetBindingValueByIndex(3, KnownMetadata.AgentSessionId);
			Insert.SetBindingValueByIndex(4, KnownMetadata.Title);
			Insert.SetBindingValueByIndex(5, KnownMetadata.CreatedAt.ToIso8601());
			Insert.SetBindingValueByIndex(6, KnownMetadata.LastModifiedAt.ToIso8601());
			Insert.SetBindingValueByIndex(7, KnownMetadata.MessageCount);
			Insert.SetBindingValueByIndex(8, KnownMetadata.ModelId);
			bOk = Insert.Execute();
		}
	}
	if (bOk)
	{
		auto Update = Database->PrepareStatement(TEXT("UPDATE chat_sessions SET title=?2, has_custom_title=1 WHERE session_id=?1 AND is_deleted=0;"));
		bOk = Update.IsValid();
		if (bOk)
		{
			Update.SetBindingValueByIndex(1, KnownMetadata.SessionId);
			Update.SetBindingValueByIndex(2, NewTitle.TrimStartAndEnd());
			bOk = Update.Execute();
		}
	}
	if (bOk)
	{
		int32 Changed = 0;
		const int64 Rows = Database->Execute(TEXT("SELECT changes();"), [&Changed](const FSQLitePreparedStatement& Row)
		{
			Row.GetColumnValueByIndex(0, Changed);
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		});
		bOk = Rows >= 0 && Changed == 1;
	}
	FNeoStackStoredHistoryBaseline CommittedBaseline;
	const bool bTransferOwner = bOwnedBefore && CaptureHistoryBaselineInternal(KnownMetadata.SessionId, CommittedBaseline) == ENeoStackStoredSnapshotResult::Ready;
	if (bOk && Database->Execute(TEXT("COMMIT;")))
	{
		const uint64 Epoch = ++ProducerWriteEpochs.FindOrAdd(KnownMetadata.SessionId);
		if (bTransferOwner)
		{
			FProducerWriteOwnership Owner; Owner.Epoch = Epoch; Owner.Baseline = MoveTemp(CommittedBaseline);
			ProducerWriteOwnership.Add(KnownMetadata.SessionId, MoveTemp(Owner));
		}
		return true;
	}
	Database->Execute(TEXT("ROLLBACK;"));
	return false;
}

bool FNeoStackChatStore::LoadSession(const FString& SessionId, FACPSessionMetadata& OutMetadata)
{
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded()) return false;

	FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT(
		"SELECT session_id, agent_name, agent_session_id, title, created_at, last_modified_at, message_count, model_id, has_custom_title "
		"FROM chat_sessions WHERE session_id=?1 AND is_deleted=0;"));
	if (!Statement.IsValid()) return false;

	Statement.SetBindingValueByIndex(1, SessionId);
	bool bFound = false;
	Statement.Execute([&](const FSQLitePreparedStatement& Row)
	{
		FString CreatedAt;
		FString LastModifiedAt;
		int32 HasCustomTitle = 0;
		Row.GetColumnValueByIndex(0, OutMetadata.SessionId);
		Row.GetColumnValueByIndex(1, OutMetadata.AgentName);
		Row.GetColumnValueByIndex(2, OutMetadata.AgentSessionId);
		Row.GetColumnValueByIndex(3, OutMetadata.Title);
		Row.GetColumnValueByIndex(4, CreatedAt);
		Row.GetColumnValueByIndex(5, LastModifiedAt);
		Row.GetColumnValueByIndex(6, OutMetadata.MessageCount);
		Row.GetColumnValueByIndex(7, OutMetadata.ModelId);
		Row.GetColumnValueByIndex(8, HasCustomTitle);
		FDateTime::ParseIso8601(*CreatedAt, OutMetadata.CreatedAt);
		FDateTime::ParseIso8601(*LastModifiedAt, OutMetadata.LastModifiedAt);
		OutMetadata.bHasCustomTitle = HasCustomTitle != 0;
		bFound = true;
		return ESQLitePreparedStatementExecuteRowResult::Stop;
	});
	return bFound;
}

TArray<FNeoStackStoredSession> FNeoStackChatStore::ListSessions()
{
	FScopeLock Scope(&Lock);
	TArray<FNeoStackStoredSession> Result;
	if (!OpenIfNeeded()) return Result;

	Database->Execute(TEXT(
		"SELECT session_id, agent_name, agent_session_id, title, created_at, last_modified_at, message_count, model_id, has_custom_title, is_deleted "
		"FROM chat_sessions WHERE is_deleted=0 ORDER BY last_modified_at DESC;"),
		[&](const FSQLitePreparedStatement& Row)
		{
			FNeoStackStoredSession Stored;
			FString CreatedAt;
			FString LastModifiedAt;
			int32 HasCustomTitle = 0;
			int32 IsDeleted = 0;
			Row.GetColumnValueByIndex(0, Stored.Metadata.SessionId);
			Row.GetColumnValueByIndex(1, Stored.Metadata.AgentName);
			Row.GetColumnValueByIndex(2, Stored.Metadata.AgentSessionId);
			Row.GetColumnValueByIndex(3, Stored.Metadata.Title);
			Row.GetColumnValueByIndex(4, CreatedAt);
			Row.GetColumnValueByIndex(5, LastModifiedAt);
			Row.GetColumnValueByIndex(6, Stored.Metadata.MessageCount);
			Row.GetColumnValueByIndex(7, Stored.Metadata.ModelId);
			Row.GetColumnValueByIndex(8, HasCustomTitle);
			Row.GetColumnValueByIndex(9, IsDeleted);
			FDateTime::ParseIso8601(*CreatedAt, Stored.Metadata.CreatedAt);
			FDateTime::ParseIso8601(*LastModifiedAt, Stored.Metadata.LastModifiedAt);
			Stored.Metadata.bHasCustomTitle = HasCustomTitle != 0;
			Stored.bIsDeleted = IsDeleted != 0;
			Result.Add(MoveTemp(Stored));
			return ESQLitePreparedStatementExecuteRowResult::Continue;
		});
	return Result;
}

bool FNeoStackChatStore::ListSessionsPage(const FString& Search, int32 Offset, int32 Limit,
	TArray<FNeoStackStoredSession>& OutSessions, bool& bHasMore)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_StoredSessionPage);
	FScopeLock Scope(&Lock);
	OutSessions.Reset(); bHasMore = false;
	if (!OpenIfNeeded()) return false;
	const int32 PageSize = FMath::Clamp(Limit, 1, 200);
	FString Pattern = Search.Left(256);
	Pattern.ReplaceInline(TEXT("\\"), TEXT("\\\\"));
	Pattern.ReplaceInline(TEXT("%"), TEXT("\\%"));
	Pattern.ReplaceInline(TEXT("_"), TEXT("\\_"));
	Pattern = TEXT("%") + Pattern + TEXT("%");
	FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT(
		"SELECT session_id, agent_name, agent_session_id, title, created_at, last_modified_at, message_count, model_id, has_custom_title "
		"FROM chat_sessions WHERE is_deleted=0 AND title LIKE ?1 ESCAPE '\\' "
		"ORDER BY last_modified_at DESC, session_id DESC LIMIT ?2 OFFSET ?3;"));
	if (!Statement.IsValid()) return false;
	Statement.SetBindingValueByIndex(1, Pattern);
	Statement.SetBindingValueByIndex(2, PageSize + 1);
	Statement.SetBindingValueByIndex(3, FMath::Max(0, Offset));
	const int64 ReadRows = Statement.Execute([&](const FSQLitePreparedStatement& Row)
	{
		if (OutSessions.Num() == PageSize)
		{
			bHasMore = true;
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		}
		FNeoStackStoredSession Stored;
		FString CreatedAt, ModifiedAt;
		int32 CustomTitle = 0;
		Row.GetColumnValueByIndex(0, Stored.Metadata.SessionId);
		Row.GetColumnValueByIndex(1, Stored.Metadata.AgentName);
		Row.GetColumnValueByIndex(2, Stored.Metadata.AgentSessionId);
		Row.GetColumnValueByIndex(3, Stored.Metadata.Title);
		Row.GetColumnValueByIndex(4, CreatedAt);
		Row.GetColumnValueByIndex(5, ModifiedAt);
		Row.GetColumnValueByIndex(6, Stored.Metadata.MessageCount);
		Row.GetColumnValueByIndex(7, Stored.Metadata.ModelId);
		Row.GetColumnValueByIndex(8, CustomTitle);
		FDateTime::ParseIso8601(*CreatedAt, Stored.Metadata.CreatedAt);
		FDateTime::ParseIso8601(*ModifiedAt, Stored.Metadata.LastModifiedAt);
		Stored.Metadata.bHasCustomTitle = CustomTitle != 0;
		OutSessions.Add(MoveTemp(Stored));
		return ESQLitePreparedStatementExecuteRowResult::Continue;
	});
	if (ReadRows < 0) { OutSessions.Reset(); bHasMore = false; }
	return ReadRows >= 0;
}

bool FNeoStackChatStore::LoadMessagesBefore(const FString& SessionId, int32 BeforeIndex, int32 Limit,
	FNeoStackStoredMessagePage& OutPage)
{
	return LoadMessagePage(SessionId, BeforeIndex, Limit, false, OutPage);
}

bool FNeoStackChatStore::LoadMessagesAfter(const FString& SessionId, int32 AfterIndex, int32 Limit,
	FNeoStackStoredMessagePage& OutPage)
{
	return LoadMessagePage(SessionId, AfterIndex, Limit, true, OutPage);
}

bool FNeoStackChatStore::LoadMessagePage(const FString& SessionId, int32 Cursor, int32 Limit,
	bool bForward, FNeoStackStoredMessagePage& OutPage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_StoredMessagePage);
	OutPage = FNeoStackStoredMessagePage();
	struct FRawMessageRow { int32 MessageIndex = INDEX_NONE; FString Json; };
	TArray<FRawMessageRow> RawMessages;
	{
		FScopeLock Scope(&Lock);
		if (!OpenIfNeeded()) return false;
		const int32 PageSize = FMath::Clamp(Limit, 1, 200);
		FSQLitePreparedStatement Statement = Database->PrepareStatement(bForward ? TEXT(
			"SELECT message_index, message_json FROM chat_messages_v2 "
			"WHERE session_id=?1 AND message_index>?2 ORDER BY message_index ASC LIMIT ?3;") : TEXT(
			"SELECT message_index, message_json FROM chat_messages_v2 "
			"WHERE session_id=?1 AND message_index<?2 ORDER BY message_index DESC LIMIT ?3;"));
		if (!Statement.IsValid()) return false;
		Statement.SetBindingValueByIndex(1, SessionId);
		Statement.SetBindingValueByIndex(2, Cursor < 0 ? (bForward ? int64(-1) : MAX_int64) : static_cast<int64>(Cursor));
		Statement.SetBindingValueByIndex(3, PageSize + 1);
		int64 SerializedBytes = 0;
		const int64 ReadRows = Statement.Execute([&](const FSQLitePreparedStatement& Row)
		{
			if (RawMessages.Num() == PageSize)
			{
				(bForward ? OutPage.bHasNewer : OutPage.bHasOlder) = true;
				return ESQLitePreparedStatementExecuteRowResult::Stop;
			}
			FRawMessageRow Stored;
			Row.GetColumnValueByIndex(0, Stored.MessageIndex);
			Row.GetColumnValueByIndex(1, Stored.Json);
			const int64 Bytes = static_cast<int64>(Stored.Json.Len()) * sizeof(TCHAR);
			if (!RawMessages.IsEmpty() && SerializedBytes + Bytes > 1024 * 1024)
			{
				(bForward ? OutPage.bHasNewer : OutPage.bHasOlder) = true;
				return ESQLitePreparedStatementExecuteRowResult::Stop;
			}
			SerializedBytes += Bytes;
			RawMessages.Add(MoveTemp(Stored));
			return ESQLitePreparedStatementExecuteRowResult::Continue;
		});
		if (ReadRows < 0) { OutPage = FNeoStackStoredMessagePage(); return false; }
		if (!bForward) Algo::Reverse(RawMessages);
		if (!RawMessages.IsEmpty())
		{
			OutPage.NextBeforeIndex = RawMessages[0].MessageIndex;
			OutPage.NextAfterIndex = RawMessages.Last().MessageIndex;
			// Determine availability in the opposite direction with an indexed existence seek.
			FSQLitePreparedStatement Opposite = Database->PrepareStatement(bForward ? TEXT(
				"SELECT 1 FROM chat_messages_v2 WHERE session_id=?1 AND message_index<?2 LIMIT 1;") : TEXT(
				"SELECT 1 FROM chat_messages_v2 WHERE session_id=?1 AND message_index>?2 LIMIT 1;"));
			if (!Opposite.IsValid()) { OutPage = FNeoStackStoredMessagePage(); return false; }
			Opposite.SetBindingValueByIndex(1, SessionId);
			Opposite.SetBindingValueByIndex(2, bForward ? OutPage.NextBeforeIndex : OutPage.NextAfterIndex);
			const int64 OppositeRows = Opposite.Execute([&](const FSQLitePreparedStatement&)
			{
				(bForward ? OutPage.bHasOlder : OutPage.bHasNewer) = true;
				return ESQLitePreparedStatementExecuteRowResult::Stop;
			});
			if (OppositeRows < 0) { OutPage = FNeoStackStoredMessagePage(); return false; }
		}
		if (Cursor < 0 && RawMessages.IsEmpty())
		{
			FSQLitePreparedStatement Legacy = Database->PrepareStatement(TEXT(
				"SELECT 1 FROM chat_messages WHERE session_id=?1 LIMIT 1;"));
			if (!Legacy.IsValid()) return false;
			Legacy.SetBindingValueByIndex(1, SessionId);
			const int64 LegacyRows = Legacy.Execute([&](const FSQLitePreparedStatement&)
			{
				OutPage.bRequiresLegacyMigration = true;
				return ESQLitePreparedStatementExecuteRowResult::Stop;
			});
			return LegacyRows >= 0;
		}
	} // Release the store before JSON decoding, particularly the oversized first row.
	// The query result owns its strings and cursor metadata. Decoding no longer
	// delays live SaveMessage calls behind the SQLite lock and never hydrates
	// sidecar images. A corrupt row still fails atomically with an empty page.
	OutPage.Messages.Reserve(RawMessages.Num());
	for (FRawMessageRow& Raw : RawMessages)
	{
		FNeoStackStoredMessage Stored;
		Stored.MessageIndex = Raw.MessageIndex;
		if (!JsonToMessage(SessionId, Raw.Json, Stored.Message, /*bHydrateImages*/ false))
		{
			OutPage = FNeoStackStoredMessagePage();
			return false;
		}
		Raw.Json.Empty();
		OutPage.Messages.Add(MoveTemp(Stored));
	}
	return true;
}

bool FNeoStackChatStore::NeedsReplayProjection(const FString& SessionId, int32 ExpectedCount, bool& bOutNeedsWrite)
{
	FScopeLock Scope(&Lock);
	bOutNeedsWrite = false;
	return OpenIfNeeded() && NeedsReplayProjectionInternal(SessionId, ExpectedCount, bOutNeedsWrite);
}

bool FNeoStackChatStore::NeedsReplayProjectionInternal(const FString& SessionId, int32 ExpectedCount, bool& bOutNeedsWrite)
{
	bOutNeedsWrite = false;
	if (SessionId.IsEmpty() || ExpectedCount < 0) return false;
	bool bFound = false;
	int32 Deleted = 0, MetadataCount = 0;
	{
		FSQLitePreparedStatement Metadata = Database->PrepareStatement(TEXT(
			"SELECT is_deleted, message_count FROM chat_sessions WHERE session_id=?1;"));
		if (!Metadata.IsValid()) return false;
		Metadata.SetBindingValueByIndex(1, SessionId);
		if (Metadata.Execute([&](const FSQLitePreparedStatement& Row)
		{
			bFound = true;
			Row.GetColumnValueByIndex(0, Deleted);
			Row.GetColumnValueByIndex(1, MetadataCount);
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		}) < 0) return false;
	}
	if (Deleted != 0) return false;
	int64 Count = 0, First = -1, Last = -1;
	{
		// The composite primary key makes this an index-only coverage check;
		// exact count/min/max also reject holes and stale rows beyond the tail.
		FSQLitePreparedStatement Coverage = Database->PrepareStatement(TEXT(
			"SELECT COUNT(*), COALESCE(MIN(message_index),-1), COALESCE(MAX(message_index),-1) "
			"FROM chat_messages_v2 WHERE session_id=?1;"));
		if (!Coverage.IsValid()) return false;
		Coverage.SetBindingValueByIndex(1, SessionId);
		if (Coverage.Execute([&](const FSQLitePreparedStatement& Row)
		{
			Row.GetColumnValueByIndex(0, Count);
			Row.GetColumnValueByIndex(1, First);
			Row.GetColumnValueByIndex(2, Last);
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		}) < 0) return false;
	}
	bOutNeedsWrite = !bFound || MetadataCount != ExpectedCount || Count != ExpectedCount
		|| (ExpectedCount > 0 && (First != 0 || Last != ExpectedCount - 1));
	if (!bOutNeedsWrite && ExpectedCount > 0)
	{
		// Tool updates can persist an unfinished assistant before a crash even
		// when the row count is complete. Inspect only the indexed final row.
		// MessageToJson writes condensed JSON; escaped message text cannot match
		// this unescaped member token. No image hydration or FString copy occurs.
		FSQLitePreparedStatement Tail = Database->PrepareStatement(TEXT(
			"SELECT instr(message_json,'\"isStreaming\":true')>0 FROM chat_messages_v2 "
			"WHERE session_id=?1 ORDER BY message_index DESC LIMIT 1;"));
		if (!Tail.IsValid()) return false;
		Tail.SetBindingValueByIndex(1, SessionId);
		if (Tail.Execute([&](const FSQLitePreparedStatement& Row)
		{
			int32 Streaming = 0;
			Row.GetColumnValueByIndex(0, Streaming);
			bOutNeedsWrite = Streaming != 0;
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		}) < 0) return false;
	}
	return true;
}

bool FNeoStackChatStore::ReconcileReplayProjection(const FACPSessionMetadata& Metadata,
	TArray<FACPChatMessage>& CompletedMessages, TFunction<bool()> MayWrite)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_ReconcileReplayProjection);
	if (MayWrite && !MayWrite()) return false;
	bool bNeedsWrite = false;
	if (!NeedsReplayProjection(Metadata.SessionId, CompletedMessages.Num(), bNeedsWrite)) return false;
	if (!bNeedsWrite) return true;
	// The caller owns an immutable value snapshot. Do the costly JSON and
	// image-sidecar work on its worker before acquiring the shared DB lock.
	TArray<FString> Serialized;
	Serialized.Reserve(CompletedMessages.Num());
	for (FACPChatMessage& Message : CompletedMessages)
	{
		FString Json = MessageToJson(Metadata.SessionId, Message);
		if (Json.IsEmpty()) return false;
		Serialized.Add(MoveTemp(Json));
	}
	FScopeLock Scope(&Lock);
	if (MayWrite && !MayWrite()) return false;
	if (!OpenIfNeeded() || !NeedsReplayProjectionInternal(Metadata.SessionId, CompletedMessages.Num(), bNeedsWrite)) return false;
	if (!bNeedsWrite) return true;
	if (!Database->Execute(TEXT("BEGIN;"))) return false;
	FNeoStackStoredHistoryBaseline BeforeMutation;
	const auto* ProducerOwner = ProducerWriteOwnership.Find(Metadata.SessionId);
	const bool bOwnedBefore = ProducerOwner && ProducerOwner->Epoch == ProducerWriteEpochs.FindRef(Metadata.SessionId)
		&& CaptureHistoryBaselineInternal(Metadata.SessionId, BeforeMutation) == ENeoStackStoredSnapshotResult::Ready
		&& ProducerOwner->Baseline.StoreGeneration == BeforeMutation.StoreGeneration
		&& ProducerOwner->Baseline.MutationRevision == BeforeMutation.MutationRevision;
	if (ProducerOwner && !bOwnedBefore)
	{ Database->Execute(TEXT("ROLLBACK;")); return false; }

	bool bOk = false;
	{
		// Existing titles, settings and timestamps may have changed while the
		// worker waited. Only fill missing identity and repair the row count;
		// an imported session receives the complete initial metadata.
		FSQLitePreparedStatement Session = Database->PrepareStatement(TEXT(
			"INSERT INTO chat_sessions "
			"(session_id, agent_name, agent_session_id, title, created_at, last_modified_at, message_count, model_id, has_custom_title, is_deleted) "
			"VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,0) ON CONFLICT(session_id) DO UPDATE SET "
			"agent_name=CASE WHEN chat_sessions.agent_name='' THEN excluded.agent_name ELSE chat_sessions.agent_name END,"
			"agent_session_id=CASE WHEN COALESCE(chat_sessions.agent_session_id,'')='' THEN excluded.agent_session_id ELSE chat_sessions.agent_session_id END,"
			"message_count=excluded.message_count;"));
		if (Session.IsValid())
		{
			Session.SetBindingValueByIndex(1, Metadata.SessionId);
			Session.SetBindingValueByIndex(2, Metadata.AgentName);
			Session.SetBindingValueByIndex(3, Metadata.AgentSessionId);
			Session.SetBindingValueByIndex(4, Metadata.Title);
			Session.SetBindingValueByIndex(5, Metadata.CreatedAt.ToIso8601());
			Session.SetBindingValueByIndex(6, Metadata.LastModifiedAt.ToIso8601());
			Session.SetBindingValueByIndex(7, CompletedMessages.Num());
			Session.SetBindingValueByIndex(8, Metadata.ModelId);
			Session.SetBindingValueByIndex(9, Metadata.bHasCustomTitle ? 1 : 0);
			bOk = Session.Execute();
		}
	}
	for (const TCHAR* Table : { TEXT("chat_messages_v2"), TEXT("chat_messages") })
	{
		if (!bOk) break;
		FSQLitePreparedStatement Delete = Database->PrepareStatement(*FString::Printf(TEXT("DELETE FROM %s WHERE session_id=?1;"), Table));
		bOk = Delete.IsValid();
		if (bOk)
		{
			Delete.SetBindingValueByIndex(1, Metadata.SessionId);
			bOk = Delete.Execute();
		}
	}
	if (bOk)
	{
		FSQLitePreparedStatement Insert = Database->PrepareStatement(TEXT(
			"INSERT INTO chat_messages_v2 (session_id,message_index,message_json,updated_at) VALUES (?1,?2,?3,?4);"));
		bOk = Insert.IsValid();
		const FString UpdatedAt = FDateTime::UtcNow().ToIso8601();
		for (int32 Index = 0; bOk && Index < Serialized.Num(); ++Index)
		{
			Insert.SetBindingValueByIndex(1, Metadata.SessionId);
			Insert.SetBindingValueByIndex(2, Index);
			Insert.SetBindingValueByIndex(3, Serialized[Index]);
			Insert.SetBindingValueByIndex(4, UpdatedAt);
			bOk = Insert.Execute();
		}
	}
	if (bOk)
	{
		// A close/retry may invalidate the old worker while it prepares rows.
		// Newer writers need this lock, so cancellation after this final check
		// still orders the old commit before any replacement session's writes.
		if (MayWrite && !MayWrite())
		{
			Database->Execute(TEXT("ROLLBACK;"));
			return false;
		}
		FNeoStackStoredHistoryBaseline CommittedBaseline;
		const bool bTransferOwner = bOwnedBefore && CaptureHistoryBaselineInternal(Metadata.SessionId, CommittedBaseline) == ENeoStackStoredSnapshotResult::Ready;
		if (bOk && Database->Execute(TEXT("COMMIT;")))
		{
			const uint64 Epoch = ++ProducerWriteEpochs.FindOrAdd(Metadata.SessionId);
			if (bTransferOwner)
			{
				FProducerWriteOwnership Owner; Owner.Epoch = Epoch; Owner.Baseline = MoveTemp(CommittedBaseline);
				ProducerWriteOwnership.Add(Metadata.SessionId, MoveTemp(Owner));
			}
			return true;
		}
	}
	UE_LOG(LogNeoStackAI, Warning, TEXT("ChatStore: replay projection failed for %s: %s"), *Metadata.SessionId, *Database->GetLastError());
	Database->Execute(TEXT("ROLLBACK;"));
	return false;
}

bool FNeoStackChatStore::SaveMessages(const FString& SessionId, TArray<FACPChatMessage>& Messages)
{
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded()) return false;
	if (!SaveMessagesInternal(SessionId, Messages)) return false;
	++ProducerWriteEpochs.FindOrAdd(SessionId);
	return true;
}

bool FNeoStackChatStore::SaveMessagesInternal(const FString& SessionId, TArray<FACPChatMessage>& Messages)
{
	if (!Database->Execute(TEXT("BEGIN;")))
	{
		return false;
	}

	bool bOk = true;
	{
		FSQLitePreparedStatement DeleteV2 = Database->PrepareStatement(TEXT("DELETE FROM chat_messages_v2 WHERE session_id=?1;"));
		bOk = DeleteV2.IsValid();
		if (bOk)
		{
			DeleteV2.SetBindingValueByIndex(1, SessionId);
			bOk = DeleteV2.Execute();
		}
	}
	if (bOk)
	{
		// Full rewrite doubles as the legacy migration target — drop the old blob.
		FSQLitePreparedStatement DeleteLegacy = Database->PrepareStatement(TEXT("DELETE FROM chat_messages WHERE session_id=?1;"));
		bOk = DeleteLegacy.IsValid();
		if (bOk)
		{
			DeleteLegacy.SetBindingValueByIndex(1, SessionId);
			bOk = DeleteLegacy.Execute();
		}
	}
	for (int32 Index = 0; bOk && Index < Messages.Num(); ++Index)
	{
		bOk = SaveMessageInternal(SessionId, Index, Messages[Index]);
	}

	if (!bOk)
	{
		Database->Execute(TEXT("ROLLBACK;"));
		UE_LOG(LogNeoStackAI, Warning, TEXT("ChatStore: SaveMessages failed for %s: %s"), *SessionId, *Database->GetLastError());
		return false;
	}
	return Database->Execute(TEXT("COMMIT;"));
}

bool FNeoStackChatStore::SaveMessage(const FString& SessionId, int32 MessageIndex, FACPChatMessage& Message)
{
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded()) return false;
	if (!SaveMessageInternal(SessionId, MessageIndex, Message))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("ChatStore: SaveMessage failed for %s[%d]: %s"), *SessionId, MessageIndex, *Database->GetLastError());
		return false;
	}
	++ProducerWriteEpochs.FindOrAdd(SessionId);
	return true;
}

bool FNeoStackChatStore::PrepareUserImageSidecar(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
	const FGuid& AttachmentId, const FString& MimeType, const FString& FileName, FNeoStackPreparedImageSidecar& Out)
{
	return PrepareRecordedImageSidecar(SessionId, MessageIndex, MessageId, 0, AttachmentId, false, MimeType, FileName, Out);
}
bool FNeoStackChatStore::PrepareAssistantImageSidecar(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
	int32 PartIndex, const FGuid& MediaId, const FString& MimeType, const FString& FileName, FNeoStackPreparedImageSidecar& Out)
{
	return PrepareRecordedImageSidecar(SessionId, MessageIndex, MessageId, PartIndex, MediaId, true, MimeType, FileName, Out);
}

bool FNeoStackChatStore::PrepareRecordedImageSidecar(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
	int32 PartIndex, const FGuid& ImageId, bool bAssistant, const FString& MimeType, const FString& FileName, FNeoStackPreparedImageSidecar& Out)
{
	check(!IsInGameThread());
	Out = {};
	FGuid FileId;
	const FString Extension = MimeType == TEXT("image/png") ? TEXT("png") : MimeType == TEXT("image/jpeg") ? TEXT("jpg") : FString();
	if (SessionId.IsEmpty() || SessionId.Len() > 256 || MessageIndex < 0 || !MessageId.IsValid() || (!ImageId.IsValid() || PartIndex < 0)
		|| Extension.IsEmpty() || FileName.Len() != 36 || !FileName.EndsWith(TEXT(".") + Extension, ESearchCase::CaseSensitive)
		|| !FGuid::ParseExact(FileName.Left(32), EGuidFormats::Digits, FileId) || !FileId.IsValid()) return false;
	FNeoStackPreparedImageSidecar Prepared;
	{
		FScopeLock Scope(&Lock);
		if (!OpenIfNeeded()) return false;
		auto Read = Database->PrepareStatement(TEXT(
			"SELECT message_json FROM chat_messages_v2 WHERE session_id=?1 AND message_index=?2 "
			"AND length(CAST(message_json AS BLOB))<=1048576 "
			"AND EXISTS(SELECT 1 FROM chat_sessions WHERE session_id=?1 AND is_deleted=0);"));
		if (!Read.IsValid()) return false;
		Read.SetBindingValueByIndex(1, SessionId); Read.SetBindingValueByIndex(2, MessageIndex);
		const int64 Rows = Read.Execute([&](const FSQLitePreparedStatement& Row)
		{ Row.GetColumnValueByIndex(0, Prepared.BeforeJson); return ESQLitePreparedStatementExecuteRowResult::Stop; });
		if (Rows < 0 || Prepared.BeforeJson.IsEmpty()) return false;
		Prepared.StoreGeneration = StoreGeneration;
	}
	// Parse and serialize only this bounded row, outside the shared SQLite lock.
	TSharedPtr<FJsonObject> Object; FACPChatMessage Message;
	if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Prepared.BeforeJson, 1048576)
		|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Prepared.BeforeJson), Object)
		|| !ParseMessageObject(SessionId, Object, Message, false) || Message.MessageId != MessageId
		|| !Message.ContentBlocks.IsValidIndex(PartIndex)) return false;
	if (bAssistant)
	{
		if (Message.Role != EACPMessageRole::Assistant || Message.ContentBlocks[PartIndex].Type != EACPContentBlockType::Image
			|| Message.ContentBlocks[PartIndex].ToolResultImages.Num() != 1) return false;
	}
	else if (Message.Role != EACPMessageRole::User || !Message.PromptPresentation || PartIndex != 0
		|| Message.ContentBlocks.Num() != 1 || Message.ContentBlocks[0].Type != EACPContentBlockType::Text) return false;
	FACPToolResultImage* Found = nullptr;
	for (auto& Image : Message.ContentBlocks[PartIndex].ToolResultImages)
		if ((bAssistant ? Image.MediaId : Image.AttachmentId) == ImageId) { if (Found) return false; Found = &Image; }
	if (!Found || !Found->MimeType.Equals(MimeType, ESearchCase::CaseSensitive) || !Found->StoredFileName.IsEmpty()) return false;
	// Preserve all unrelated JSON fields, including forward-compatible ones.
	// Only the exact recorded image's reference replaces its empty inline field.
	const TArray<TSharedPtr<FJsonValue>>* Blocks = nullptr;
	if (!Object->TryGetArrayField(TEXT("contentBlocks"), Blocks) || !Blocks->IsValidIndex(PartIndex)) return false;
	const auto Block = (*Blocks)[PartIndex]->AsObject(); const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
	if (!Block || !Block->TryGetArrayField(TEXT("images"), Images)) return false;
	TSharedPtr<FJsonObject> ImageObject;
	for (const auto& Value : *Images)
	{
		const auto Candidate = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
		FString Id; FGuid Guid;
		if (Candidate && Candidate->TryGetStringField(bAssistant ? TEXT("mediaId") : TEXT("attachmentId"), Id) && FGuid::ParseExact(Id, EGuidFormats::DigitsWithHyphens, Guid) && Guid == ImageId)
		{ if (ImageObject) return false; ImageObject = Candidate; }
	}
	if (!ImageObject) return false;
	ImageObject->RemoveField(TEXT("base64")); ImageObject->SetStringField(TEXT("imageFile"), FileName);
	FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Prepared.AfterJson));
	if (Prepared.AfterJson.IsEmpty() || Prepared.AfterJson.Len() > 1048576) return false;
	Prepared.SessionId = SessionId; Prepared.FileName = FileName; Prepared.MessageIndex = MessageIndex;
	Out = MoveTemp(Prepared); return true;
}

bool FNeoStackChatStore::CommitUserImageSidecar(const FNeoStackPreparedImageSidecar& Prepared,
	const TSharedRef<FACPImageSidecarPublication, ESPMode::ThreadSafe>& Publication)
{
	check(!IsInGameThread());
	FScopeLock Scope(&Lock);
	if (!Publication->bEligible.Load() || Publication->bCommitted.Load() || Prepared.BeforeJson.IsEmpty() || Prepared.BeforeJson.Len() > 1048576
		|| Prepared.AfterJson.IsEmpty() || Prepared.AfterJson.Len() > 1048576 || Prepared.SessionId.IsEmpty() || Prepared.SessionId.Len() > 256
		|| Prepared.MessageIndex < 0 || !Prepared.FileName.Equals(Publication->FileName, ESearchCase::CaseSensitive)
		|| !OpenIfNeeded() || Prepared.StoreGeneration != StoreGeneration
		|| !Database->Execute(TEXT("BEGIN IMMEDIATE;"))) return false;
	FNeoStackStoredHistoryBaseline BeforeMutation;
	const bool bOwnedBefore = ProducerWriteOwnership.Contains(Prepared.SessionId)
		&& CaptureHistoryBaselineInternal(Prepared.SessionId, BeforeMutation) == ENeoStackStoredSnapshotResult::Ready
		&& ProducerWriteOwnership.FindChecked(Prepared.SessionId).Baseline.MutationRevision == BeforeMutation.MutationRevision;
	bool bOk = false;
	{
		auto Update = Database->PrepareStatement(TEXT(
			"UPDATE chat_messages_v2 SET message_json=?3, updated_at=?4 WHERE session_id=?1 AND message_index=?2 "
			"AND message_json=?5 AND EXISTS(SELECT 1 FROM chat_sessions WHERE session_id=?1 AND is_deleted=0);"));
		if (Update.IsValid())
		{
			Update.SetBindingValueByIndex(1, Prepared.SessionId); Update.SetBindingValueByIndex(2, Prepared.MessageIndex);
			Update.SetBindingValueByIndex(3, Prepared.AfterJson); Update.SetBindingValueByIndex(4, FDateTime::Now().ToIso8601());
			Update.SetBindingValueByIndex(5, Prepared.BeforeJson); bOk = Update.Execute();
		}
	}
	if (bOk)
	{
		int32 Changed = 0;
		const int64 Rows = Database->Execute(TEXT("SELECT changes();"), [&Changed](const FSQLitePreparedStatement& Row)
		{ Row.GetColumnValueByIndex(0, Changed); return ESQLitePreparedStatementExecuteRowResult::Stop; });
		bOk = Rows >= 0 && Changed == 1;
	}
	if (bOk && Publication->bEligible.Load() && Database->Execute(TEXT("COMMIT;")))
	{
		// A normal SaveMessage waiting on Lock must see this exact reference even
		// if the game thread has not yet consumed the worker result.
		// This exact local CAS may advance an existing producer baseline, but never
		// absorb a previously observed external edit into its ownership.
		if (bOwnedBefore)
		{
			FNeoStackStoredHistoryBaseline AfterMutation;
			if (CaptureHistoryBaselineInternal(Prepared.SessionId, AfterMutation) == ENeoStackStoredSnapshotResult::Ready)
				ProducerWriteOwnership.FindChecked(Prepared.SessionId).Baseline = MoveTemp(AfterMutation);
		}
		Publication->bCommitted.Store(true); return true;
	}
	Database->Execute(TEXT("ROLLBACK;")); return false;
}

bool FNeoStackChatStore::SaveMessageInternal(const FString& SessionId, int32 MessageIndex, FACPChatMessage& Message, bool bRequireDone)
{
	const FString Serialized = MessageToJson(SessionId, Message);
	if (Serialized.IsEmpty()) return false;
	FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT(
		"INSERT INTO chat_messages_v2 (session_id, message_index, message_json, updated_at) VALUES (?1, ?2, ?3, ?4) "
		"ON CONFLICT(session_id, message_index) DO UPDATE SET message_json=excluded.message_json, updated_at=excluded.updated_at;"));
	if (!Statement.IsValid()) return false;

	Statement.SetBindingValueByIndex(1, SessionId);
	Statement.SetBindingValueByIndex(2, MessageIndex);
	Statement.SetBindingValueByIndex(3, Serialized);
	Statement.SetBindingValueByIndex(4, FDateTime::Now().ToIso8601());
	return bRequireDone ? StepSnapshotStatement(Statement) == ESQLitePreparedStatementStepResult::Done : Statement.Execute();
}

bool FNeoStackChatStore::LoadMessages(const FString& SessionId, TArray<FACPChatMessage>& OutMessages,
	ENeoStackStoredMessagesRead* OutRead, bool bMigrateLegacy)
{
	FScopeLock Scope(&Lock);
	OutMessages.Reset();
	if (OutRead) *OutRead = ENeoStackStoredMessagesRead::Error;
	if (!OpenIfNeeded()) return false;

	{
		FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT(
			"SELECT message_json FROM chat_messages_v2 WHERE session_id=?1 ORDER BY message_index ASC;"));
		if (!Statement.IsValid()) return false;

		Statement.SetBindingValueByIndex(1, SessionId);
		bool bDecoded = true;
		const int64 ReadRows = Statement.Execute([&](const FSQLitePreparedStatement& Row)
		{
			FString Json;
			Row.GetColumnValueByIndex(0, Json);
			FACPChatMessage Message;
			if (!JsonToMessage(SessionId, Json, Message))
			{
				bDecoded = false;
				return ESQLitePreparedStatementExecuteRowResult::Stop;
			}
			OutMessages.Add(MoveTemp(Message));
			return ESQLitePreparedStatementExecuteRowResult::Continue;
		});
		// A failed or unsupported row is not an absent row. Never present a
		// shortened transcript as complete or migrate legacy data over this source.
		if (ReadRows < 0 || !bDecoded) { OutMessages.Reset(); return false; }
	}
	if (OutMessages.Num() > 0)
	{
		if (OutRead) *OutRead = ENeoStackStoredMessagesRead::Loaded;
		return true;
	}

	// Legacy fallback: whole-transcript blob written before chat_messages_v2.
	// Parse it and migrate to per-message rows so the next load takes the fast
	// path (SaveMessagesInternal also deletes the legacy row).
	FString LegacyJson;
	bool bFoundLegacy = false;
	{
		FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT("SELECT messages_json FROM chat_messages WHERE session_id=?1;"));
		if (!Statement.IsValid()) return false;
		Statement.SetBindingValueByIndex(1, SessionId);
		const int64 ReadRows = Statement.Execute([&](const FSQLitePreparedStatement& Row)
		{
			bFoundLegacy = true;
			Row.GetColumnValueByIndex(0, LegacyJson);
			return ESQLitePreparedStatementExecuteRowResult::Stop;
		});
		if (ReadRows < 0) return false;
	}
	if (!bFoundLegacy)
	{
		if (OutRead) *OutRead = ENeoStackStoredMessagesRead::Missing;
		return false;
	}
	if (!JsonToMessages(LegacyJson, OutMessages))
	{
		return false;
	}
	if (bMigrateLegacy && !SaveMessagesInternal(SessionId, OutMessages)) { OutMessages.Reset(); return false; }
	if (OutRead) *OutRead = ENeoStackStoredMessagesRead::Loaded;
	return true;
}

bool FNeoStackChatStore::UpsertProviderBinding(
	const FString& SessionId,
	const FString& ProviderId,
	const FString& Transport,
	const FString& AgentConfigId,
	const FString& ResumeCursorJson,
	const FString& RuntimePayloadJson,
	const FString& Status)
{
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded()) return false;

	return UpsertProviderBindingInternal(SessionId, ProviderId, Transport, AgentConfigId, ResumeCursorJson, RuntimePayloadJson, Status, false);
}
bool FNeoStackChatStore::UpsertProviderBindingInternal(const FString& SessionId, const FString& ProviderId,
	const FString& Transport, const FString& AgentConfigId, const FString& ResumeCursorJson,
	const FString& RuntimePayloadJson, const FString& Status, bool bRequireDone)
{
	FSQLitePreparedStatement Statement = Database->PrepareStatement(TEXT(
		"INSERT INTO provider_bindings (session_id, provider_id, transport, agent_config_id, resume_cursor_json, runtime_payload_json, status, last_seen_at) "
		"VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) "
		"ON CONFLICT(session_id) DO UPDATE SET "
		"provider_id=excluded.provider_id, transport=excluded.transport, agent_config_id=excluded.agent_config_id, "
		"resume_cursor_json=excluded.resume_cursor_json, runtime_payload_json=excluded.runtime_payload_json, status=excluded.status, last_seen_at=excluded.last_seen_at;"));
	if (!Statement.IsValid()) return false;
	Statement.SetBindingValueByIndex(1, SessionId);
	Statement.SetBindingValueByIndex(2, ProviderId);
	Statement.SetBindingValueByIndex(3, Transport);
	Statement.SetBindingValueByIndex(4, AgentConfigId);
	Statement.SetBindingValueByIndex(5, ResumeCursorJson);
	Statement.SetBindingValueByIndex(6, RuntimePayloadJson);
	Statement.SetBindingValueByIndex(7, Status);
	Statement.SetBindingValueByIndex(8, FDateTime::Now().ToIso8601());
	return bRequireDone ? StepSnapshotStatement(Statement) == ESQLitePreparedStatementStepResult::Done : Statement.Execute();
}

FString FNeoStackChatStore::ImageDirectory(const FString& SessionId)
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("ChatImages"), SessionId);
}

namespace
{
FString ExtensionForMime(const FString& MimeType)
{
	if (MimeType == TEXT("image/png")) return TEXT("png");
	if (MimeType == TEXT("image/jpeg") || MimeType == TEXT("image/jpg")) return TEXT("jpg");
	if (MimeType == TEXT("image/webp")) return TEXT("webp");
	if (MimeType == TEXT("image/gif")) return TEXT("gif");
	return TEXT("bin");
}

// Persist an image's bytes to its sidecar file exactly once. Returns false
// (leaving StoredFileName empty) on any failure, in which case the caller
// falls back to inlining base64 into the row — never lose the image.
bool EnsureImageSidecar(const FString& SessionId, FACPToolResultImage& Image)
{
	if (!Image.StoredFileName.IsEmpty())
	{
		return true;
	}
	if (Image.Base64Data.IsEmpty())
	{
		return false;
	}

	TArray<uint8> Bytes;
	if (!FBase64::Decode(Image.Base64Data, Bytes))
	{
		return false;
	}

	// Worker snapshots do not mutate the live image. Address legacy bytes by
	// content so repeated snapshots/retries share one durable sidecar identity.
	const FBlake3Hash Hash = FBlake3::HashBuffer(Bytes.GetData(), Bytes.Num());
	const FString FileName = BytesToHex(Hash.GetBytes(), sizeof(FBlake3Hash::ByteArray)) + TEXT(".") + ExtensionForMime(Image.MimeType);
	const FString Dir = FNeoStackChatStore::ImageDirectory(SessionId);
	IFileManager::Get().MakeDirectory(*Dir, true);

	// Temp + move so readers never observe a partial file.
	const FString FinalPath = FPaths::Combine(Dir, FileName);
	TArray<uint8> Existing;
	if (IFileManager::Get().FileExists(*FinalPath) && FFileHelper::LoadFileToArray(Existing, *FinalPath) && Existing == Bytes)
	{
		Image.StoredFileName = FileName;
		return true;
	}
	// Separate editor processes must never share a temporary file.
	const FString TempPath = FinalPath + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	if (!FFileHelper::SaveArrayToFile(Bytes, *TempPath)
		|| !IFileManager::Get().Move(*FinalPath, *TempPath, /*Replace*/ true))
	{
		IFileManager::Get().Delete(*TempPath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		return false;
	}

	Image.StoredFileName = FileName;
	return true;
}
}

FString FNeoStackChatStore::MessageToJson(const FString& SessionId, FACPChatMessage& Message)
{
	FString PresentationJson, PresentationError;
	if (Message.PromptPresentation && (!NeoStackPromptPresentation::MatchesMessage(*Message.PromptPresentation, Message)
		|| !NeoStackPromptPresentation::Serialize(*Message.PromptPresentation, PresentationJson, PresentationError))) return FString();
	// Emit the fixed storage schema directly. Building a temporary DOM copied
	// every string into FJsonValue and again through AsString during serialization.
	// Keep sidecar mutation and all caller-owned locking/write ordering unchanged.
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("messageId"), Message.MessageId.ToString(EGuidFormats::DigitsWithHyphens));
	Writer->WriteValue(TEXT("role"), RoleToString(Message.Role));
	Writer->WriteValue(TEXT("timestamp"), Message.Timestamp.ToIso8601());
	Writer->WriteValue(TEXT("isStreaming"), Message.bIsStreaming);
	Writer->WriteValue(TEXT("standaloneTextPrompt"), Message.bStandaloneTextPrompt);
	Writer->WriteValue(TEXT("providerText"), Message.ProviderText);
	if (Message.PromptPresentation) Writer->WriteRawJSONValue(TEXT("presentation"), PresentationJson);

	Writer->WriteArrayStart(TEXT("contexts"));
	for (const FACPMessageContext& Context : Message.Contexts)
	{
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("path"), Context.Path);
		Writer->WriteValue(TEXT("displayName"), Context.DisplayName);
		// SetNumberField stored doubles; preserve that numeric formatting path.
		Writer->WriteValue(TEXT("type"), static_cast<double>(Context.Type));
		Writer->WriteValue(TEXT("status"), static_cast<double>(Context.Status));
		Writer->WriteValue(TEXT("lineCount"), static_cast<double>(Context.LineCount));
		Writer->WriteValue(TEXT("truncated"), Context.bTruncated);
		Writer->WriteValue(TEXT("errorMessage"), Context.ErrorMessage);
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	Writer->WriteArrayStart(TEXT("contentBlocks"));
	for (FACPContentBlock& Block : Message.ContentBlocks)
	{
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("type"), BlockTypeToString(Block.Type));
		Writer->WriteValue(TEXT("text"), Block.Text);
		Writer->WriteValue(TEXT("toolCallId"), Block.ToolCallId);
		Writer->WriteValue(TEXT("toolName"), Block.ToolName);
		Writer->WriteValue(TEXT("toolArguments"), Block.ToolArguments);
		Writer->WriteValue(TEXT("toolCallKind"), Block.ToolCallKind);
		Writer->WriteValue(TEXT("toolCallStatus"), Block.ToolCallStatus);
		Writer->WriteValue(TEXT("parentToolCallId"), Block.ParentToolCallId);
		Writer->WriteValue(TEXT("toolResult"), Block.ToolResultContent);
		Writer->WriteValue(TEXT("toolSuccess"), Block.bToolSuccess);
		Writer->WriteValue(TEXT("timestamp"), Block.Timestamp.ToIso8601());
		Writer->WriteValue(TEXT("isStreaming"), Block.bIsStreaming);
		Writer->WriteArrayStart(TEXT("images"));
		for (FACPToolResultImage& Image : Block.ToolResultImages)
		{
			Writer->WriteObjectStart();
			if (Image.AttachmentId.IsValid()) Writer->WriteValue(TEXT("attachmentId"), Image.AttachmentId.ToString(EGuidFormats::DigitsWithHyphens));
			if (Image.MediaId.IsValid()) Writer->WriteValue(TEXT("mediaId"), Image.MediaId.ToString(EGuidFormats::DigitsWithHyphens));
			if (!Image.CaptureError.IsEmpty()) Writer->WriteValue(TEXT("unavailableReason"), Image.CaptureError.Left(256));
			// Captured user bytes have no synchronous decode/write path. Persist
			// their exact metadata; an absent historical sidecar stays unavailable.
			if (!Image.GetRecordedFileName().IsEmpty())
			{
				Writer->WriteValue(TEXT("imageFile"), Image.GetRecordedFileName());
			}
			else if (Image.AttachmentId.IsValid() || Image.MediaId.IsValid())
			{
				Writer->WriteValue(TEXT("base64"), FString());
			}
			else if (EnsureImageSidecar(SessionId, Image))
			{
				Writer->WriteValue(TEXT("imageFile"), Image.StoredFileName);
			}
			else
			{
				Writer->WriteValue(TEXT("base64"), Image.Base64Data);
			}
			Writer->WriteValue(TEXT("mimeType"), Image.MimeType);
			Writer->WriteValue(TEXT("width"), static_cast<double>(Image.Width));
			Writer->WriteValue(TEXT("height"), static_cast<double>(Image.Height));
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	return Out;
}

bool FNeoStackChatStore::ParseMessageObject(const FString& SessionId, const TSharedPtr<FJsonObject>& MessageObj, FACPChatMessage& OutMessage, bool bHydrateImages)
{
	if (!MessageObj.IsValid())
	{
		return false;
	}
	FACPChatMessage Message;
	if (MessageObj->HasField(TEXT("presentation")))
	{
		const TSharedPtr<FJsonObject>* PresentationObject = nullptr;
		FString Error;
		if (!MessageObj->TryGetObjectField(TEXT("presentation"), PresentationObject) || !PresentationObject
			|| !NeoStackPromptPresentation::ParseStored(*PresentationObject, Message.PromptPresentation, Error)) return false;
	}
	FString MessageId;
	if (MessageObj->TryGetStringField(TEXT("messageId"), MessageId))
	{
		FGuid::Parse(MessageId, Message.MessageId);
	}
	FString Role;
	MessageObj->TryGetStringField(TEXT("role"), Role);
	Message.Role = RoleFromString(Role);
	FString Timestamp;
	if (MessageObj->TryGetStringField(TEXT("timestamp"), Timestamp))
	{
		FDateTime::ParseIso8601(*Timestamp, Message.Timestamp);
	}
	MessageObj->TryGetBoolField(TEXT("isStreaming"), Message.bIsStreaming);
	// A missing/invalid legacy field cannot prove that erased attachment or
	// provider context was absent. Avoid Json's string/number coercion here.
	if (MessageObj->HasTypedField<EJson::Boolean>(TEXT("standaloneTextPrompt")))
	{
		Message.bStandaloneTextPrompt = MessageObj->GetBoolField(TEXT("standaloneTextPrompt"));
	}
	MessageObj->TryGetStringField(TEXT("providerText"), Message.ProviderText);

	const TArray<TSharedPtr<FJsonValue>>* Contexts = nullptr;
	if (MessageObj->TryGetArrayField(TEXT("contexts"), Contexts) && Contexts)
	{
		for (const TSharedPtr<FJsonValue>& ContextValue : *Contexts)
		{
			const TSharedPtr<FJsonObject> ContextObj = ContextValue.IsValid() ? ContextValue->AsObject() : nullptr;
			if (!ContextObj.IsValid())
			{
				continue;
			}
			FACPMessageContext Context;
			ContextObj->TryGetStringField(TEXT("path"), Context.Path);
			ContextObj->TryGetStringField(TEXT("displayName"), Context.DisplayName);
			double Type = static_cast<double>(static_cast<int32>(EACPContextType::Unknown));
			double Status = static_cast<double>(static_cast<int32>(EACPContextStatus::Resolved));
			double LineCount = 0.0;
			ContextObj->TryGetNumberField(TEXT("type"), Type);
			ContextObj->TryGetNumberField(TEXT("status"), Status);
			ContextObj->TryGetNumberField(TEXT("lineCount"), LineCount);
			Context.Type = static_cast<EACPContextType>(static_cast<int32>(Type));
			Context.Status = static_cast<EACPContextStatus>(static_cast<int32>(Status));
			Context.LineCount = static_cast<int32>(LineCount);
			ContextObj->TryGetBoolField(TEXT("truncated"), Context.bTruncated);
			ContextObj->TryGetStringField(TEXT("errorMessage"), Context.ErrorMessage);
			Message.Contexts.Add(MoveTemp(Context));
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Blocks = nullptr;
	if (MessageObj->TryGetArrayField(TEXT("contentBlocks"), Blocks) && Blocks)
	{
		for (const TSharedPtr<FJsonValue>& BlockValue : *Blocks)
		{
			const TSharedPtr<FJsonObject> BlockObj = BlockValue.IsValid() ? BlockValue->AsObject() : nullptr;
			if (!BlockObj.IsValid())
			{
				continue;
			}
			FACPContentBlock Block;
			FString Type;
			BlockObj->TryGetStringField(TEXT("type"), Type);
			Block.Type = BlockTypeFromString(Type);
			BlockObj->TryGetStringField(TEXT("text"), Block.Text);
			BlockObj->TryGetStringField(TEXT("toolCallId"), Block.ToolCallId);
			BlockObj->TryGetStringField(TEXT("toolName"), Block.ToolName);
			BlockObj->TryGetStringField(TEXT("toolArguments"), Block.ToolArguments);
			BlockObj->TryGetStringField(TEXT("toolCallKind"), Block.ToolCallKind);
			BlockObj->TryGetStringField(TEXT("toolCallStatus"), Block.ToolCallStatus);
			BlockObj->TryGetStringField(TEXT("parentToolCallId"), Block.ParentToolCallId);
			BlockObj->TryGetStringField(TEXT("toolResult"), Block.ToolResultContent);
			Block.bToolSuccess = true;
			BlockObj->TryGetBoolField(TEXT("toolSuccess"), Block.bToolSuccess);
			FString BlockTimestamp;
			if (BlockObj->TryGetStringField(TEXT("timestamp"), BlockTimestamp))
			{
				FDateTime::ParseIso8601(*BlockTimestamp, Block.Timestamp);
			}
			BlockObj->TryGetBoolField(TEXT("isStreaming"), Block.bIsStreaming);
			const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
			if (BlockObj->TryGetArrayField(TEXT("images"), Images) && Images)
			{
				for (const TSharedPtr<FJsonValue>& ImageValue : *Images)
				{
					const TSharedPtr<FJsonObject> ImageObj = ImageValue.IsValid() ? ImageValue->AsObject() : nullptr;
					if (!ImageObj.IsValid())
					{
						continue;
					}
					FACPToolResultImage Image;
					FString AttachmentId;
					if (ImageObj->HasField(TEXT("attachmentId"))
						&& (!ImageObj->HasTypedField<EJson::String>(TEXT("attachmentId")) || !ImageObj->TryGetStringField(TEXT("attachmentId"), AttachmentId)
						|| !FGuid::ParseExact(AttachmentId, EGuidFormats::DigitsWithHyphens, Image.AttachmentId) || !Image.AttachmentId.IsValid())) return false;
					FString MediaId;
					if (ImageObj->HasField(TEXT("mediaId"))
						&& (!ImageObj->HasTypedField<EJson::String>(TEXT("mediaId")) || !ImageObj->TryGetStringField(TEXT("mediaId"), MediaId)
						|| !FGuid::ParseExact(MediaId, EGuidFormats::DigitsWithHyphens, Image.MediaId) || !Image.MediaId.IsValid()
						|| Image.AttachmentId.IsValid() || Message.Role != EACPMessageRole::Assistant || Block.Type != EACPContentBlockType::Image)) return false;
					if (ImageObj->HasField(TEXT("unavailableReason"))
						&& (!ImageObj->HasTypedField<EJson::String>(TEXT("unavailableReason"))
						|| !ImageObj->TryGetStringField(TEXT("unavailableReason"), Image.CaptureError) || Image.CaptureError.Len() > 256)) return false;
					ImageObj->TryGetStringField(TEXT("mimeType"), Image.MimeType);
					double Width = 0.0;
					double Height = 0.0;
					ImageObj->TryGetNumberField(TEXT("width"), Width);
					ImageObj->TryGetNumberField(TEXT("height"), Height);
					Image.Width = static_cast<int32>(Width);
					Image.Height = static_cast<int32>(Height);

					// Sidecar reference (current format) with inline base64 as
					// the legacy/fallback form. A missing sidecar file degrades
					// to an image-less block rather than failing the load.
					FString ImageFile;
					if (ImageObj->TryGetStringField(TEXT("imageFile"), ImageFile) && !ImageFile.IsEmpty() && !SessionId.IsEmpty())
					{
						if (!bHydrateImages || Image.MediaId.IsValid())
						{
							// Browsing needs the image's identity/geometry, not a disk
							// read and base64 allocation under the shared store lock.
							Image.StoredFileName = ImageFile;
							Block.ToolResultImages.Add(MoveTemp(Image));
							continue;
						}
						TArray<uint8> Bytes;
						if (FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(ImageDirectory(SessionId), ImageFile)))
						{
							Image.Base64Data = FBase64::Encode(Bytes);
							Image.StoredFileName = ImageFile;
						}
						else
						{
							UE_LOG(LogNeoStackAI, Warning, TEXT("ChatStore: missing image sidecar %s for session %s"), *ImageFile, *SessionId);
						}
					}
					else if (bHydrateImages && !Image.MediaId.IsValid())
					{
						ImageObj->TryGetStringField(TEXT("base64"), Image.Base64Data);
					}
					Block.ToolResultImages.Add(MoveTemp(Image));
				}
			}
			Message.ContentBlocks.Add(MoveTemp(Block));
		}
	}

	if (Message.PromptPresentation && !NeoStackPromptPresentation::MatchesMessage(*Message.PromptPresentation, Message)) return false;
	if (Message.PromptPresentation && Message.ContentBlocks.Num() == 1 && Message.ContentBlocks[0].ToolResultImages.IsEmpty())
		Message.ContentBlocks[0].ToolResultImages = NeoStackPromptImages::DescribeImages(*Message.PromptPresentation);
	for (const auto& Part : Message.ContentBlocks) for (const auto& Image : Part.ToolResultImages)
		if (!NeoStackPromptImages::MatchesAttachment(Message, Image)) return false;
	OutMessage = MoveTemp(Message);
	return true;
}

bool FNeoStackChatStore::JsonToMessage(const FString& SessionId, const FString& Json, FACPChatMessage& OutMessage, bool bHydrateImages)
{
	TSharedPtr<FJsonObject> MessageObj;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, MessageObj) || !MessageObj.IsValid())
	{
		return false;
	}
	return ParseMessageObject(SessionId, MessageObj, OutMessage, bHydrateImages);
}

bool FNeoStackChatStore::JsonToMessages(const FString& Json, TArray<FACPChatMessage>& OutMessages)
{
	OutMessages.Reset();
	TArray<TSharedPtr<FJsonValue>> MessageArray;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, MessageArray))
	{
		return false;
	}

	for (const TSharedPtr<FJsonValue>& MessageValue : MessageArray)
	{
		FACPChatMessage Message;
		// Legacy blobs predate sidecars, so images are inline; empty session id
		// skips sidecar resolution.
		if (!MessageValue || MessageValue->Type != EJson::Object
			|| !ParseMessageObject(FString(), MessageValue->AsObject(), Message))
		{
			OutMessages.Reset();
			return false;
		}
		OutMessages.Add(MoveTemp(Message));
	}
	return true;
}
