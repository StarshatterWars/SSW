// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatStoreSnapshot.h"
#include "Chat/ChatStore.h"
#include "Containers/StringConv.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SQLitePreparedStatement.h"

namespace
{
constexpr int64 MaxRawPageBytes = 1024 * 1024;
constexpr int32 MaxIdentityBytes = 4096;
constexpr int32 MaxSessionIdBytes = 1024;
const TCHAR* RevisionTableSql = TEXT("CREATE TABLE chat_session_mutations("
	"session_id TEXT NOT NULL PRIMARY KEY,"
	"revision INTEGER NOT NULL CHECK(typeof(revision)='integer' AND revision>=1),"
	"deleted INTEGER NOT NULL DEFAULT 0 CHECK(deleted IN (0,1)))");

bool ValidSessionId(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > MaxSessionIdBytes) return false;
	for (TCHAR C : Value) if (C == 0) return false;
	return FTCHARToUTF8(*Value, Value.Len()).Length() <= MaxSessionIdBytes;
}

bool SameBaseline(const FNeoStackStoredHistoryBaseline& A, const FNeoStackStoredHistoryBaseline& B)
{
	return A.SessionId.Equals(B.SessionId, ESearchCase::CaseSensitive) && A.StoreGeneration == B.StoreGeneration
		&& A.MutationRevision == B.MutationRevision && A.State == B.State
		&& A.bHasProviderBinding == B.bHasProviderBinding && A.bHasLegacyBlob == B.bHasLegacyBlob
		&& A.AgentName.Equals(B.AgentName, ESearchCase::CaseSensitive)
		&& A.AgentSessionId.Equals(B.AgentSessionId, ESearchCase::CaseSensitive)
		&& A.ProviderId.Equals(B.ProviderId, ESearchCase::CaseSensitive)
		&& A.Transport.Equals(B.Transport, ESearchCase::CaseSensitive)
		&& A.AgentConfigId.Equals(B.AgentConfigId, ESearchCase::CaseSensitive);
}

bool Integer(const FSQLitePreparedStatement& Statement, int32 Column, int64& Out)
{
	ESQLiteColumnType Type;
	return Statement.GetColumnTypeByIndex(Column, Type) && Type == ESQLiteColumnType::Integer
		&& Statement.GetColumnValueByIndex(Column, Out);
}

bool Identity(const FSQLitePreparedStatement& Statement, int32 Column, FString& Out)
{
	ESQLiteColumnType Type;
	TArray<uint8> Bytes;
	if (!Statement.GetColumnTypeByIndex(Column, Type) || Type != ESQLiteColumnType::Blob
		|| !Statement.GetColumnValueByIndex(Column, Bytes) || Bytes.Num() > MaxIdentityBytes) return false;
	if (Bytes.IsEmpty()) { Out.Reset(); return true; }
	if (Bytes.Contains(0)) return false;
	const FUTF8ToTCHAR Decoded(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
	Out = FString(Decoded.Length(), Decoded.Get());
	const FTCHARToUTF8 Encoded(*Out, Out.Len());
	return Encoded.Length() == Bytes.Num()
		&& FMemory::Memcmp(Encoded.Get(), Bytes.GetData(), Bytes.Num()) == 0;
}

struct FRevisionTrigger
{
	FString Name, Table, Sql;
};

// All inputs are fixed SQL identifiers/expressions declared below, never caller
// strings. Each trigger revision participates in the originating transaction.
FString Bump(const TCHAR* Key, const TCHAR* Deleted = nullptr, const TCHAR* Condition = nullptr)
{
	FString Sql = TEXT("INSERT INTO chat_session_mutations(session_id,revision,deleted) ");
	const TCHAR* InitialDeleted = Deleted ? Deleted : TEXT("0");
	Sql += Condition ? FString::Printf(TEXT("SELECT %s,1,%s WHERE %s "), Key, InitialDeleted, Condition)
		: FString::Printf(TEXT("VALUES(%s,1,%s) "), Key, InitialDeleted);
	Sql += TEXT("ON CONFLICT(session_id) DO UPDATE SET revision=chat_session_mutations.revision+1");
	if (Deleted) Sql += TEXT(",deleted=excluded.deleted");
	return Sql + TEXT(";");
}

TArray<FRevisionTrigger> RevisionTriggers()
{
	TArray<FRevisionTrigger> Result;
	Result.Reserve(12);
	for (const TCHAR* Table : { TEXT("chat_sessions"), TEXT("chat_messages"),
		TEXT("chat_messages_v2"), TEXT("provider_bindings") })
	{
		const bool bSession = FCString::Strcmp(Table, TEXT("chat_sessions")) == 0;
		for (const TCHAR* Event : { TEXT("INSERT"), TEXT("UPDATE"), TEXT("DELETE") })
		{
			FRevisionTrigger Trigger;
			Trigger.Table = Table;
			Trigger.Name = FString::Printf(TEXT("ns_revision_v1_%s_%s"), Table, Event);
			FString Body;
			if (FCString::Strcmp(Event, TEXT("DELETE")) == 0)
				Body = Bump(TEXT("OLD.session_id"), bSession ? TEXT("1") : nullptr);
			else
			{
				if (FCString::Strcmp(Event, TEXT("UPDATE")) == 0)
					Body += Bump(TEXT("OLD.session_id"), bSession ? TEXT("1") : nullptr,
						TEXT("OLD.session_id IS NOT NEW.session_id"));
				Body += Bump(TEXT("NEW.session_id"), bSession ? TEXT("CASE WHEN NEW.is_deleted=0 THEN 0 ELSE 1 END") : nullptr);
			}
			// REPLACE's implicit delete need not run DELETE triggers when
			// recursive_triggers=OFF. All UNIQUE keys in these source tables include
			// session_id: the INSERT/UPDATE endpoint still bumps every displaced ID.
			Trigger.Sql = FString::Printf(TEXT("CREATE TRIGGER %s AFTER %s ON %s BEGIN %s END"),
				*Trigger.Name, Event, Table, *Body);
			Result.Add(MoveTemp(Trigger));
		}
	}
	return Result;
}

// Byte length of a column without decoding it.
//
// octet_length(column) gets OPFLAG_BYTELENARG in SQLite 3.43+: the size comes
// from the record header and an oversized payload is never read. SQLite before
// 3.43 (UE 5.5 bundles 3.31.1) has no such function; there the BLOB cast gives
// the same byte count for TEXT, BLOB and NULL in a UTF-8 database, at the cost of
// reading the value. length(text) is not a substitute: it counts characters and
// stops at an embedded NUL.
FString ByteLengthSql(const TCHAR* Expression, const bool bHasOctetLength)
{
	return bHasOctetLength
		? FString::Printf(TEXT("octet_length(%s)"), Expression)
		: FString::Printf(TEXT("length(CAST(%s AS BLOB))"), Expression);
}

FString BaselineSql(const bool bHasOctetLength)
{
	const TCHAR* Fields[] = { TEXT("s.agent_name"), TEXT("s.agent_session_id"),
		TEXT("p.provider_id"), TEXT("p.transport"), TEXT("p.agent_config_id") };
	FString ValidTypes = TEXT("1"), ValidSizes = TEXT("1"), Columns;
	for (const TCHAR* Field : Fields)
	{
		ValidTypes += FString::Printf(TEXT(" AND typeof(%s) IN ('text','null')"), Field);
		const FString Bytes = ByteLengthSql(Field, bHasOctetLength);
		ValidSizes += FString::Printf(TEXT(" AND COALESCE(%s,0)<=%d"), *Bytes, MaxIdentityBytes);
		Columns += FString::Printf(TEXT(",CASE WHEN typeof(%s) IN ('text','null') AND COALESCE(%s,0)<=%d "
			"THEN CAST(COALESCE(%s,'') AS BLOB) ELSE NULL END"), Field, *Bytes, MaxIdentityBytes, Field);
	}
	return TEXT("SELECT s.session_id IS NOT NULL,COALESCE(s.is_deleted,0),COALESCE(m.revision,0),COALESCE(m.deleted,0),")
		+ FString(TEXT("p.session_id IS NOT NULL,EXISTS(SELECT 1 FROM chat_messages l WHERE l.session_id=q.id),"))
		+ ValidTypes + TEXT(",") + ValidSizes + Columns
		+ TEXT(",(SELECT message_index FROM chat_messages_v2 v WHERE v.session_id=q.id ORDER BY message_index ASC LIMIT 1) "
			"FROM (SELECT ?1 AS id) q LEFT JOIN chat_sessions s ON s.session_id=q.id "
			"LEFT JOIN chat_session_mutations m ON m.session_id=q.id LEFT JOIN provider_bindings p ON p.session_id=q.id;");
}

FString RawPageSql(const bool bHasOctetLength)
{
	const FString Bytes = ByteLengthSql(TEXT("message_json"), bHasOctetLength);
	return FString::Printf(TEXT(
		"SELECT message_index,%s,typeof(message_json),"
		"CASE WHEN %s<=?3 THEN CAST(message_json AS BLOB) ELSE NULL END "
		"FROM chat_messages_v2 WHERE session_id=?1 AND message_index>?2 ORDER BY message_index ASC LIMIT ?4;"),
		*Bytes, *Bytes);
}

#if WITH_DEV_AUTOMATION_TESTS
// -NeoStackPortableSqliteByteLength runs every store on the SQLite 3.31 path, so
// the whole native chat suite can cover UE 5.5's SQL on any engine.
bool ForcePortableByteLengthFromCommandLine()
{
	static const bool bForce = FParse::Param(FCommandLine::Get(), TEXT("NeoStackPortableSqliteByteLength"));
	return bForce;
}
#endif
}

ESQLitePreparedStatementStepResult FNeoStackChatStore::StepSnapshotStatement(FSQLitePreparedStatement& Statement)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (SnapshotTestBusyAfterSteps >= 0 && SnapshotTestBusyAfterSteps-- == 0)
		return ESQLitePreparedStatementStepResult::Busy;
#endif
	return Statement.Step();
}

bool FNeoStackChatStore::ExecuteSnapshotStatementDone(const TCHAR* Sql)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bSnapshotTestFailRollback && FCString::Strcmp(Sql, TEXT("ROLLBACK;")) == 0) return false;
#endif
	FSQLitePreparedStatement Statement = Database->PrepareStatement(Sql);
	if (!Statement.IsValid()) return false;
	ON_SCOPE_EXIT { Statement.Reset(); };
	// UE's convenience Execute treats Busy as success. DDL, writes and
	// transaction boundaries in the snapshot API require an actual SQLITE_DONE.
	return StepSnapshotStatement(Statement) == ESQLitePreparedStatementStepResult::Done;
}

bool FNeoStackChatStore::CreateRevisionSchema()
{
	bSnapshotRevisionReady = false;
	bSnapshotActivationAttempted = true;
	// Schema refusal disables the new snapshot API, not existing saved-history
	// browsing. Only an unsuccessful rollback makes this handle unsafe to retain.
	if (!ExecuteSnapshotStatementDone(TEXT("BEGIN IMMEDIATE;"))) return true;
	if (InstallRevisionSchemaInternal() && ExecuteSnapshotStatementDone(TEXT("COMMIT;")))
	{
		bSnapshotRevisionReady = true;
		return true;
	}
	return ExecuteSnapshotStatementDone(TEXT("ROLLBACK;"));
}

bool FNeoStackChatStore::InstallRevisionSchemaInternal()
{
	if (!VerifyRevisionSourceKeys()) return false;
	const FString CreateTable = FString(RevisionTableSql).Replace(TEXT("CREATE TABLE "), TEXT("CREATE TABLE IF NOT EXISTS "), ESearchCase::CaseSensitive);
	if (!ExecuteSnapshotStatementDone(*CreateTable)) return false;
	{
		auto Check = Database->PrepareStatement(TEXT("SELECT sql FROM sqlite_master WHERE type='table' AND name='chat_session_mutations';"));
		if (!Check.IsValid()) return false;
		ON_SCOPE_EXIT { Check.Reset(); };
		FString Definition;
		if (StepSnapshotStatement(Check) != ESQLitePreparedStatementStepResult::Row
			|| !Check.GetColumnValueByIndex(0, Definition)
			|| !Definition.Equals(RevisionTableSql, ESearchCase::CaseSensitive)
			|| StepSnapshotStatement(Check) != ESQLitePreparedStatementStepResult::Done) return false;
	}
	const TArray<FRevisionTrigger> Triggers = RevisionTriggers();
	// Distinguish absent/stale definitions from failed reads. Only the former
	// can request repair; Busy/errors must not become permission to write DDL.
	const auto VerifyTriggers = [&](bool& bComplete)
	{
		bComplete = true;
		for (const FRevisionTrigger& Trigger : Triggers)
		{
			auto Check = Database->PrepareStatement(TEXT("SELECT tbl_name,sql FROM sqlite_master WHERE type='trigger' AND name=?1;"));
			if (!Check.IsValid()) return false;
			ON_SCOPE_EXIT { Check.Reset(); };
			if (!Check.SetBindingValueByIndex(1, Trigger.Name)) return false;
			const auto Step = StepSnapshotStatement(Check);
			if (Step == ESQLitePreparedStatementStepResult::Done) { bComplete = false; continue; }
			if (Step != ESQLitePreparedStatementStepResult::Row) return false;
			FString Table, Sql;
			if (!Check.GetColumnValueByIndex(0, Table) || !Check.GetColumnValueByIndex(1, Sql)
				|| StepSnapshotStatement(Check) != ESQLitePreparedStatementStepResult::Done) return false;
			bComplete &= Table.Equals(Trigger.Table, ESearchCase::CaseSensitive)
				&& Sql.TrimStartAndEnd().Equals(Trigger.Sql, ESearchCase::CaseSensitive);
		}
		return true;
	};
	bool bComplete = false;
	if (!VerifyTriggers(bComplete)) return false;
	if (bComplete) return true; // Existing exact tracking needs no DROP/CREATE.
	for (const FRevisionTrigger& Trigger : Triggers)
	{
		// Reinstall the exact versioned set atomically. A partial or stale prior
		// setup cannot leave a same-name but incorrect trigger silently accepted.
		if (!ExecuteSnapshotStatementDone(*FString::Printf(TEXT("DROP TRIGGER IF EXISTS %s;"), *Trigger.Name))
			|| !ExecuteSnapshotStatementDone(*Trigger.Sql)) return false;
	}
	return VerifyTriggers(bComplete) && bComplete;
}

bool FNeoStackChatStore::VerifyRevisionSourceKeys()
{
	// REPLACE can delete a conflicting row without DELETE triggers. Enforce the
	// exact existing PK shapes/collation used by the endpoint bump proof. A future
	// UNIQUE constraint on another key needs a deliberate trigger migration.
	for (const TCHAR* Table : { TEXT("chat_sessions"), TEXT("chat_messages"),
		TEXT("chat_messages_v2"), TEXT("provider_bindings") })
	{
		const FString ExpectedIndex = FString::Printf(TEXT("sqlite_autoindex_%s_1"), Table);
		{
			auto Query = Database->PrepareStatement(TEXT("SELECT name,\"unique\",origin,partial FROM pragma_index_list(?1);"));
			if (!Query.IsValid()) return false;
			ON_SCOPE_EXIT { Query.Reset(); };
			if (!Query.SetBindingValueByIndex(1, FString(Table))) return false;
			int32 Count = 0, UniqueCount = 0;
			for (;;)
			{
				const auto Step = StepSnapshotStatement(Query);
				if (Step == ESQLitePreparedStatementStepResult::Done) break;
				if (Step != ESQLitePreparedStatementStepResult::Row || ++Count > 32) return false;
				int64 Unique = 0, Partial = 0;
				FString Name, Origin;
				if (!Integer(Query, 1, Unique)) return false;
				if (Unique == 0) continue;
				if (++UniqueCount != 1 || !Integer(Query, 3, Partial) || Partial != 0
					|| !Query.GetColumnValueByIndex(0, Name) || !Query.GetColumnValueByIndex(2, Origin)
					|| !Name.Equals(ExpectedIndex, ESearchCase::CaseSensitive)
					|| !Origin.Equals(TEXT("pk"), ESearchCase::CaseSensitive)) return false;
			}
			if (UniqueCount != 1) return false;
		}
		{
			auto Query = Database->PrepareStatement(TEXT("SELECT name,coll FROM pragma_index_xinfo(?1) WHERE key=1 ORDER BY seqno;"));
			if (!Query.IsValid()) return false;
			ON_SCOPE_EXIT { Query.Reset(); };
			if (!Query.SetBindingValueByIndex(1, ExpectedIndex)) return false;
			const int32 ExpectedCount = FCString::Strcmp(Table, TEXT("chat_messages_v2")) == 0 ? 2 : 1;
			for (int32 Index = 0; Index < ExpectedCount; ++Index)
			{
				if (StepSnapshotStatement(Query) != ESQLitePreparedStatementStepResult::Row) return false;
				FString Name, Collation;
				if (!Query.GetColumnValueByIndex(0, Name) || !Query.GetColumnValueByIndex(1, Collation)
					|| !Name.Equals(Index == 0 ? TEXT("session_id") : TEXT("message_index"), ESearchCase::CaseSensitive)
					|| !Collation.Equals(TEXT("BINARY"), ESearchCase::CaseSensitive)) return false;
			}
			if (StepSnapshotStatement(Query) != ESQLitePreparedStatementStepResult::Done) return false;
		}
	}
	return true;
}

ENeoStackStoredSnapshotResult FNeoStackChatStore::CheckSnapshotCapabilitiesInternal()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bSnapshotTestForceUnsupported) return ENeoStackStoredSnapshotResult::Unavailable;
#endif
	if (SnapshotCapabilityGeneration == StoreGeneration)
		return bSnapshotCapabilitiesSupported ? ENeoStackStoredSnapshotResult::Ready : ENeoStackStoredSnapshotResult::Unavailable;
	// Direct octet_length(column) gets OPFLAG_BYTELENARG in SQLite 3.43+ (UE 5.6
	// and later): oversized text is rejected from record lengths without reading
	// the payload, and a CAST inside that size expression would lose the
	// optimization. UE 5.5's SQLite 3.31.1 has no octet_length at all. Producer
	// history writes are gated on a snapshot baseline, so refusing here would mean
	// no chat is ever saved on that engine; select the portable expression instead.
	bool bHasOctetLength = false;
	bool bProbeNative = true;
#if WITH_DEV_AUTOMATION_TESTS
	bProbeNative = !bSnapshotTestForcePortableByteLength && !ForcePortableByteLengthFromCommandLine();
#endif
	if (bProbeNative)
	{
		// Ask the version before probing. Preparing a statement that names a missing
		// function makes the engine log "Failed to create prepared statement ... no
		// such function: octet_length" on every store open, which reads like a fault
		// in a user's log. If the version cannot be read, fall through to the probe.
		auto Version = Database->PrepareStatement(TEXT("SELECT sqlite_version();"));
		if (Version.IsValid())
		{
			ON_SCOPE_EXIT { Version.Reset(); };
			FString Text;
			TArray<FString> Parts;
			if (StepSnapshotStatement(Version) == ESQLitePreparedStatementStepResult::Row
				&& Version.GetColumnValueByIndex(0, Text)
				&& Text.ParseIntoArray(Parts, TEXT(".")) >= 2
				&& Parts[0].IsNumeric() && Parts[1].IsNumeric())
			{
				const int32 Major = FCString::Atoi(*Parts[0]);
				const int32 Minor = FCString::Atoi(*Parts[1]);
				bProbeNative = Major > 3 || (Major == 3 && Minor >= 43);
			}
		}
	}
	if (bProbeNative)
	{
		auto Probe = Database->PrepareStatement(TEXT("SELECT octet_length('x');"));
		if (Probe.IsValid())
		{
			ON_SCOPE_EXIT { Probe.Reset(); };
			int64 Size = -1;
			if (StepSnapshotStatement(Probe) != ESQLitePreparedStatementStepResult::Row
				|| !Integer(Probe, 0, Size) || Size != 1
				|| StepSnapshotStatement(Probe) != ESQLitePreparedStatementStepResult::Done)
				return ENeoStackStoredSnapshotResult::Unavailable;
			bHasOctetLength = true;
		}
		// Only an explicit missing function selects the portable expression. Any
		// other prepare failure is transient and must not decide the capability.
		else if (!Database->GetLastError().Contains(TEXT("no such function: octet_length"), ESearchCase::CaseSensitive))
		{
			return ENeoStackStoredSnapshotResult::Unavailable;
		}
	}
	if (!bHasOctetLength)
	{
		// 'x' is one byte in UTF-8 and two in UTF-16; the encoding check below is
		// what refuses a UTF-16 database, so only require a positive byte count.
		auto Probe = Database->PrepareStatement(TEXT("SELECT length(CAST('x' AS BLOB));"));
		if (!Probe.IsValid()) return ENeoStackStoredSnapshotResult::Unavailable;
		ON_SCOPE_EXIT { Probe.Reset(); };
		int64 Size = -1;
		if (StepSnapshotStatement(Probe) != ESQLitePreparedStatementStepResult::Row
			|| !Integer(Probe, 0, Size) || Size < 1
			|| StepSnapshotStatement(Probe) != ESQLitePreparedStatementStepResult::Done)
			return ENeoStackStoredSnapshotResult::Unavailable;
	}
	FString Encoding;
	{
		auto Probe = Database->PrepareStatement(TEXT("PRAGMA encoding;"));
		if (!Probe.IsValid()) return ENeoStackStoredSnapshotResult::Unavailable;
		ON_SCOPE_EXIT { Probe.Reset(); };
		if (StepSnapshotStatement(Probe) != ESQLitePreparedStatementStepResult::Row
			|| !Probe.GetColumnValueByIndex(0, Encoding)
			|| StepSnapshotStatement(Probe) != ESQLitePreparedStatementStepResult::Done)
			return ENeoStackStoredSnapshotResult::Unavailable;
	}
	// CAST(text AS BLOB) exposes the DB's native text encoding. Never label
	// UTF-16 bytes as JsonUtf8, or truncate an embedded NUL via FString getters.
	bSnapshotCapabilitiesSupported = Encoding.Equals(TEXT("UTF-8"), ESearchCase::CaseSensitive);
	bSnapshotHasOctetLength = bHasOctetLength;
	SnapshotCapabilityGeneration = StoreGeneration;
	return bSnapshotCapabilitiesSupported ? ENeoStackStoredSnapshotResult::Ready : ENeoStackStoredSnapshotResult::Unavailable;
}

ENeoStackStoredSnapshotResult FNeoStackChatStore::CaptureHistoryBaseline(const FString& SessionId,
	FNeoStackStoredHistoryBaseline& OutBaseline)
{
	if (!ValidSessionId(SessionId)) { OutBaseline = {}; return ENeoStackStoredSnapshotResult::InvalidData; }
	const FString OwnedSessionId = SessionId; // supports refreshing a token using its own SessionId
	OutBaseline = {};
	FScopeLock Scope(&Lock);
	if (!OpenIfNeeded()) return ENeoStackStoredSnapshotResult::Unavailable;
	if (!bSnapshotRevisionReady)
	{
		// Capture is the sole production activation boundary. Failed activation
		// is explicit and latched for this handle, not retried on a UI polling tick.
		if (bSnapshotActivationAttempted) return ENeoStackStoredSnapshotResult::Unavailable;
		bSnapshotActivationAttempted = true;
		if (CheckSnapshotCapabilitiesInternal() != ENeoStackStoredSnapshotResult::Ready)
			return ENeoStackStoredSnapshotResult::Unavailable;
		if (!CreateRevisionSchema())
		{
			// An unsuccessful rollback leaves transaction state unknown. Invalidate
			// tokens immediately and let the existing safe close/backoff path own
			// the handle; never permit ordinary writes into that transaction.
			bInitialized = false;
			StoreGeneration = FGuid::NewGuid();
			(void)DiscardDatabase();
			ScheduleOpenRetry();
			return ENeoStackStoredSnapshotResult::Unavailable;
		}
		if (!bSnapshotRevisionReady) return ENeoStackStoredSnapshotResult::Unavailable;
	}
	return CaptureHistoryBaselineInternal(OwnedSessionId, OutBaseline);
}

ENeoStackStoredSnapshotResult FNeoStackChatStore::CaptureHistoryBaselineInternal(const FString& SessionId,
	FNeoStackStoredHistoryBaseline& OutBaseline)
{
	OutBaseline = {};
	if (!bSnapshotRevisionReady) return ENeoStackStoredSnapshotResult::Unavailable;
	const auto Capability = CheckSnapshotCapabilitiesInternal();
	if (Capability != ENeoStackStoredSnapshotResult::Ready) return Capability;
	static const FString NativeSql = BaselineSql(true);
	static const FString PortableSql = BaselineSql(false);
	auto Statement = Database->PrepareStatement(bSnapshotHasOctetLength ? *NativeSql : *PortableSql);
	if (!Statement.IsValid()) return ENeoStackStoredSnapshotResult::Unavailable;
	ON_SCOPE_EXIT { Statement.Reset(); };
	if (!Statement.SetBindingValueByIndex(1, SessionId)
		|| StepSnapshotStatement(Statement) != ESQLitePreparedStatementStepResult::Row)
		return ENeoStackStoredSnapshotResult::Unavailable;
	int64 Exists = 0, Deleted = 0, Revision = 0, Tombstone = 0, Binding = 0, Legacy = 0, Types = 0, Sizes = 0;
	int64* Values[] = { &Exists, &Deleted, &Revision, &Tombstone, &Binding, &Legacy, &Types, &Sizes };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Values); ++Index)
		if (!Integer(Statement, Index, *Values[Index])) return ENeoStackStoredSnapshotResult::InvalidData;
	if (Revision < 0 || Tombstone < 0 || Tombstone > 1 || Types != 1) return ENeoStackStoredSnapshotResult::InvalidData;
	if (Sizes != 1) return ENeoStackStoredSnapshotResult::TooLarge;
	FNeoStackStoredHistoryBaseline Candidate;
	FString* Identities[] = { &Candidate.AgentName, &Candidate.AgentSessionId,
		&Candidate.ProviderId, &Candidate.Transport, &Candidate.AgentConfigId };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Identities); ++Index)
		if (!Identity(Statement, 8 + Index, *Identities[Index])) return ENeoStackStoredSnapshotResult::InvalidData;
	ESQLiteColumnType FirstType;
	int64 FirstIndex = INDEX_NONE;
	if (!Statement.GetColumnTypeByIndex(13, FirstType)) return ENeoStackStoredSnapshotResult::InvalidData;
	const bool bHasRows = FirstType != ESQLiteColumnType::Null;
	if (bHasRows && (!Integer(Statement, 13, FirstIndex) || FirstIndex < 0 || FirstIndex > MAX_int32))
		return ENeoStackStoredSnapshotResult::InvalidData;
	// An orphaned child source cannot masquerade as an empty, never-seen import.
	if (Exists == 0 && Tombstone == 0 && (bHasRows || Binding != 0 || Legacy != 0))
		return ENeoStackStoredSnapshotResult::InvalidData;
	if (StepSnapshotStatement(Statement) != ESQLitePreparedStatementStepResult::Done)
		return ENeoStackStoredSnapshotResult::Unavailable;
	Candidate.SessionId = SessionId;
	Candidate.StoreGeneration = StoreGeneration;
	Candidate.MutationRevision = Revision;
	Candidate.State = Deleted != 0 || Tombstone != 0 ? ENeoStackStoredBaselineState::Deleted
		: Exists != 0 ? ENeoStackStoredBaselineState::Present : ENeoStackStoredBaselineState::Missing;
	Candidate.bHasProviderBinding = Binding != 0;
	Candidate.bHasLegacyBlob = Legacy != 0;
	OutBaseline = MoveTemp(Candidate);
	return ENeoStackStoredSnapshotResult::Ready;
}

ENeoStackStoredSnapshotResult FNeoStackChatStore::ValidateHistoryBaseline(const FNeoStackStoredHistoryBaseline& Expected)
{
	FScopeLock Scope(&Lock);
	return ValidateHistoryBaselineInternal(Expected);
}

ENeoStackStoredSnapshotResult FNeoStackChatStore::ValidateHistoryBaselineInternal(const FNeoStackStoredHistoryBaseline& Expected)
{
	if (!ValidSessionId(Expected.SessionId) || !Expected.StoreGeneration.IsValid())
		return ENeoStackStoredSnapshotResult::InvalidData;
	// Never reopen a store in order to validate an old handle's token.
	if (Expected.StoreGeneration != StoreGeneration || !bInitialized || !Database.IsValid() || !Database->IsValid())
		return ENeoStackStoredSnapshotResult::Changed;
	FNeoStackStoredHistoryBaseline Current;
	const auto Result = CaptureHistoryBaselineInternal(Expected.SessionId, Current);
	if (Result != ENeoStackStoredSnapshotResult::Ready) return Result;
	return SameBaseline(Expected, Current) ? ENeoStackStoredSnapshotResult::Ready : ENeoStackStoredSnapshotResult::Changed;
}

ENeoStackStoredSnapshotResult FNeoStackChatStore::ReadRawHistoryPage(const FNeoStackStoredHistoryBaseline& Expected,
	int32 AfterIndex, int32 Limit, FNeoStackStoredRawMessagePage& OutPage)
{
	OutPage = {};
	if (AfterIndex < INDEX_NONE || Limit < 1 || Limit > 200) return ENeoStackStoredSnapshotResult::InvalidData;
	FScopeLock Scope(&Lock);
	const auto Before = ValidateHistoryBaselineInternal(Expected);
	if (Before != ENeoStackStoredSnapshotResult::Ready) return Before;
	if (Expected.State == ENeoStackStoredBaselineState::Deleted) return ENeoStackStoredSnapshotResult::Unavailable;
	if (Expected.bHasLegacyBlob) return ENeoStackStoredSnapshotResult::Legacy;
	FNeoStackStoredRawMessagePage Candidate;
	{
		static const FString NativeSql = RawPageSql(true);
		static const FString PortableSql = RawPageSql(false);
		auto Statement = Database->PrepareStatement(bSnapshotHasOctetLength ? *NativeSql : *PortableSql);
		if (!Statement.IsValid()) return ENeoStackStoredSnapshotResult::Unavailable;
		ON_SCOPE_EXIT { Statement.Reset(); };
		if (!Statement.SetBindingValueByIndex(1, Expected.SessionId)
			|| !Statement.SetBindingValueByIndex(2, static_cast<int64>(AfterIndex))
			|| !Statement.SetBindingValueByIndex(3, MaxRawPageBytes)
			|| !Statement.SetBindingValueByIndex(4, Limit + 1)) return ENeoStackStoredSnapshotResult::Unavailable;
		int64 TotalBytes = 0;
		for (;;)
		{
			const auto Step = StepSnapshotStatement(Statement);
			if (Step == ESQLitePreparedStatementStepResult::Done) break;
			if (Step != ESQLitePreparedStatementStepResult::Row) return ENeoStackStoredSnapshotResult::Unavailable;
			int64 Index = 0, Bytes = 0;
			FString Type;
			if (!Integer(Statement, 0, Index) || Index < 0 || Index > MAX_int32 || Index <= AfterIndex
				|| !Integer(Statement, 1, Bytes) || Bytes < 0 || !Statement.GetColumnValueByIndex(2, Type)
				|| Type != TEXT("text")) return ENeoStackStoredSnapshotResult::InvalidData;
			if (Candidate.Messages.Num() == Limit || (!Candidate.Messages.IsEmpty() && Bytes > MaxRawPageBytes - TotalBytes))
			{
				Candidate.bHasMore = true;
				break; // Intentional bounded lookahead stop, never a Busy success.
			}
			if (Bytes > MaxRawPageBytes) return ENeoStackStoredSnapshotResult::TooLarge;
			FNeoStackStoredRawMessage Message;
			Message.MessageIndex = static_cast<int32>(Index);
			ESQLiteColumnType BlobType;
			if (!Statement.GetColumnTypeByIndex(3, BlobType) || BlobType != ESQLiteColumnType::Blob
				|| !Statement.GetColumnValueByIndex(3, Message.JsonUtf8) || Message.JsonUtf8.Num() != Bytes)
				return ENeoStackStoredSnapshotResult::InvalidData;
			TotalBytes += Bytes;
			Candidate.NextAfterIndex = Message.MessageIndex;
			Candidate.Messages.Add(MoveTemp(Message));
		}
	}
	const auto After = ValidateHistoryBaselineInternal(Expected);
	if (After != ENeoStackStoredSnapshotResult::Ready) return After;
	OutPage = MoveTemp(Candidate);
	return ENeoStackStoredSnapshotResult::Ready;
}
