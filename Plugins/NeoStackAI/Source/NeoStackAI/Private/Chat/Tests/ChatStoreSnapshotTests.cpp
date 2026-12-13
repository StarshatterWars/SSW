// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatStore.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SQLitePreparedStatement.h"

class FChatStoreSnapshotFixture
{
public:
	FNeoStackChatStore Store;
	FString Path;
	FChatStoreSnapshotFixture()
	{
		Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()
			/ (TEXT("native-store-baseline-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".sqlite")));
		Store.SnapshotTestDatabasePath = Path;
	}
	~FChatStoreSnapshotFixture()
	{
		Store.Shutdown();
		// Only files belonging to this fixture's exact random DB path. No recursive
		// cleanup, production history, singleton, provider, or image path is used.
		for (const TCHAR* Suffix : { TEXT(""), TEXT("-journal"), TEXT("-wal"), TEXT("-shm") })
			IFileManager::Get().Delete(*(Path + Suffix), false, false, true);
	}
	bool Open() { return Store.Initialize(); }
	bool OpenWithRevision()
	{
		FNeoStackStoredHistoryBaseline Activation;
		return Open() && Baseline(TEXT("fixture-activation"), Activation);
	}
	FSQLiteDatabase& Db() { return *Store.Database; }
	bool CloseChecked() { return Store.DiscardDatabase(); }
	bool CleanupChecked()
	{
		if (!CloseChecked()) return false;
		bool Ok = true;
		for (const TCHAR* Suffix : { TEXT(""), TEXT("-journal"), TEXT("-wal"), TEXT("-shm") })
		{
			const FString File = Path + Suffix;
			if (IFileManager::Get().FileExists(*File)) Ok = IFileManager::Get().Delete(*File, false, false, true) && Ok;
			Ok = !IFileManager::Get().FileExists(*File) && Ok;
		}
		return Ok;
	}
	bool SchemaStepCount(int32& Out)
	{
		BusyAfter(MAX_int32);
		const bool Ok = Schema();
		Out = MAX_int32 - Store.SnapshotTestBusyAfterSteps;
		BusyAfter(INDEX_NONE);
		return Ok && Out > 1 && Out < 256;
	}
	bool RepairStepCount(int32& Out)
	{
		// Restore the identical partial schema after calibration so a later
		// Steps-1 injection reaches the actual repair COMMIT, not verify-only COMMIT.
		return Sql(TEXT("DROP TRIGGER ns_revision_v1_chat_messages_UPDATE;"))
			&& SchemaStepCount(Out) && Sql(TEXT("DROP TRIGGER ns_revision_v1_chat_messages_UPDATE;"));
	}
	static bool Done(FSQLitePreparedStatement& Statement)
	{
		const bool Ok = Statement.Step() == ESQLitePreparedStatementStepResult::Done;
		Statement.Reset(); // UE's public Reset returns void; never imply a checked return.
		return Ok;
	}
	template<typename T> bool Scalar(const TCHAR* SqlText, T& Out)
	{
		auto Statement = Db().PrepareStatement(SqlText);
		if (!Statement.IsValid()) return false;
		ON_SCOPE_EXIT { Statement.Reset(); };
		return Statement.Step() == ESQLitePreparedStatementStepResult::Row
			&& Statement.GetColumnValueByIndex(0, Out)
			&& Statement.Step() == ESQLitePreparedStatementStepResult::Done;
	}
	bool TriggerDefinitionBytes(TArray<uint8>& Out)
	{
		return Scalar(TEXT("SELECT CAST(group_concat(name||':'||sql, char(10)) AS BLOB) FROM "
			"(SELECT name,sql FROM sqlite_master WHERE type='trigger' AND name GLOB 'ns_revision_v1_*' ORDER BY name);"), Out);
	}
	bool Legacy(const FString& Id, const TArray<uint8>& Bytes)
	{
		auto Statement = Db().PrepareStatement(TEXT("INSERT INTO chat_messages(session_id,messages_json) VALUES(?1,CAST(?2 AS TEXT));"));
		if (!Statement.IsValid()) return false;
		ON_SCOPE_EXIT { Statement.Reset(); };
		return Statement.SetBindingValueByIndex(1, Id) && Statement.SetBindingValueByIndex(2, MakeArrayView(Bytes))
			&& Statement.Step() == ESQLitePreparedStatementStepResult::Done;
	}
	static FString SerializeSyntheticMessage(int32 Index, int32 TextCharacters)
	{
		// Serialization happens once, outside all timed samples. Every default
		// time/GUID is replaced; images are empty, so this codec cannot touch sidecars.
		const FDateTime Time(2026, 1, 2, 3, 4, 5, 123);
		FACPChatMessage Message;
		Message.MessageId = FGuid(0x31e68217, 0x76914d16, 0x8024bdd1, Index + 1);
		Message.Timestamp = Time; Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
		FACPContentBlock Text; Text.Timestamp = Time; Text.Text = FString::ChrN(TextCharacters, TEXT('x'));
		Text.Type = EACPContentBlockType::Text; Text.bIsStreaming = true;
		Message.ContentBlocks.Add(MoveTemp(Text));
		if (Index % 4 == 0)
		{
			FACPContentBlock Call; Call.Timestamp = Time; Call.Type = EACPContentBlockType::ToolCall;
			Call.ToolCallId = FString::Printf(TEXT("fixture-read-%d"), Index); Call.ToolName = TEXT("read_file");
			Call.ToolArguments = TEXT("{\"path\":\"Source/Synthetic.cpp\"}"); Call.ToolCallStatus = TEXT("completed");
			Message.ContentBlocks.Add(Call);
			Call.Type = EACPContentBlockType::ToolResult; Call.ToolResultContent = TEXT("Synthetic result, no disk read.");
			Message.ContentBlocks.Add(MoveTemp(Call));
		}
		return FNeoStackChatStore::MessageToJson(TEXT("benchmark"), Message);
	}
	bool Schema() { return Store.CreateRevisionSchema() && Store.bSnapshotRevisionReady; }
	void BusyAfter(int32 Steps) { Store.SnapshotTestBusyAfterSteps = Steps; }
	void ForceUnsupported(bool Value) { Store.bSnapshotTestForceUnsupported = Value; }
	void ForcePortableByteLength(bool Value) { Store.bSnapshotTestForcePortableByteLength = Value; }
	bool UsesOctetLength() const { return Store.bSnapshotHasOctetLength; }
	void ForceRollbackFailure(bool Value) { Store.bSnapshotTestFailRollback = Value; }
	int32 RemainingSteps() const { return Store.SnapshotTestBusyAfterSteps; }
	bool IsReady() const { return Store.bSnapshotRevisionReady; }
	bool ActivationAttempted() const { return Store.bSnapshotActivationAttempted; }
	FGuid Generation() const { return Store.StoreGeneration; }
	bool PrimeCapabilities() { return Store.CheckSnapshotCapabilitiesInternal() == ENeoStackStoredSnapshotResult::Ready; }
	bool HasOpenHandle() const { return Store.Database.IsValid() && Store.Database->IsValid(); }
	bool ShutdownWithHeldStatementAndReclaim()
	{
		if (!HasOpenHandle()) return false;
		// This fixture owns this allocation and exact database path. Shutdown's
		// safety path releases ownership when a prepared statement blocks Close.
		FSQLiteDatabase* Retained = Store.Database.Get();
		{
			auto Held = Retained->PrepareStatement(TEXT("SELECT 1;"));
			if (!Held.IsValid()) return false;
			// Prove the installed wrapper refuses Close while the statement lives.
			if (Retained->Close()) return false;
			Store.Shutdown();
			if (Store.Database.IsValid()) return false;
		} // Finalize the held statement before closing the released allocation.
		const bool Closed = Retained->Close();
		if (Closed) delete Retained;
		// As in production, never destroy a still-open FSQLiteDatabase on failure.
		return Closed;
	}
	bool Sql(const FString& Text)
	{
		auto Statement = Store.Database->PrepareStatement(*Text);
		if (!Statement.IsValid()) return false;
		ON_SCOPE_EXIT { Statement.Reset(); };
		return Statement.Step() == ESQLitePreparedStatementStepResult::Done;
	}
	bool Session(const FString& Id)
	{
		FACPSessionMetadata Metadata;
		Metadata.SessionId = Id; Metadata.AgentName = TEXT("FixtureAgent");
		Metadata.AgentSessionId = TEXT("ExactProviderSession");
		Metadata.Title = TEXT("Isolated history baseline fixture");
		Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime::UtcNow();
		return Store.UpsertSession(Metadata);
	}
	bool Baseline(const FString& Id, FNeoStackStoredHistoryBaseline& Out)
	{
		return Store.CaptureHistoryBaseline(Id, Out) == ENeoStackStoredSnapshotResult::Ready;
	}
	bool Raw(const FString& Id, int64 Index, const TArray<uint8>& Bytes)
	{
		auto Statement = Store.Database->PrepareStatement(TEXT(
			"INSERT INTO chat_messages_v2(session_id,message_index,message_json) VALUES(?1,?2,CAST(?3 AS TEXT)) "
			"ON CONFLICT(session_id,message_index) DO UPDATE SET message_json=excluded.message_json;"));
		if (!Statement.IsValid()) return false;
		ON_SCOPE_EXIT { Statement.Reset(); };
		return Statement.SetBindingValueByIndex(1, Id) && Statement.SetBindingValueByIndex(2, Index)
			&& Statement.SetBindingValueByIndex(3, MakeArrayView(Bytes))
			&& Statement.Step() == ESQLitePreparedStatementStepResult::Done;
	}
	static TArray<uint8> Utf8(const FString& Text)
	{
		const FTCHARToUTF8 Converted(*Text, Text.Len());
		TArray<uint8> Result;
		Result.Append(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length());
		return Result;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreBaselineRevisionTest, "NeoStack.NativeChat.StoreBaseline.Revision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreBaselineRevisionTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	if (!TestTrue(TEXT("Open explicit isolated file with production schema"), F.OpenWithRevision())) return false;
	FNeoStackStoredHistoryBaseline Missing, Before, After;
	TestTrue(TEXT("Missing state is captured without creating history"), F.Baseline(TEXT("a"), Missing));
	TestTrue(TEXT("Never-seen session has revision zero"), Missing.State == ENeoStackStoredBaselineState::Missing && Missing.MutationRevision == 0);
	TestTrue(TEXT("Create session"), F.Session(TEXT("a")));
	TestTrue(TEXT("Creation invalidates missing baseline"), F.Store.ValidateHistoryBaseline(Missing) == ENeoStackStoredSnapshotResult::Changed);
	auto Mutation = [&](const TCHAR* Label, const FString& Sql)
	{
		bool Ok = F.Baseline(TEXT("a"), Before) && F.Sql(Sql) && F.Baseline(TEXT("a"), After);
		TestTrue(Label, Ok && After.MutationRevision > Before.MutationRevision);
		TestTrue(TEXT("Mutation invalidates previous token"), F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);
	};
	Mutation(TEXT("Metadata update advances revision"), TEXT("UPDATE chat_sessions SET title='changed' WHERE session_id='a';"));
	Mutation(TEXT("Legacy insert advances revision"), TEXT("INSERT INTO chat_messages(session_id,messages_json) VALUES('a','[]');"));
	Mutation(TEXT("Legacy update advances revision"), TEXT("UPDATE chat_messages SET updated_at='changed' WHERE session_id='a';"));
	Mutation(TEXT("Legacy delete advances revision"), TEXT("DELETE FROM chat_messages WHERE session_id='a';"));
	Mutation(TEXT("V2 insert advances revision"), TEXT("INSERT INTO chat_messages_v2(session_id,message_index,message_json) VALUES('a',0,'{}');"));
	Mutation(TEXT("V2 update advances revision"), TEXT("UPDATE chat_messages_v2 SET message_json='{\"changed\":true}' WHERE session_id='a';"));
	Mutation(TEXT("V2 delete advances revision"), TEXT("DELETE FROM chat_messages_v2 WHERE session_id='a';"));
	Mutation(TEXT("Binding insert advances revision"), TEXT("INSERT INTO provider_bindings(session_id,provider_id,transport,agent_config_id) VALUES('a','Provider','runtime_host','Config');"));
	Mutation(TEXT("Binding payload update advances revision"), TEXT("UPDATE provider_bindings SET runtime_payload_json='{\"new\":true}' WHERE session_id='a';"));
	TestTrue(TEXT("Capture binding identities"), F.Baseline(TEXT("a"), Before));
	TestTrue(TEXT("Exact case-sensitive provider identity retained"), Before.ProviderId.Equals(TEXT("Provider"), ESearchCase::CaseSensitive));
	auto Forged = Before; Forged.ProviderId = TEXT("provider");
	TestTrue(TEXT("Case-only identity mismatch rejects token"), F.Store.ValidateHistoryBaseline(Forged) == ENeoStackStoredSnapshotResult::Changed);
	Mutation(TEXT("Binding delete advances revision"), TEXT("DELETE FROM provider_bindings WHERE session_id='a';"));
	TestTrue(TEXT("Unchanged state validates"), F.Store.ValidateHistoryBaseline(After) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Unrelated session writes stay independent"), F.Session(TEXT("other"))
		&& F.Store.ValidateHistoryBaseline(After) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Begin rollback fixture"), F.Sql(TEXT("BEGIN IMMEDIATE;")));
	TestTrue(TEXT("Write inside rollback"), F.Sql(TEXT("UPDATE chat_sessions SET title='rollback' WHERE session_id='a';")));
	TestTrue(TEXT("Rollback data and trigger revision together"), F.Sql(TEXT("ROLLBACK;"))
		&& F.Store.ValidateHistoryBaseline(After) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Soft deletion"), F.Store.MarkSessionDeleted(TEXT("a")) && F.Baseline(TEXT("a"), Before));
	TestTrue(TEXT("Soft deletion is explicit"), Before.State == ENeoStackStoredBaselineState::Deleted);
	// UpsertSession can resurrect a session; the snapshot token detects that.
	TestTrue(TEXT("Existing upsert recreation advances retained revision"), F.Session(TEXT("a")) && F.Baseline(TEXT("a"), After)
		&& After.State == ENeoStackStoredBaselineState::Present && After.MutationRevision > Before.MutationRevision);
	TestTrue(TEXT("Physical deletion"), F.Sql(TEXT("DELETE FROM chat_sessions WHERE session_id='a';")) && F.Baseline(TEXT("a"), Before));
	TestTrue(TEXT("Physical deletion retains durable tombstone"), Before.State == ENeoStackStoredBaselineState::Deleted);
	TestTrue(TEXT("Same-ID recreation cannot reset revision"), F.Session(TEXT("a")) && F.Baseline(TEXT("a"), After)
		&& After.MutationRevision > Before.MutationRevision
		&& F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);

	for (const TCHAR* Mode : { TEXT("OFF"), TEXT("ON") })
	{
		TestTrue(TEXT("Set recursive trigger mode"), F.Sql(FString(TEXT("PRAGMA recursive_triggers=")) + Mode + TEXT(";")));
		for (const TCHAR* Table : { TEXT("chat_messages"), TEXT("chat_messages_v2"), TEXT("provider_bindings") })
		{
			TestTrue(TEXT("Create key-move parents"), F.Session(TEXT("move-a")) && F.Session(TEXT("move-b")));
			FString Fields, Values;
			if (FCString::Strcmp(Table, TEXT("chat_messages")) == 0) { Fields = TEXT("session_id,messages_json"); Values = TEXT(",'[]'"); }
			else if (FCString::Strcmp(Table, TEXT("chat_messages_v2")) == 0) { Fields = TEXT("session_id,message_index,message_json"); Values = TEXT(",0,'{}'"); }
			else { Fields = TEXT("session_id,provider_id"); Values = TEXT(",'fixture'"); }
			for (const TCHAR* Id : { TEXT("move-a"), TEXT("move-b") })
				TestTrue(TEXT("Seed source/destination rows"), F.Sql(FString::Printf(TEXT("INSERT OR REPLACE INTO %s(%s) VALUES('%s'%s);"), Table, *Fields, Id, *Values)));
			FNeoStackStoredHistoryBaseline OldA, OldB, NewA, NewB;
			TestTrue(TEXT("Capture both key-move endpoints"), F.Baseline(TEXT("move-a"), OldA) && F.Baseline(TEXT("move-b"), OldB));
			TestTrue(TEXT("UPDATE OR REPLACE changes session key"), F.Sql(FString::Printf(TEXT("UPDATE OR REPLACE %s SET session_id='move-b' WHERE session_id='move-a';"), Table)));
			TestTrue(TEXT("Both affected session revisions advance in either recursive mode"), F.Baseline(TEXT("move-a"), NewA)
				&& F.Baseline(TEXT("move-b"), NewB) && NewA.MutationRevision > OldA.MutationRevision && NewB.MutationRevision > OldB.MutationRevision);
			TestTrue(TEXT("Capture REPLACE destination"), F.Baseline(TEXT("move-b"), OldB));
			TestTrue(TEXT("INSERT OR REPLACE advances displaced key with delete recursion off or on"),
				F.Sql(FString::Printf(TEXT("INSERT OR REPLACE INTO %s(%s) VALUES('move-b'%s);"), Table, *Fields, *Values))
				&& F.Baseline(TEXT("move-b"), NewB) && NewB.MutationRevision > OldB.MutationRevision);
			TestTrue(TEXT("Clear key-move child fixture"), F.Sql(FString::Printf(TEXT("DELETE FROM %s WHERE session_id IN ('move-a','move-b');"), Table)));
		}
		TestTrue(TEXT("Seed parent replacement endpoints"), F.Session(TEXT("parent-a")) && F.Session(TEXT("parent-b")));
		FNeoStackStoredHistoryBaseline OldA, OldB, NewA, NewB;
		F.Baseline(TEXT("parent-a"), OldA); F.Baseline(TEXT("parent-b"), OldB);
		TestTrue(TEXT("Parent UPDATE OR REPLACE revises both endpoints"), F.Sql(TEXT("UPDATE OR REPLACE chat_sessions SET session_id='parent-b' WHERE session_id='parent-a';"))
			&& F.Baseline(TEXT("parent-a"), NewA) && F.Baseline(TEXT("parent-b"), NewB)
			&& NewA.State == ENeoStackStoredBaselineState::Deleted && NewA.MutationRevision > OldA.MutationRevision && NewB.MutationRevision > OldB.MutationRevision);
		F.Baseline(TEXT("parent-b"), OldB);
		TestTrue(TEXT("Parent REPLACE retains monotonic revision"), F.Sql(TEXT("INSERT OR REPLACE INTO chat_sessions(session_id,agent_name) VALUES('parent-b','replaced');"))
			&& F.Baseline(TEXT("parent-b"), NewB) && NewB.MutationRevision > OldB.MutationRevision);
	}
	TestTrue(TEXT("Capture before idempotent schema repair"), F.Baseline(TEXT("a"), Before));
	TestTrue(TEXT("Simulate partial prior trigger setup"), F.Sql(TEXT("DROP TRIGGER ns_revision_v1_chat_messages_UPDATE;")));
	TestTrue(TEXT("Repair schema atomically without revising existing histories"), F.Schema()
		&& F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Ready);
	F.Store.Shutdown();
	TestTrue(TEXT("Closed handle token is rejected without reopening"), F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);
	TestTrue(TEXT("Reopen same explicit file"), F.OpenWithRevision() && F.Baseline(TEXT("a"), After));
	TestEqual(TEXT("Revision persists across reopen"), After.MutationRevision, Before.MutationRevision);
	TestTrue(TEXT("Reopen uses a new exact handle generation"), After.StoreGeneration != Before.StoreGeneration
		&& F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreBaselineRawPageTest, "NeoStack.NativeChat.StoreBaseline.RawPages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreBaselineRawPageTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	if (!TestTrue(TEXT("Open isolated raw page fixture"), F.OpenWithRevision() && F.Session(TEXT("raw")))) return false;
	const auto Exact = FChatStoreSnapshotFixture::Utf8(TEXT("{\"messageId\":\"keep\",\"unknown\":{\"new\":true},\"contexts\":[{\"path\":\"/Game/Keep\"}],\"images\":[{\"base64\":\"YWJj\"}],\"text\":\"Unicode Ω\"}"));
	TArray<uint8> WithNull = Exact; WithNull.Add(0); WithNull.Add('x');
	TestTrue(TEXT("Seed exact raw bytes and non-contiguous indices"), F.Raw(TEXT("raw"), 0, Exact) && F.Raw(TEXT("raw"), 7, WithNull));
	FNeoStackStoredHistoryBaseline Baseline;
	FNeoStackStoredRawMessagePage Page;
	TestTrue(TEXT("Capture raw baseline"), F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("First bounded raw page"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 1, Page) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Raw inline media/context/unknown fields survive unchanged"), Page.Messages.Num() == 1 && Page.Messages[0].JsonUtf8 == Exact
		&& Page.Messages[0].MessageIndex == 0 && Page.NextAfterIndex == 0 && Page.bHasMore);
	TestTrue(TEXT("Forward page retains embedded NUL and exact index"), F.Store.ReadRawHistoryPage(Baseline, 0, 1, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 1 && Page.Messages[0].JsonUtf8 == WithNull && Page.Messages[0].MessageIndex == 7 && !Page.bHasMore);
	TestTrue(TEXT("Raw read does not mutate baseline"), F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Mutation between pages"), F.Raw(TEXT("raw"), 7, Exact));
	TestTrue(TEXT("Changed baseline clears all page output"), F.Store.ReadRawHistoryPage(Baseline, 0, 1, Page) == ENeoStackStoredSnapshotResult::Changed
		&& Page.Messages.IsEmpty() && Page.NextAfterIndex == INDEX_NONE && !Page.bHasMore);
	TestTrue(TEXT("Seed legacy and mixed source"), F.Sql(TEXT("INSERT INTO chat_messages(session_id,messages_json) VALUES('raw','[]');")) && F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("Mixed legacy source explicitly refuses without migration"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Legacy
		&& Page.Messages.IsEmpty() && F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Remove v2 while retaining legacy"), F.Sql(TEXT("DELETE FROM chat_messages_v2 WHERE session_id='raw';")) && F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("Legacy-only empty blob is not treated as absent"), Baseline.bHasLegacyBlob
		&& F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Legacy);
	TestTrue(TEXT("Explicit empty present source"), F.Sql(TEXT("DELETE FROM chat_messages WHERE session_id='raw';")) && F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("Present empty page is usable and complete"), Baseline.State == ENeoStackStoredBaselineState::Present
		&& F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Ready && Page.Messages.IsEmpty() && !Page.bHasMore);
	bool RowSeed = F.Sql(TEXT("BEGIN IMMEDIATE;"));
	for (int32 Index = 0; RowSeed && Index < 201; ++Index) RowSeed = F.Raw(TEXT("raw"), Index, Exact);
	if (RowSeed) RowSeed = F.Sql(TEXT("COMMIT;")); else F.Sql(TEXT("ROLLBACK;"));
	TestTrue(TEXT("Seed exact row-cap boundary"), RowSeed && F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("Two-hundred-row cap preserves a continuation"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 200, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 200 && Page.NextAfterIndex == 199 && Page.bHasMore);
	TestTrue(TEXT("Final row follows bounded page"), F.Store.ReadRawHistoryPage(Baseline, 199, 200, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 1 && Page.Messages[0].MessageIndex == 200 && !Page.bHasMore);
	TestTrue(TEXT("Invalid limits and cursors refuse with empty output"), F.Store.ReadRawHistoryPage(Baseline, -2, 1, Page) == ENeoStackStoredSnapshotResult::InvalidData
		&& F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 201, Page) == ENeoStackStoredSnapshotResult::InvalidData && Page.Messages.IsEmpty());
	TestTrue(TEXT("Clear row-cap fixture"), F.Sql(TEXT("DELETE FROM chat_messages_v2 WHERE session_id='raw';")));
	TArray<uint8> Large; Large.Init('x', 600 * 1024);
	TestTrue(TEXT("Seed page-byte boundary"), F.Raw(TEXT("raw"), 0, Large) && F.Raw(TEXT("raw"), 1, Large) && F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("Byte cap stops before second large row"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 200, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 1 && Page.Messages[0].JsonUtf8.Num() == Large.Num() && Page.bHasMore);
	TestTrue(TEXT("Byte-bounded continuation advances"), F.Store.ReadRawHistoryPage(Baseline, Page.NextAfterIndex, 200, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 1 && Page.Messages[0].MessageIndex == 1 && !Page.bHasMore);
	Large.Init('x', 1024 * 1024 + 1);
	TestTrue(TEXT("Seed oversized first row"), F.Raw(TEXT("raw"), 0, Large) && F.Baseline(TEXT("raw"), Baseline));
	TestTrue(TEXT("Oversized first row refuses without returning a prefix"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 200, Page) == ENeoStackStoredSnapshotResult::TooLarge && Page.Messages.IsEmpty());
	TestTrue(TEXT("Invalid negative index is detected"), F.Raw(TEXT("raw"), -2, Exact)
		&& F.Store.CaptureHistoryBaseline(TEXT("raw"), Baseline) == ENeoStackStoredSnapshotResult::InvalidData && Baseline.SessionId.IsEmpty());
	return true;
}

// UE 5.5 bundles SQLite 3.31.1, which has no octet_length(). Every history write
// is gated on a snapshot baseline, so when the capability probe refused that
// engine no chat was ever saved. The probe now selects a portable byte-length
// expression; this runs that SQL on whatever engine the suite is built for.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreBaselinePortableByteLengthTest, "NeoStack.NativeChat.StoreBaseline.PortableByteLength",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreBaselinePortableByteLengthTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	F.ForcePortableByteLength(true);
	if (!TestTrue(TEXT("A store without octet_length still activates snapshots"), F.OpenWithRevision() && F.Session(TEXT("portable")))) return false;
	TestTrue(TEXT("Capabilities are supported on the portable expression"), F.PrimeCapabilities() && !F.UsesOctetLength());

	FNeoStackStoredHistoryBaseline Baseline, Output;
	TestTrue(TEXT("Baseline of a present session is Ready"), F.Baseline(TEXT("portable"), Baseline)
		&& Baseline.State == ENeoStackStoredBaselineState::Present);
	TestTrue(TEXT("Baseline of a missing session is Ready, which is what grants a producer write token"),
		F.Store.CaptureHistoryBaseline(TEXT("portable-new-chat"), Output) == ENeoStackStoredSnapshotResult::Ready
		&& Output.State == ENeoStackStoredBaselineState::Missing);

	// The identity limit is 4096 BYTES. 'Ω' is two bytes in UTF-8, so 2048 of them
	// sit exactly on the limit and 2049 exceed it, while both are under 4096
	// characters: a character-counting fallback would accept the second one.
	TestTrue(TEXT("Seed identity exactly at the byte limit"), F.Sql(TEXT("UPDATE chat_sessions SET agent_name=replace(printf('%02048d',0),'0','Ω') WHERE session_id='portable';")));
	TestTrue(TEXT("Identity at the byte limit is accepted"), F.Store.CaptureHistoryBaseline(TEXT("portable"), Output) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Seed identity two bytes over the limit"), F.Sql(TEXT("UPDATE chat_sessions SET agent_name=replace(printf('%02049d',0),'0','Ω') WHERE session_id='portable';")));
	TestTrue(TEXT("Identity over the byte limit refuses without truncation"),
		F.Store.CaptureHistoryBaseline(TEXT("portable"), Output) == ENeoStackStoredSnapshotResult::TooLarge && Output.SessionId.IsEmpty());
	TestTrue(TEXT("Restore a small identity"), F.Sql(TEXT("UPDATE chat_sessions SET agent_name='agent' WHERE session_id='portable';")) && F.Baseline(TEXT("portable"), Baseline));

	// Raw pages: exact bytes survive, including multi-byte text and an embedded
	// NUL, which length(text) would have truncated.
	const auto Exact = FChatStoreSnapshotFixture::Utf8(TEXT("{\"messageId\":\"keep\",\"text\":\"Unicode Ω and more Ω\"}"));
	TArray<uint8> WithNull = Exact; WithNull.Add(0); WithNull.Add('x');
	FNeoStackStoredRawMessagePage Page;
	TestTrue(TEXT("Seed raw rows"), F.Raw(TEXT("portable"), 0, Exact) && F.Raw(TEXT("portable"), 1, WithNull) && F.Baseline(TEXT("portable"), Baseline));
	TestTrue(TEXT("Raw page returns exact bytes"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 2 && Page.Messages[0].JsonUtf8 == Exact && Page.Messages[1].JsonUtf8 == WithNull && !Page.bHasMore);

	TestTrue(TEXT("Clear rows"), F.Sql(TEXT("DELETE FROM chat_messages_v2 WHERE session_id='portable';")));
	TArray<uint8> Large; Large.Init('x', 600 * 1024);
	TestTrue(TEXT("Seed page-byte boundary"), F.Raw(TEXT("portable"), 0, Large) && F.Raw(TEXT("portable"), 1, Large) && F.Baseline(TEXT("portable"), Baseline));
	TestTrue(TEXT("Byte cap stops before the second large row"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 200, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 1 && Page.Messages[0].JsonUtf8.Num() == Large.Num() && Page.bHasMore);
	Large.Init('x', 1024 * 1024 + 1);
	TestTrue(TEXT("Seed oversized first row"), F.Raw(TEXT("portable"), 0, Large) && F.Baseline(TEXT("portable"), Baseline));
	TestTrue(TEXT("Oversized row refuses without returning a prefix"),
		F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 200, Page) == ENeoStackStoredSnapshotResult::TooLarge && Page.Messages.IsEmpty());

	// The same fixture on the native expression must agree, so the two paths
	// cannot drift apart silently on engines that have octet_length.
	FChatStoreSnapshotFixture Native;
	if (TestTrue(TEXT("Open a native-expression store"), Native.OpenWithRevision() && Native.Session(TEXT("native")) && Native.PrimeCapabilities()))
	{
		if (Native.UsesOctetLength())
		{
			TestTrue(TEXT("Native: identity at the byte limit"), Native.Sql(TEXT("UPDATE chat_sessions SET agent_name=replace(printf('%02048d',0),'0','Ω') WHERE session_id='native';"))
				&& Native.Store.CaptureHistoryBaseline(TEXT("native"), Output) == ENeoStackStoredSnapshotResult::Ready);
			TestTrue(TEXT("Native: identity over the byte limit"), Native.Sql(TEXT("UPDATE chat_sessions SET agent_name=replace(printf('%02049d',0),'0','Ω') WHERE session_id='native';"))
				&& Native.Store.CaptureHistoryBaseline(TEXT("native"), Output) == ENeoStackStoredSnapshotResult::TooLarge);
		}
		else
		{
			AddInfo(TEXT("This engine's SQLite has no octet_length(); the portable expression is the production path here."));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreBaselineFailureTest, "NeoStack.NativeChat.StoreBaseline.Failure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreBaselineFailureTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	if (!TestTrue(TEXT("Open isolated failure fixture"), F.OpenWithRevision() && F.Session(TEXT("failure")))) return false;
	const auto Bytes = FChatStoreSnapshotFixture::Utf8(TEXT("{\"exact\":true}"));
	TestTrue(TEXT("Seed raw source"), F.Raw(TEXT("failure"), 0, Bytes));
	FNeoStackStoredHistoryBaseline Baseline, Output;
	TestTrue(TEXT("Capture before injected Busy"), F.Baseline(TEXT("failure"), Baseline));
	F.ForceUnsupported(true); Output = Baseline;
	TestTrue(TEXT("Unsupported snapshot capability refuses without changing existing store availability"),
		F.Store.CaptureHistoryBaseline(TEXT("failure"), Output) == ENeoStackStoredSnapshotResult::Unavailable
		&& Output.SessionId.IsEmpty() && F.Store.IsAvailable() && F.Session(TEXT("independent-capability-write")));
	F.ForceUnsupported(false);
	TestTrue(TEXT("Capability refusal did not alter the original history"), F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Ready);
	F.BusyAfter(0); Output = Baseline;
	TestTrue(TEXT("Busy baseline never becomes absent/Ready"), F.Store.CaptureHistoryBaseline(TEXT("failure"), Output) == ENeoStackStoredSnapshotResult::Unavailable && Output.SessionId.IsEmpty());
	F.BusyAfter(1); Output = Baseline;
	TestTrue(TEXT("Busy after baseline row rejects rather than treating missing Done as success"), F.Store.CaptureHistoryBaseline(TEXT("failure"), Output) == ENeoStackStoredSnapshotResult::Unavailable && Output.SessionId.IsEmpty());
	FNeoStackStoredRawMessagePage Page;
	F.BusyAfter(3); // baseline Row/Done, raw Row, then Busy instead of Done
	TestTrue(TEXT("Busy after a copied raw row clears partial output"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Unavailable && Page.Messages.IsEmpty());
	F.BusyAfter(4); // baseline Row/Done, raw Row/Done, post-read baseline Busy
	TestTrue(TEXT("Busy final validation does not publish a page"), F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Unavailable && Page.Messages.IsEmpty());
	F.BusyAfter(23); // Busy during strict key/schema reads must not masquerade as missing schema.
	TestFalse(TEXT("Busy schema installation fails"), F.Schema());
	TestTrue(TEXT("Unverified schema never leaves revision tracking marked ready"), F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Unavailable);
	TestTrue(TEXT("Failed schema transaction restores prior triggers and existing writers"), F.Store.IsAvailable()
		&& F.Raw(TEXT("failure"), 0, Bytes) && F.Session(TEXT("schema-rollback-seed")));
	TestTrue(TEXT("Schema remains reinstallable and detects that intervening write"), F.Schema()
		&& F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Changed);
	FNeoStackStoredHistoryBaseline RollbackProof;
	TestTrue(TEXT("Session-insert tracking remains intact after rollback"), F.Baseline(TEXT("schema-rollback-seed"), RollbackProof)
		&& RollbackProof.MutationRevision > 0);
	TestTrue(TEXT("Seed unsupported replacement key"), F.Sql(TEXT("CREATE UNIQUE INDEX fixture_unsupported_key ON provider_bindings(provider_id);")));
	TestFalse(TEXT("A new UNIQUE key cannot silently violate REPLACE trigger coverage"), F.Schema());
	FNeoStackStoredMessagePage Browse;
	TestTrue(TEXT("Unsupported snapshot schema leaves existing saved-history browsing usable"), F.Store.IsAvailable()
		&& F.Store.LoadMessagesBefore(TEXT("failure"), INDEX_NONE, 5, Browse) && Browse.Messages.Num() == 1
		&& F.Store.CaptureHistoryBaseline(TEXT("failure"), Output) == ENeoStackStoredSnapshotResult::Unavailable && Output.SessionId.IsEmpty());
	TestTrue(TEXT("Remove unsupported key and restore schema"), F.Sql(TEXT("DROP INDEX fixture_unsupported_key;")) && F.Schema());
	TestTrue(TEXT("Set largest valid integer revision"), F.Sql(TEXT("UPDATE chat_session_mutations SET revision=9223372036854775807 WHERE session_id='failure';")));
	TestTrue(TEXT("Maximum revision remains readable"), F.Baseline(TEXT("failure"), Baseline) && Baseline.MutationRevision == MAX_int64);
	TestFalse(TEXT("Overflow rejects the originating write instead of wrapping"), F.Sql(TEXT("UPDATE chat_sessions SET agent_name='changed' WHERE session_id='failure';")));
	TestTrue(TEXT("Overflow leaves source and revision unchanged"), F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Ready);
	TestTrue(TEXT("Create separate identity limit fixture"), F.Session(TEXT("identity")));
	TestTrue(TEXT("Seed oversized identity through SQL"), F.Sql(TEXT("UPDATE chat_sessions SET agent_name=printf('%05000d',1) WHERE session_id='identity';")));
	TestTrue(TEXT("Identity refuses without truncation"), F.Store.CaptureHistoryBaseline(TEXT("identity"), Output) == ENeoStackStoredSnapshotResult::TooLarge && Output.SessionId.IsEmpty());
	TestTrue(TEXT("Empty or oversized requested identifiers refuse"), F.Store.CaptureHistoryBaseline(TEXT(""), Output) == ENeoStackStoredSnapshotResult::InvalidData
		&& F.Store.CaptureHistoryBaseline(FString::ChrN(1025, 'x'), Output) == ENeoStackStoredSnapshotResult::InvalidData);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreBaselinePreexistingTest, "NeoStack.NativeChat.StoreBaseline.Preexisting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreBaselinePreexistingTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	int64 Count = -1;
	if (!TestTrue(TEXT("Open production old schema before any ledger or trigger exists"), F.Open()
		&& F.Scalar(TEXT("SELECT count(*) FROM sqlite_master WHERE name='chat_session_mutations' OR name GLOB 'ns_revision_v1_*';"), Count)
		&& Count == 0 && F.Session(TEXT("old")))) return false;
	const FString Serialized = FChatStoreSnapshotFixture::SerializeSyntheticMessage(0, 23);
	const auto V2 = FChatStoreSnapshotFixture::Utf8(Serialized);
	const auto Legacy = FChatStoreSnapshotFixture::Utf8(TEXT("[ ") + Serialized + TEXT(" ]"));
	if (!TestTrue(TEXT("Populate both old sources and provider binding before trigger installation"), !Serialized.IsEmpty()
		&& F.Raw(TEXT("old"), 0, V2) && F.Legacy(TEXT("old"), Legacy)
		&& F.Sql(TEXT("INSERT INTO provider_bindings(session_id,provider_id,transport,agent_config_id) VALUES('old','OldProvider','runtime_host','OldConfig');")))) return false;
	if (!TestTrue(TEXT("Reopen prepopulated file and install additive schema"), F.CloseChecked() && F.OpenWithRevision())) return false;
	FNeoStackStoredHistoryBaseline Baseline;
	TArray<uint8> RawV2, RawLegacy;
	TestTrue(TEXT("Schema install preserves exact legacy/v2 byte spelling and starts at revision zero"),
		F.Scalar(TEXT("SELECT CAST(message_json AS BLOB) FROM chat_messages_v2 WHERE session_id='old' AND message_index=0;"), RawV2)
		&& F.Scalar(TEXT("SELECT CAST(messages_json AS BLOB) FROM chat_messages WHERE session_id='old';"), RawLegacy)
		&& RawV2 == V2 && RawLegacy == Legacy && F.Baseline(TEXT("old"), Baseline)
		&& Baseline.MutationRevision == 0 && Baseline.bHasLegacyBlob && Baseline.bHasProviderBinding
		&& Baseline.ProviderId.Equals(TEXT("OldProvider"), ESearchCase::CaseSensitive));
	FNeoStackStoredRawMessagePage Page;
	TestTrue(TEXT("Legacy snapshot refusal does not migrate preserved bytes"),
		F.Store.ReadRawHistoryPage(Baseline, INDEX_NONE, 20, Page) == ENeoStackStoredSnapshotResult::Legacy && Page.Messages.IsEmpty());
	FNeoStackStoredMessagePage Browse;
	TestTrue(TEXT("Existing saved-history browsing remains usable"), F.Store.LoadMessagesBefore(TEXT("old"), INDEX_NONE, 20, Browse)
		&& Browse.Messages.Num() == 1 && Browse.Messages[0].Message.ContentBlocks.Num() == 3 && Browse.Messages[0].Message.ContentBlocks[0].Text.Len() == 23);
	TestTrue(TEXT("First mutation after zero baseline advances exactly once"),
		F.Sql(TEXT("UPDATE chat_sessions SET title='first post-install write' WHERE session_id='old';")));
	FNeoStackStoredHistoryBaseline After;
	TestTrue(TEXT("First mutation invalidates prior baseline without rewriting message sources"), F.Baseline(TEXT("old"), After)
		&& After.MutationRevision == 1 && F.Store.ValidateHistoryBaseline(Baseline) == ENeoStackStoredSnapshotResult::Changed
		&& F.Scalar(TEXT("SELECT CAST(message_json AS BLOB) FROM chat_messages_v2 WHERE session_id='old' AND message_index=0;"), RawV2)
		&& F.Scalar(TEXT("SELECT CAST(messages_json AS BLOB) FROM chat_messages WHERE session_id='old';"), RawLegacy)
		&& RawV2 == V2 && RawLegacy == Legacy);
	TestTrue(TEXT("Clean isolated preexisting fixture files"), F.CleanupChecked());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreBaselineCommitFailureTest, "NeoStack.NativeChat.StoreBaseline.CommitFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreBaselineCommitFailureTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	if (!TestTrue(TEXT("Open isolated commit-failure fixture"), F.OpenWithRevision() && F.Session(TEXT("commit")))) return false;
	const auto Raw = FChatStoreSnapshotFixture::Utf8(FChatStoreSnapshotFixture::SerializeSyntheticMessage(1, 29));
	if (!TestTrue(TEXT("Seed browsable exact source"), F.Raw(TEXT("commit"), 0, Raw))) return false;
	int32 Steps = 0;
	TArray<uint8> BeforeTriggers, AfterTriggers;
	FNeoStackStoredHistoryBaseline Before, After;
	if (!TestTrue(TEXT("Calibrate exact repair Step count without a brittle magic offset"), F.Baseline(TEXT("commit"), Before)
		&& F.RepairStepCount(Steps) && F.TriggerDefinitionBytes(BeforeTriggers) && !BeforeTriggers.IsEmpty())) return false;
	// Same partial schema, same source-key proof, same exact DROP/CREATE/verification
	// sequence: its last counted step is COMMIT. Injection is one-shot, so ROLLBACK runs.
	F.BusyAfter(Steps - 1);
	TestFalse(TEXT("Busy at COMMIT refuses readiness after successful DDL and verification"), F.Schema());
	TestTrue(TEXT("Rollback restores exact previous trigger definitions"), F.TriggerDefinitionBytes(AfterTriggers)
		&& BeforeTriggers == AfterTriggers && F.Store.IsAvailable()
		&& F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Unavailable);
	FNeoStackStoredMessagePage Browse;
	TestTrue(TEXT("Browsing and normal writers survive the failed commit"), F.Store.LoadMessagesBefore(TEXT("commit"), INDEX_NONE, 5, Browse)
		&& Browse.Messages.Num() == 1 && F.Session(TEXT("commit")) && F.Raw(TEXT("commit"), 0, Raw));
	TestTrue(TEXT("Reinstall succeeds and restored triggers tracked intervening writes"), F.Schema() && F.Baseline(TEXT("commit"), After)
		&& After.MutationRevision == Before.MutationRevision + 2
		&& F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);
	TestTrue(TEXT("Clean isolated commit-failure files"), F.CleanupChecked());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreLazyActivationTest, "NeoStack.NativeChat.StoreBaseline.LazyActivation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreLazyActivationTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	if (!TestTrue(TEXT("Ordinary open does not activate snapshots"), F.Open() && !F.IsReady() && !F.ActivationAttempted())) return false;
	const auto Raw = FChatStoreSnapshotFixture::Utf8(FChatStoreSnapshotFixture::SerializeSyntheticMessage(1, 31));
	const auto Legacy = FChatStoreSnapshotFixture::Utf8(TEXT("[]"));
	if (!TestTrue(TEXT("Existing four-table writes remain usable before activation"), F.Session(TEXT("lazy")) && F.Session(TEXT("legacy"))
		&& F.Raw(TEXT("lazy"), 0, Raw) && F.Legacy(TEXT("legacy"), Legacy)
		&& F.Sql(TEXT("INSERT INTO provider_bindings(session_id,provider_id,transport,agent_config_id) VALUES('lazy','ExactProvider','runtime_host','ExactConfig');")))) return false;
	int64 Objects = -1, SchemaBefore = -1, SchemaAfter = -1;
	const TCHAR* CountObjects = TEXT("SELECT count(*) FROM sqlite_master WHERE name='chat_session_mutations' OR name GLOB 'ns_revision_v1_*';");
	FNeoStackStoredMessagePage Browse;
	TestTrue(TEXT("Ordinary writes and read-only browsing create no revision objects"), F.Scalar(CountObjects, Objects) && Objects == 0
		&& F.Store.LoadMessagesBefore(TEXT("lazy"), INDEX_NONE, 5, Browse) && Browse.Messages.Num() == 1
		&& F.Scalar(TEXT("PRAGMA schema_version;"), SchemaBefore));
	FNeoStackStoredHistoryBaseline Forged, Output;
	Forged.SessionId = TEXT("lazy"); Forged.StoreGeneration = F.Generation();
	FNeoStackStoredRawMessagePage Page;
	F.BusyAfter(100);
	TestTrue(TEXT("Validate and raw read never enable an inactive current handle"),
		F.Store.ValidateHistoryBaseline(Forged) == ENeoStackStoredSnapshotResult::Unavailable
		&& F.Store.ReadRawHistoryPage(Forged, INDEX_NONE, 1, Page) == ENeoStackStoredSnapshotResult::Unavailable
		&& Page.Messages.IsEmpty() && F.RemainingSteps() == 100 && !F.ActivationAttempted());
	TestTrue(TEXT("Invalid captures have no activation side effect"),
		F.Store.CaptureHistoryBaseline(TEXT(""), Output) == ENeoStackStoredSnapshotResult::InvalidData
		&& F.Store.CaptureHistoryBaseline(FString::ChrN(1025, 'x'), Output) == ENeoStackStoredSnapshotResult::InvalidData
		&& Output.SessionId.IsEmpty() && F.RemainingSteps() == 100 && !F.ActivationAttempted());
	F.BusyAfter(INDEX_NONE);
	FNeoStackStoredHistoryBaseline Before, After;
	if (!TestTrue(TEXT("First valid capture enables fully verified tracking over existing data"), F.Baseline(TEXT("lazy"), Before)
		&& F.IsReady() && F.ActivationAttempted() && Before.MutationRevision == 0 && Before.State == ENeoStackStoredBaselineState::Present
		&& Before.bHasProviderBinding && Before.ProviderId == TEXT("ExactProvider")
		&& F.Scalar(CountObjects, Objects) && Objects == 13)) return false;
	TestTrue(TEXT("Activation preserves exact source bytes"), F.Store.ReadRawHistoryPage(Before, INDEX_NONE, 1, Page) == ENeoStackStoredSnapshotResult::Ready
		&& Page.Messages.Num() == 1 && Page.Messages[0].JsonUtf8 == Raw);
	TestTrue(TEXT("Initial installation changes schema exactly at activation"), F.Scalar(TEXT("PRAGMA schema_version;"), SchemaAfter) && SchemaAfter > SchemaBefore);
	SchemaBefore = SchemaAfter;
	TestTrue(TEXT("Repeated capture performs no schema change"), F.Baseline(TEXT("lazy"), After)
		&& F.Scalar(TEXT("PRAGMA schema_version;"), SchemaAfter) && SchemaAfter == SchemaBefore);
	TestTrue(TEXT("First normal post-activation write revises the same session"), F.Raw(TEXT("lazy"), 0, Raw)
		&& F.Baseline(TEXT("lazy"), After) && After.MutationRevision == 1
		&& F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);
	Before = After;
	TArray<uint8> TriggerBytes, ReopenedTriggerBytes;
	if (!TestTrue(TEXT("Close tracked fixture while retaining persistent triggers"), F.TriggerDefinitionBytes(TriggerBytes)
		&& F.CloseChecked() && F.Open() && !F.IsReady() && !F.ActivationAttempted())) return false;
	TestTrue(TEXT("Ordinary reopen neither removes nor rewrites existing tracking"), F.TriggerDefinitionBytes(ReopenedTriggerBytes)
		&& ReopenedTriggerBytes == TriggerBytes && F.Scalar(TEXT("PRAGMA schema_version;"), SchemaAfter) && SchemaAfter == SchemaBefore);
	int64 Revision = -1;
	TestTrue(TEXT("Already installed triggers still revise ordinary writes before recapture"), F.Session(TEXT("lazy"))
		&& F.Scalar(TEXT("SELECT revision FROM chat_session_mutations WHERE session_id='lazy';"), Revision) && Revision == 2 && !F.IsReady());
	TestTrue(TEXT("Old-handle token cannot reactivate tracking"), F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed
		&& !F.ActivationAttempted());
	TestTrue(TEXT("First recapture validates exact schema without DROP/CREATE or revision reset"), F.Baseline(TEXT("lazy"), After)
		&& After.MutationRevision == Revision && After.StoreGeneration != Before.StoreGeneration
		&& F.Scalar(TEXT("PRAGMA schema_version;"), SchemaAfter) && SchemaAfter == SchemaBefore
		&& F.TriggerDefinitionBytes(ReopenedTriggerBytes) && ReopenedTriggerBytes == TriggerBytes);
	TestTrue(TEXT("Clean isolated lazy fixture files"), F.CleanupChecked());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreActivationFailureTest, "NeoStack.NativeChat.StoreBaseline.ActivationFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreActivationFailureTest::RunTest(const FString&)
{
	const TCHAR* CountObjects = TEXT("SELECT count(*) FROM sqlite_master WHERE name='chat_session_mutations' OR name GLOB 'ns_revision_v1_*';");
	{
		FChatStoreSnapshotFixture F;
		if (!TestTrue(TEXT("Open unsupported capability fixture without tracking"), F.Open())) return false;
		F.ForceUnsupported(true);
		FNeoStackStoredHistoryBaseline Output;
		TestTrue(TEXT("Unsupported capability cannot install tracking"), F.Store.CaptureHistoryBaseline(TEXT("unsupported"), Output)
			== ENeoStackStoredSnapshotResult::Unavailable && Output.SessionId.IsEmpty() && !F.IsReady());
		F.ForceUnsupported(false); F.BusyAfter(100);
		int64 Count = -1;
		TestTrue(TEXT("Failed activation is latched for this handle without repeat SQL"), F.Store.CaptureHistoryBaseline(TEXT("unsupported"), Output)
			== ENeoStackStoredSnapshotResult::Unavailable && F.RemainingSteps() == 100
			&& F.Scalar(CountObjects, Count) && Count == 0 && F.Session(TEXT("ordinary-after-refusal")));
		F.BusyAfter(INDEX_NONE);
		TestTrue(TEXT("Explicit reopen permits a fresh supported activation"), F.CloseChecked() && F.Open()
			&& F.Baseline(TEXT("ordinary-after-refusal"), Output) && Output.MutationRevision == 0);
	}
	int32 InstallSteps = 0;
	{
		FChatStoreSnapshotFixture Calibration;
		if (!TestTrue(TEXT("Calibrate fresh installation through the actual schema helper"), Calibration.Open()
			&& Calibration.SchemaStepCount(InstallSteps))) return false;
	}
	for (const bool bCommitBusy : { false, true })
	{
		FChatStoreSnapshotFixture F;
		if (!TestTrue(TEXT("Open fresh explicit activation-failure file"), F.Open() && F.Session(TEXT("busy")) && F.PrimeCapabilities())) return false;
		// Capability reads are cached. The remaining activation path is the same
		// schema helper calibrated above: Step0 is BEGIN; last Step is COMMIT.
		F.BusyAfter(bCommitBusy ? InstallSteps - 1 : 0);
		FNeoStackStoredHistoryBaseline Output;
		Output.SessionId = TEXT("must-clear");
		TestTrue(bCommitBusy ? TEXT("Busy at activation COMMIT refuses the token and rolls back all DDL") : TEXT("Busy at activation BEGIN refuses without installing"),
			F.Store.CaptureHistoryBaseline(TEXT("busy"), Output) == ENeoStackStoredSnapshotResult::Unavailable
			&& Output.SessionId.IsEmpty() && !F.IsReady() && F.ActivationAttempted());
		int64 Count = -1;
		TestTrue(TEXT("Failed activation leaves old schema and ordinary writer usable"), F.Scalar(CountObjects, Count) && Count == 0
			&& F.Store.IsAvailable() && F.Session(TEXT("busy")));
		F.BusyAfter(100);
		TestTrue(TEXT("Repeated failed captures never retry schema work on this handle"), F.Store.CaptureHistoryBaseline(TEXT("busy"), Output)
			== ENeoStackStoredSnapshotResult::Unavailable && F.RemainingSteps() == 100 && Output.SessionId.IsEmpty());
		F.BusyAfter(INDEX_NONE);
		TestTrue(TEXT("Explicit reopen safely retries activation from unchanged old history"), F.CloseChecked() && F.Open()
			&& F.Baseline(TEXT("busy"), Output) && Output.MutationRevision == 0);
	}
	{
		FChatStoreSnapshotFixture F;
		if (!TestTrue(TEXT("Open rollback failure fixture"), F.Open() && F.PrimeCapabilities()
			&& F.Sql(TEXT("CREATE UNIQUE INDEX fixture_unsupported_key ON provider_bindings(provider_id);")))) return false;
		const FGuid BeforeGeneration = F.Generation();
		F.ForceRollbackFailure(true);
		FNeoStackStoredHistoryBaseline Output;
		TestTrue(TEXT("Unknown transaction invalidates and safely discards its handle"), F.Store.CaptureHistoryBaseline(TEXT("rollback"), Output)
			== ENeoStackStoredSnapshotResult::Unavailable && Output.SessionId.IsEmpty() && !F.HasOpenHandle()
			&& F.Generation() != BeforeGeneration && !F.Store.IsAvailable());
		F.ForceRollbackFailure(false);
		F.Store.Shutdown(); // Explicit fixture restart resets the normal open backoff.
		TestTrue(TEXT("A later explicit restart recovers without retaining the failed transaction"), F.Open()
			&& F.Sql(TEXT("DROP INDEX fixture_unsupported_key;")) && F.Baseline(TEXT("rollback"), Output));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreActivationShutdownTest, "NeoStack.NativeChat.StoreBaseline.ActivationShutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatStoreActivationShutdownTest::RunTest(const FString&)
{
	FChatStoreSnapshotFixture F;
	FNeoStackStoredHistoryBaseline Before, After;
	if (!TestTrue(TEXT("Open tracked fixture before close-refusal lifecycle"), F.OpenWithRevision() && F.Session(TEXT("shutdown"))
		&& F.Baseline(TEXT("shutdown"), Before) && F.IsReady() && F.ActivationAttempted())) return false;
	int64 SchemaBefore = -1, SchemaAfter = -1;
	TArray<uint8> TriggersBefore, TriggersAfter;
	if (!TestTrue(TEXT("Capture exact installed schema"), F.Scalar(TEXT("PRAGMA schema_version;"), SchemaBefore)
		&& F.TriggerDefinitionBytes(TriggersBefore))) return false;
	AddExpectedError(TEXT("ChatStore: database refused to close during shutdown"), EAutomationExpectedErrorFlags::Contains, 1);
	if (!TestTrue(TEXT("Shutdown safely releases the blocked handle and fixture reclaims it after finalization"),
		F.ShutdownWithHeldStatementAndReclaim())) return false;
	TestTrue(TEXT("Closed generation cannot be validated"), F.Store.ValidateHistoryBaseline(Before) == ENeoStackStoredSnapshotResult::Changed);
	if (!TestTrue(TEXT("Every successful new handle starts unready even after released-handle shutdown"), F.Open()
		&& !F.IsReady() && !F.ActivationAttempted() && F.Generation() != Before.StoreGeneration)) return false;
	TestTrue(TEXT("New ordinary handle retains prior tracking without modifying schema"), F.Session(TEXT("shutdown"))
		&& F.Scalar(TEXT("PRAGMA schema_version;"), SchemaAfter) && SchemaAfter == SchemaBefore
		&& F.TriggerDefinitionBytes(TriggersAfter) && TriggersAfter == TriggersBefore && !F.IsReady());
	TestTrue(TEXT("First public capture verifies the new handle and preserves intervening revision"), F.Baseline(TEXT("shutdown"), After)
		&& F.IsReady() && After.MutationRevision == Before.MutationRevision + 1
		&& F.Scalar(TEXT("PRAGMA schema_version;"), SchemaAfter) && SchemaAfter == SchemaBefore);
	TestTrue(TEXT("Clean exact shutdown fixture after reclaimed handle"), F.CleanupChecked());
	return true;
}

namespace
{
constexpr int32 TriggerCostCorpusRows = 10000;
const FString TriggerCostSession(TEXT("benchmark"));
const FString TriggerCostTimestamp(TEXT("2026-01-02T03:04:05.123Z"));

// Length-framed UTF8 bytes and indices, independent of native word endianness.
void HashInteger(FSHA1& Hash, uint64 Value)
{
	uint8 Bytes[8];
	for (int32 Index = 0; Index < 8; ++Index) Bytes[Index] = static_cast<uint8>(Value >> (8 * Index));
	Hash.Update(Bytes, UE_ARRAY_COUNT(Bytes));
}

void HashRow(FSHA1& Hash, int32 Index, const TArray<uint8>& Bytes)
{
	HashInteger(Hash, Index); HashInteger(Hash, Bytes.Num());
	if (!Bytes.IsEmpty()) Hash.Update(Bytes.GetData(), Bytes.Num());
}

FString FinishHash(FSHA1& Hash)
{
	Hash.Final(); FSHAHash Digest; Hash.GetHash(Digest.Hash); return Digest.ToString();
}

struct FTriggerCostCorpus
{
	TArray<FString> Rows, Stream;
	TArray<TArray<uint8>> RowBytes, StreamBytes;
	FString Digest;
	uint64 TotalBytes = 0;
	bool Prepare()
	{
		FSHA1 Hash;
		Rows.Reserve(TriggerCostCorpusRows); RowBytes.Reserve(TriggerCostCorpusRows);
		for (int32 Index = 0; Index < TriggerCostCorpusRows; ++Index)
		{
			FString Json = FChatStoreSnapshotFixture::SerializeSyntheticMessage(Index, 128 + (Index % 8) * 64);
			if (Json.IsEmpty()) return false;
			auto Bytes = FChatStoreSnapshotFixture::Utf8(Json);
			HashRow(Hash, Index, Bytes); TotalBytes += Bytes.Num();
			Rows.Add(MoveTemp(Json)); RowBytes.Add(MoveTemp(Bytes));
		}
		HashInteger(Hash, 32); // Explicit second section, same assistant birth grows.
		for (int32 Index = 0; Index < 32; ++Index)
		{
			FString Json = FChatStoreSnapshotFixture::SerializeSyntheticMessage(1, 128 + Index * 64);
			if (Json.IsEmpty()) return false;
			auto Bytes = FChatStoreSnapshotFixture::Utf8(Json);
			HashRow(Hash, Index, Bytes); TotalBytes += Bytes.Num();
			Stream.Add(MoveTemp(Json)); StreamBytes.Add(MoveTemp(Bytes));
		}
		Digest = FinishHash(Hash); return TotalBytes < 32 * 1024 * 1024;
	}
};

struct FTriggerCostCase
{
	const TCHAR* Name;
	int32 Rows, Samples;
	bool bMetadataPair, bRewrite;
};

// Public SQLite wrapper only. Report actual effective modes; there is no public
// wrapper API for the selected VFS name, so no C ABI/version guess is introduced.
bool ReadTriggerCostModes(FChatStoreSnapshotFixture& Fixture, FString& Out)
{
	Out.Reset();
	const TCHAR* Queries[] = { TEXT("SELECT sqlite_version();"), TEXT("PRAGMA journal_mode;"), TEXT("PRAGMA synchronous;"),
		TEXT("PRAGMA foreign_keys;"), TEXT("PRAGMA recursive_triggers;"), TEXT("PRAGMA encoding;"), TEXT("PRAGMA page_size;"),
		TEXT("PRAGMA cache_size;"), TEXT("PRAGMA temp_store;") };
	const TCHAR* Names[] = { TEXT("sqlite"), TEXT("journal"), TEXT("synchronous"), TEXT("foreign_keys"), TEXT("recursive_triggers"),
		TEXT("encoding"), TEXT("page_size"), TEXT("cache_size"), TEXT("temp_store") };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Queries); ++Index)
	{
		FString Value;
		if (!Fixture.Scalar(Queries[Index], Value) || Value.Len() > 256) return false;
		Out += FString::Printf(TEXT("%s=%s;"), Names[Index], *Value);
	}
	auto Query = Fixture.Db().PrepareStatement(TEXT("PRAGMA compile_options;"));
	if (!Query.IsValid()) return false;
	ON_SCOPE_EXIT { Query.Reset(); };
	TArray<FString> Options;
	for (;;)
	{
		const auto Step = Query.Step();
		if (Step == ESQLitePreparedStatementStepResult::Done) break;
		FString Value;
		if (Step != ESQLitePreparedStatementStepResult::Row || Options.Num() >= 256
			|| !Query.GetColumnValueByIndex(0, Value) || Value.Len() > 256) return false;
		Options.Add(MoveTemp(Value));
	}
	Options.Sort(); Out += TEXT("compile=") + FString::Join(Options, TEXT(","));
	return true;
}

bool VerifyTriggerCostRows(FChatStoreSnapshotFixture& Fixture, const FTriggerCostCorpus& Corpus,
	const FTriggerCostCase& Case, int32 StreamIndex, FString& OutHash, uint64& OutBytes)
{
	OutHash.Reset(); OutBytes = 0;
	auto Query = Fixture.Db().PrepareStatement(TEXT("SELECT message_index,CAST(message_json AS BLOB),updated_at "
		"FROM chat_messages_v2 WHERE session_id='benchmark' ORDER BY message_index;"));
	if (!Query.IsValid()) return false;
	ON_SCOPE_EXIT { Query.Reset(); };
	FSHA1 Hash; int32 Count = 0;
	for (;;)
	{
		const auto Step = Query.Step();
		if (Step == ESQLitePreparedStatementStepResult::Done) break;
		int64 Index = -1; TArray<uint8> Bytes; FString Timestamp;
		if (Step != ESQLitePreparedStatementStepResult::Row || Count >= Case.Rows
			|| !Query.GetColumnValueByIndex(0, Index) || Index != Count || !Query.GetColumnValueByIndex(1, Bytes)
			|| !Query.GetColumnValueByIndex(2, Timestamp) || !Timestamp.Equals(TriggerCostTimestamp, ESearchCase::CaseSensitive)) return false;
		const auto& Expected = Case.bRewrite ? Corpus.RowBytes[Count] : Corpus.StreamBytes[StreamIndex];
		if (Bytes != Expected) return false;
		HashRow(Hash, Count, Bytes); OutBytes += Bytes.Num(); ++Count;
	}
	if (Count != Case.Rows) return false;
	OutHash = FinishHash(Hash); return true;
}

struct FTriggerCostSamples
{
	TArray<double> A, B;
};

bool FixtureDiskBytes(const FString& Path, int64& Out)
{
	Out = 0;
	for (const TCHAR* Suffix : {TEXT(""), TEXT("-journal"), TEXT("-wal"), TEXT("-shm")})
	{
		const FString File = Path + Suffix;
		if (IFileManager::Get().FileExists(*File))
		{
			const int64 Size = IFileManager::Get().FileSize(*File);
			if (Size < 0) return false;
			Out += Size;
		}
	}
	return Out > 0;
}

bool RunTriggerCostFile(FAutomationTestBase& Test, const FTriggerCostCorpus& Corpus, const FTriggerCostCase& Case,
	bool bRevision, int32 Order, FString& ExpectedModes, FString& ExpectedFinalHash, FTriggerCostSamples& Samples)
{
	FChatStoreSnapshotFixture Fixture;
	if (!(bRevision ? Fixture.OpenWithRevision() : Fixture.Open())) return false;
	int64 TriggerCount = -1, LedgerCount = -1;
	if (!Fixture.Scalar(TEXT("SELECT count(*) FROM sqlite_master WHERE type='trigger' AND name GLOB 'ns_revision_v1_*';"), TriggerCount)
		|| !Fixture.Scalar(TEXT("SELECT count(*) FROM sqlite_master WHERE type='table' AND name='chat_session_mutations';"), LedgerCount)
		|| TriggerCount != (bRevision ? 12 : 0) || LedgerCount != (bRevision ? 1 : 0)) return false;
	FString Modes;
	if (!ReadTriggerCostModes(Fixture, Modes)) return false;
	if (ExpectedModes.IsEmpty())
	{
		ExpectedModes = Modes; Test.AddInfo(TEXT("StoreTriggerCost effective ") + Modes);
	}
	else if (!ExpectedModes.Equals(Modes, ESearchCase::CaseSensitive)) return false;
	int64 Sync = -1, ForeignKeys = -1;
	if (!Fixture.Scalar(TEXT("PRAGMA synchronous;"), Sync) || Sync != 1
		|| !Fixture.Scalar(TEXT("PRAGMA foreign_keys;"), ForeignKeys) || ForeignKeys != 1) return false;
	int64 RevisionBefore = 0, RevisionAfter = 0, SizeBefore = 0;
	FString BeforeHash, FinalHash; uint64 FinalBytes = 0;
	{
		// Same pre-serialized production-codec corpus, SQL and retained statements
		// for A/B. Statement preparation is excluded; binding/Step/DONE/Reset and
		// implicit or explicit commit completion are included. No Execute shortcut.
		auto Row = Fixture.Db().PrepareStatement(TEXT("INSERT INTO chat_messages_v2 (session_id, message_index, message_json, updated_at) VALUES (?1, ?2, ?3, ?4) "
			"ON CONFLICT(session_id, message_index) DO UPDATE SET message_json=excluded.message_json, updated_at=excluded.updated_at;"));
		auto Metadata = Fixture.Db().PrepareStatement(TEXT("INSERT INTO chat_sessions "
			"(session_id,agent_name,agent_session_id,title,created_at,last_modified_at,message_count,model_id,has_custom_title,is_deleted) "
			"VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,0) ON CONFLICT(session_id) DO UPDATE SET "
			"agent_name=excluded.agent_name,agent_session_id=excluded.agent_session_id,"
			"title=CASE WHEN chat_sessions.has_custom_title=1 THEN chat_sessions.title ELSE excluded.title END,"
			"created_at=excluded.created_at,last_modified_at=excluded.last_modified_at,message_count=excluded.message_count,model_id=excluded.model_id,"
			"has_custom_title=CASE WHEN chat_sessions.has_custom_title=1 THEN 1 ELSE excluded.has_custom_title END,is_deleted=0;"));
		auto DeleteRows = Fixture.Db().PrepareStatement(TEXT("DELETE FROM chat_messages_v2 WHERE session_id=?1;"));
		auto DeleteLegacy = Fixture.Db().PrepareStatement(TEXT("DELETE FROM chat_messages WHERE session_id=?1;"));
		auto Begin = Fixture.Db().PrepareStatement(TEXT("BEGIN;"));
		auto Commit = Fixture.Db().PrepareStatement(TEXT("COMMIT;"));
		auto Rollback = Fixture.Db().PrepareStatement(TEXT("ROLLBACK;"));
		if (!Row.IsValid() || !Metadata.IsValid() || !DeleteRows.IsValid() || !DeleteLegacy.IsValid()
			|| !Begin.IsValid() || !Commit.IsValid() || !Rollback.IsValid()) return false;
		if (!Row.SetBindingValueByIndex(1, TriggerCostSession) || !Row.SetBindingValueByIndex(4, TriggerCostTimestamp)
			|| !Metadata.SetBindingValueByIndex(1, TriggerCostSession) || !Metadata.SetBindingValueByIndex(2, FString(TEXT("SyntheticAgent")))
			|| !Metadata.SetBindingValueByIndex(3, FString(TEXT("SyntheticProvider"))) || !Metadata.SetBindingValueByIndex(4, FString(TEXT("Synthetic benchmark")))
			|| !Metadata.SetBindingValueByIndex(5, TriggerCostTimestamp) || !Metadata.SetBindingValueByIndex(6, TriggerCostTimestamp)
			|| !Metadata.SetBindingValueByIndex(7, Case.Rows) || !Metadata.SetBindingValueByIndex(8, FString(TEXT("SyntheticModel")))
			|| !Metadata.SetBindingValueByIndex(9, int32(0)) || !DeleteRows.SetBindingValueByIndex(1, TriggerCostSession)
			|| !DeleteLegacy.SetBindingValueByIndex(1, TriggerCostSession) || !FChatStoreSnapshotFixture::Done(Metadata)) return false;
		const auto Write = [&](int32 SampleIndex, double& Milliseconds)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_StoreTriggerCostSample);
			const double Start = FPlatformTime::Seconds();
			bool Transaction = false, Ok = true;
			if (Case.bRewrite)
			{
				Ok = FChatStoreSnapshotFixture::Done(Begin); Transaction = Ok;
				if (Ok) Ok = FChatStoreSnapshotFixture::Done(DeleteRows) && FChatStoreSnapshotFixture::Done(DeleteLegacy);
			}
			if (Ok && Case.bMetadataPair) Ok = FChatStoreSnapshotFixture::Done(Metadata);
			for (int32 Index = 0; Ok && Index < Case.Rows; ++Index)
			{
				const FString& Json = Case.bRewrite ? Corpus.Rows[Index] : Corpus.Stream[SampleIndex];
				Ok = Row.SetBindingValueByIndex(2, Index) && Row.SetBindingValueByIndex(3, Json);
				if (Ok) Ok = FChatStoreSnapshotFixture::Done(Row);
				else Row.Reset();
			}
			if (Ok && Transaction) { Ok = FChatStoreSnapshotFixture::Done(Commit); if (Ok) Transaction = false; }
			if (Transaction)
			{
				const bool RolledBack = FChatStoreSnapshotFixture::Done(Rollback);
				if (!RolledBack) Test.AddError(TEXT("StoreTriggerCost rollback did not complete; sample discarded."));
			}
			Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
			return Ok;
		};
		double WarmupMs = 0;
		if (!Write(0, WarmupMs) || !VerifyTriggerCostRows(Fixture, Corpus, Case, 0, BeforeHash, FinalBytes)) return false;
		if (!FixtureDiskBytes(Fixture.Path, SizeBefore)) return false;
		if (bRevision && !Fixture.Scalar(TEXT("SELECT revision FROM chat_session_mutations WHERE session_id='benchmark';"), RevisionBefore)) return false;
		for (int32 Sample = 1; Sample <= Case.Samples; ++Sample)
		{
			double Milliseconds = 0;
			if (!Write(Sample, Milliseconds)) return false;
			(bRevision ? Samples.B : Samples.A).Add(Milliseconds);
			Test.AddInfo(FString::Printf(TEXT("StoreTriggerCost sample case=%s variant=%s order=%d sample=%d ms=%.6f"),
				Case.Name, bRevision ? TEXT("B") : TEXT("A"), Order, Sample, Milliseconds));
		}
	}
	if (!VerifyTriggerCostRows(Fixture, Corpus, Case, Case.Samples, FinalHash, FinalBytes)) return false;
	if (ExpectedFinalHash.IsEmpty()) ExpectedFinalHash = FinalHash;
	else if (!ExpectedFinalHash.Equals(FinalHash, ESearchCase::CaseSensitive)) return false;
	const int64 MutationsPerSample = Case.bRewrite ? 2LL * Case.Rows : Case.bMetadataPair ? 2 : 1;
	if (bRevision && (!Fixture.Scalar(TEXT("SELECT revision FROM chat_session_mutations WHERE session_id='benchmark';"), RevisionAfter)
		|| RevisionAfter - RevisionBefore != MutationsPerSample * Case.Samples)) return false;
	int64 SizeAfter = 0;
	if (!FixtureDiskBytes(Fixture.Path, SizeAfter)) return false;
	Test.AddInfo(FString::Printf(TEXT("StoreTriggerCost file case=%s variant=%s order=%d rows=%d bytes=%llu samples=%d warmups=1 "
		"sourceMutationRowsPerSample=%lld sqlStatementsPerSample=%d commitsPerSample=%d revisionBefore=%lld revisionAfter=%lld "
		"fixtureBytesBefore=%lld fixtureBytesAfter=%lld initialSha1=%s finalSha1=%s path=%s"), Case.Name, bRevision ? TEXT("B") : TEXT("A"),
		Order, Case.Rows, static_cast<unsigned long long>(FinalBytes), Case.Samples, static_cast<long long>(MutationsPerSample),
		Case.bRewrite ? Case.Rows + 4 : Case.bMetadataPair ? 2 : 1, Case.bMetadataPair ? 2 : 1,
		static_cast<long long>(RevisionBefore), static_cast<long long>(RevisionAfter), static_cast<long long>(SizeBefore),
		static_cast<long long>(SizeAfter), *BeforeHash, *FinalHash, *Fixture.Path));
	if (!Fixture.CloseChecked() || !(bRevision ? Fixture.OpenWithRevision() : Fixture.Open())) return false;
	FString ReopenedHash; uint64 ReopenedBytes = 0;
	if (!VerifyTriggerCostRows(Fixture, Corpus, Case, Case.Samples, ReopenedHash, ReopenedBytes)
		|| !ReopenedHash.Equals(FinalHash, ESearchCase::CaseSensitive) || ReopenedBytes != FinalBytes) return false;
	if (bRevision)
	{
		int64 ReopenedRevision = 0;
		if (!Fixture.Scalar(TEXT("SELECT revision FROM chat_session_mutations WHERE session_id='benchmark';"), ReopenedRevision)
			|| ReopenedRevision != RevisionAfter) return false;
	}
	return Fixture.CleanupChecked();
}

void ReportTriggerCostDistribution(FAutomationTestBase& Test, const TCHAR* Case, const TCHAR* Variant, TArray<double> Values)
{
	if (Values.IsEmpty()) return;
	Values.Sort(); double Total = 0;
	for (double Value : Values) Total += Value;
	const auto Percentile = [&](double Fraction) { return Values[FMath::Clamp(FMath::CeilToInt(Values.Num() * Fraction) - 1, 0, Values.Num() - 1)]; };
	Test.AddInfo(FString::Printf(TEXT("StoreTriggerCost summary case=%s variant=%s samples=%d p50ms=%.6f p95ms=%.6f maxMs=%.6f totalMs=%.6f"),
		Case, Variant, Values.Num(), Percentile(0.50), Percentile(0.95), Values.Last(), Total));
}

void ReportTriggerCostArtifact(FAutomationTestBase& Test, const TCHAR* Name, const FString& Path)
{
	if (!Path.IsEmpty() && IFileManager::Get().FileExists(*Path))
	{
		const auto Hash = FMD5Hash::HashFile(*Path);
		if (Hash.IsValid())
		{
			Test.AddInfo(FString::Printf(TEXT("StoreTriggerCost artifact name=%s md5=%s path=%s"), Name, *LexToString(Hash), *Path));
			return;
		}
	}
	Test.AddInfo(FString::Printf(TEXT("StoreTriggerCost artifact name=%s unavailable path=%s"), Name, *Path));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatStoreTriggerCostBenchmark, "NeoStack.NativeDiagnostics.StoreTriggerCost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)
bool FChatStoreTriggerCostBenchmark::RunTest(const FString&)
{
	// Explicit perf selector; run in a commandlet, not an interactive editor.
	if (!FApp::IsUnattended() || !FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
	{
		AddError(TEXT("StoreTriggerCost requires the isolated -unattended -nullrhi host; no foreground benchmark performed."));
		return false;
	}
	FTriggerCostCorpus Corpus;
	if (!TestTrue(TEXT("Prepare fixed synthetic production-codec corpus before timing"), Corpus.Prepare())) return false;
	AddInfo(FString::Printf(TEXT("StoreTriggerCost engine=%s corpusSha1=%s corpusRows=%d streamVariants=32 corpusBytes=%llu "
		"order=ABBA defaults=NORMAL requested-WAL actual-modes-below"), *FEngineVersion::Current().ToString(), *Corpus.Digest,
		Corpus.Rows.Num(), static_cast<unsigned long long>(Corpus.TotalBytes)));
	AddInfo(TEXT("StoreTriggerCost VFS name unavailable via public FSQLiteDatabase; verify the recorded SQLiteCore source/hash. "
		"UE5.8 source uses default unreal-fs; effective journal output is authoritative. No direct sqlite C API used."));
	ReportTriggerCostArtifact(*this, TEXT("NeoStackAI"), FModuleManager::Get().GetModuleFilename(TEXT("NeoStackAI")));
	ReportTriggerCostArtifact(*this, TEXT("SQLiteCore"), FModuleManager::Get().GetModuleFilename(TEXT("SQLiteCore")));
	const FString ChatSource = FPaths::GetPath(FPaths::GetPath(FPaths::ConvertRelativePathToFull(FString(__FILE__))));
	ReportTriggerCostArtifact(*this, TEXT("ChatStore.cpp"), ChatSource / TEXT("ChatStore.cpp"));
	ReportTriggerCostArtifact(*this, TEXT("ChatStoreSnapshot.cpp"), ChatSource / TEXT("ChatStoreSnapshot.cpp"));
	ReportTriggerCostArtifact(*this, TEXT("ChatStoreSnapshotTests.cpp"), FPaths::ConvertRelativePathToFull(FString(__FILE__)));
	ReportTriggerCostArtifact(*this, TEXT("SQLiteEmbeddedPlatform.cpp"), FPaths::EnginePluginsDir()
		/ TEXT("Runtime/Database/SQLiteCore/Source/SQLiteCore/Private/SQLiteEmbeddedPlatform.cpp"));
	const FTriggerCostCase Cases[] = {
		{TEXT("stream-upsert"), 1, 12, false, false}, {TEXT("metadata-plus-upsert"), 1, 12, true, false},
		{TEXT("rewrite-200"), 200, 6, false, true}, {TEXT("rewrite-10000"), TriggerCostCorpusRows, 3, false, true}
	};
	FString ExpectedModes;
	for (const auto& Case : Cases)
	{
		FTriggerCostSamples Samples; FString FinalHash;
		for (int32 Order = 0; Order < 4; ++Order)
		{
			const bool Candidate = Order == 1 || Order == 2;
			if (!TestTrue(FString::Printf(TEXT("Complete isolated %s %s run %d with exact bytes, revision, reopen, cleanup"),
				Case.Name, Candidate ? TEXT("B") : TEXT("A"), Order),
				RunTriggerCostFile(*this, Corpus, Case, Candidate, Order, ExpectedModes, FinalHash, Samples))) return false;
		}
		ReportTriggerCostDistribution(*this, Case.Name, TEXT("A"), MoveTemp(Samples.A));
		ReportTriggerCostDistribution(*this, Case.Name, TEXT("B"), MoveTemp(Samples.B));
	}
	AddInfo(TEXT("StoreTriggerCost validates workload equality and reports cost only; no latency threshold, UI responsiveness, "
		"worker/GT lock-wait, GPU, full pipeline, or cross-engine performance assertion is made."));
	return true;
}
#endif
