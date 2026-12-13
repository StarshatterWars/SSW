// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Chat/ChatStore.h"
#include "Chat/ChatHistoryWriter.h"
#include "Async/Async.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"
#include "SQLiteDatabase.h"
#include "SQLitePreparedStatement.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatHistoryStoreSinkTest, "NeoStack.NativeChat.HistoryWriter.StoreSink",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatHistoryStoreSinkTest::RunTest(const FString&)
{
 FNeoStackChatStore Store;
 Store.Database = MakeUnique<FSQLiteDatabase>();
 if (!TestTrue(TEXT("Open isolated in-memory store"), Store.Database->Open(TEXT(":memory:")))) return false;
 Store.bInitialized = true;
 if (!TestTrue(TEXT("Create isolated schema"), Store.CreateSchema())) { Store.Shutdown(); return false; }
 auto Capture = [&Store](FNeoStackHistoryWrite& Write)
 { return Async(EAsyncExecution::ThreadPool, [&Store, &Write] { return Store.CaptureProducerWriteToken(Write.SessionId, Write.StoreGeneration, Write.SessionEpoch); }).Get(); };
 auto CaptureReloaded = [&Store](FNeoStackHistoryWrite& Write)
 { return Async(EAsyncExecution::ThreadPool, [&Store, &Write]
  {
   FNeoStackStoredHistoryBaseline Baseline;
   return Store.CaptureHistoryBaseline(Write.SessionId, Baseline) == ENeoStackStoredSnapshotResult::Ready
    && Store.CaptureProducerWriteToken(Write.SessionId, Write.StoreGeneration, Write.SessionEpoch, &Baseline);
  }).Get(); };
 auto Commit = [&Store](const FNeoStackHistoryWrite& Write, FString& Error)
 { return Async(EAsyncExecution::ThreadPool, [&Store, &Write, &Error] { return Store.CommitProducerWrite(Write, Error); }).Get(); };
 auto Message = [](const TCHAR* Text)
 {
  FACPChatMessage Value; Value.MessageId = FGuid::NewGuid(); FACPContentBlock Block; Block.Text = Text; Value.ContentBlocks.Add(Block); return Value;
 };
 FNeoStackHistoryWrite Write; Write.SessionId = TEXT("sink-fixture"); Write.Metadata.SessionId = Write.SessionId;
 Write.Metadata.AgentName = TEXT("fixture"); Write.Metadata.Title = TEXT("Original title"); Write.Metadata.CreatedAt = FDateTime::UtcNow();
 Write.Metadata.MessageCount = 2; Write.MessageIndex = 0; Write.Revision = 1;
 TestTrue(TEXT("Seed metadata"), Store.UpsertSession(Write.Metadata));
 auto Before = Message(TEXT("before")), Untouched = Message(TEXT("untouched"));
 TestTrue(TEXT("Seed first row"), Store.SaveMessage(Write.SessionId, 0, Before));
 TestTrue(TEXT("Seed second row"), Store.SaveMessage(Write.SessionId, 1, Untouched));
 TestTrue(TEXT("Set durable custom title"), Store.RenameStoredSession(Write.Metadata, TEXT("User title")));
 Write.Messages.Add(Message(TEXT("after"))); FString Error;
 TestTrue(TEXT("Capture writer token on worker"), Capture(Write));
 TestTrue(TEXT("Ordinary row commits"), Commit(Write, Error) == ENeoStackHistoryCommit::Committed);
 TArray<FACPChatMessage> Loaded;
 TestTrue(TEXT("Read committed rows"), Store.LoadMessages(Write.SessionId, Loaded));
 TestTrue(TEXT("Only touched row changed"), Loaded.Num() == 2 && Loaded[0].ContentBlocks[0].Text == TEXT("after") && Loaded[1].ContentBlocks[0].Text == TEXT("untouched"));
 FACPSessionMetadata Metadata;
 TestTrue(TEXT("Read committed metadata"), Store.LoadSession(Write.SessionId, Metadata));
 TestEqual(TEXT("Row write preserves explicit custom title"), Metadata.Title, FString(TEXT("User title")));

 const auto CapturedGeneration = Write.StoreGeneration;
 Write.StoreGeneration = FGuid::NewGuid();
 TestTrue(TEXT("Wrong store generation is obsolete"), Commit(Write, Error) == ENeoStackHistoryCommit::Obsolete);
 Write.StoreGeneration = CapturedGeneration;
 auto Newer = Message(TEXT("synchronous newer row"));
 TestTrue(TEXT("Synchronous write succeeds"), Store.SaveMessage(Write.SessionId, 0, Newer));
 TestTrue(TEXT("Synchronous writer retires queued epoch"), Commit(Write, Error) == ENeoStackHistoryCommit::Obsolete);

 TestFalse(TEXT("Epoch change cannot silently rebase an old owner"), Capture(Write));
 TestTrue(TEXT("Explicitly reloaded baseline permits intentional replacement"), CaptureReloaded(Write));
 Write.Kind = ENeoStackHistoryWriteKind::Replace; Write.Metadata.MessageCount = 99;
 Write.Messages = {Message(TEXT("partial replacement")), Message(TEXT("must fail"))};
 TestTrue(TEXT("Inject second-row transaction failure only in fixture"), Store.Database->Execute(TEXT("CREATE TEMP TRIGGER reject_sink_row BEFORE INSERT ON chat_messages_v2 WHEN NEW.message_index=1 BEGIN SELECT RAISE(ABORT,'fixture row rejection'); END;")));
 TestTrue(TEXT("Replacement reports failure"), Commit(Write, Error) == ENeoStackHistoryCommit::Failed);
 TestFalse(TEXT("Failure has a diagnostic"), Error.IsEmpty());
 TestTrue(TEXT("Read after rolled back replacement"), Store.LoadMessages(Write.SessionId, Loaded));
 TestTrue(TEXT("Rollback restores deleted and inserted rows atomically"), Loaded.Num() == 2 && Loaded[0].ContentBlocks[0].Text == TEXT("synchronous newer row") && Loaded[1].ContentBlocks[0].Text == TEXT("untouched"));
 Store.LoadSession(Write.SessionId, Metadata);
 TestEqual(TEXT("Rollback also restores metadata"), Metadata.MessageCount, 2);
 TestTrue(TEXT("Remove failure injection"), Store.Database->Execute(TEXT("DROP TRIGGER reject_sink_row;")));
 TestTrue(TEXT("Same failed token can retry successfully"), Commit(Write, Error) == ENeoStackHistoryCommit::Committed);
 TestTrue(TEXT("Successful replacement retires earlier epoch"), Commit(Write, Error) == ENeoStackHistoryCommit::Obsolete);

 FNeoStackHistoryWrite Absent; Absent.SessionId = TEXT("deleted-before-create"); Absent.Metadata.SessionId = Absent.SessionId;
 Absent.Metadata.AgentName = TEXT("fixture"); Absent.MessageIndex = 0; Absent.Messages.Add(Message(TEXT("never resurrect")));
 TestTrue(TEXT("Capture token before deletion"), Capture(Absent));
 TestTrue(TEXT("Deleting absent session persists tombstone"), Store.MarkSessionDeleted(Absent.SessionId));
 int32 Tombstones = 0;
 Store.Database->Execute(TEXT("SELECT COUNT(*) FROM chat_sessions WHERE session_id='deleted-before-create' AND is_deleted=1;"), [&Tombstones](const FSQLitePreparedStatement& Row) { Row.GetColumnValueByIndex(0, Tombstones); return ESQLitePreparedStatementExecuteRowResult::Stop; });
 TestEqual(TEXT("Absent deletion is recorded as deleted row"), Tombstones, 1);
 TestTrue(TEXT("Predelete queued creation is obsolete"), Commit(Absent, Error) == ENeoStackHistoryCommit::Obsolete);
 TestFalse(TEXT("Deletion cannot silently rebase an old owner"), Capture(Absent));
 TestTrue(TEXT("Explicit deleted baseline can be inspected"), CaptureReloaded(Absent));
 TestTrue(TEXT("Fresh epoch still cannot bypass durable tombstone"), Commit(Absent, Error) == ENeoStackHistoryCommit::Obsolete);
 FNeoStackStoredMessagePage Page;
 TestTrue(TEXT("Read deleted session message page"), Store.LoadMessagesBefore(Absent.SessionId, INDEX_NONE, 10, Page));
 TestEqual(TEXT("Deleted session gained no message rows"), Page.Messages.Num(), 0);
 Store.Shutdown(); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChatHistoryDurableOwnershipTest, "NeoStack.NativeChat.HistoryWriter.DurableOwnership",
 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChatHistoryDurableOwnershipTest::RunTest(const FString&)
{
 const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / (TEXT("history-owner-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".sqlite")));
 IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
 FNeoStackChatStore Store; Store.SnapshotTestDatabasePath = Path; FSQLiteDatabase Other;
 ON_SCOPE_EXIT { Other.Close(); Store.Shutdown(); IFileManager::Get().Delete(*Path); IFileManager::Get().Delete(*(Path + TEXT("-wal"))); IFileManager::Get().Delete(*(Path + TEXT("-shm"))); };
 if (!TestTrue(TEXT("Initialize isolated file-backed store"), Store.Initialize())) return false;
 auto Done = [](FSQLiteDatabase& Db, const FString& Sql) { auto Statement = Db.PrepareStatement(*Sql); return Statement.IsValid() && Statement.Step() == ESQLitePreparedStatementStepResult::Done; };
 auto Capture = [&Store](FNeoStackHistoryWrite& Write) { return Async(EAsyncExecution::ThreadPool, [&Store, &Write] { return Store.CaptureProducerWriteToken(Write.SessionId, Write.StoreGeneration, Write.SessionEpoch); }).Get(); };
 auto Commit = [&Store](const FNeoStackHistoryWrite& Write, FString& Error) { return Async(EAsyncExecution::ThreadPool, [&Store, &Write, &Error] { return Store.CommitProducerWrite(Write, Error); }).Get(); };
 auto Seed = [&Store, &Capture](const TCHAR* Id)
 {
  FNeoStackHistoryWrite Write; Write.SessionId = Id; Write.Metadata.SessionId = Id; Write.Metadata.AgentName = TEXT("fixture"); Write.Metadata.MessageCount = 1; Write.MessageIndex = 0;
  FACPChatMessage Message; Message.MessageId = FGuid::NewGuid(); FACPContentBlock Block; Block.Text = TEXT("original"); Message.ContentBlocks.Add(Block);
  Store.UpsertSession(Write.Metadata); Store.SaveMessage(Id,0,Message); Write.Messages.Add(Message); Capture(Write); Write.Messages[0].ContentBlocks[0].Text = TEXT("queued replacement"); return Write;
 };
 // Unreal's custom VFS allows only one file handle. Hand off this isolated file
 // sequentially to an independent connection, deliberately retaining the old
 // in-memory ownership cursor to exercise durable CAS rather than generation checks.
 // This is not concurrent-lock coverage or the production reopen lifecycle.
 auto ExternalMutation = [&Store, &Other, &Path, &Done](const FString& Sql)
 {
  if (!Store.Database->Close()) return false;
  if (!Other.Open(*Path)) { Store.Database->Open(*Path); return false; }
  const bool Ok = Done(Other,Sql);
  const bool Closed = Other.Close();
  return Store.Database->Open(*Path) && Closed && Ok;
 };
 auto Clear = Seed(TEXT("external-clear"));
 TestTrue(TEXT("Independent connection commits external clear"), ExternalMutation(TEXT("DELETE FROM chat_messages_v2 WHERE session_id='external-clear';")));
 FString Error;
 TestTrue(TEXT("External clear conflicts with stale producer ownership"), Commit(Clear,Error) == ENeoStackHistoryCommit::Failed);
 TestTrue(TEXT("Conflict explains another editor"), Error.Contains(TEXT("another editor")));
 TestFalse(TEXT("Capture cannot silently adopt the conflicting revision"), Capture(Clear));
 auto Replay = Seed(TEXT("external-replay"));
 TestTrue(TEXT("Independent connection replaces replay row"), ExternalMutation(TEXT("UPDATE chat_messages_v2 SET message_json='{}' WHERE session_id='external-replay';")));
 TestTrue(TEXT("External replay conflicts"), Commit(Replay,Error) == ENeoStackHistoryCommit::Failed);
 auto Deleted = Seed(TEXT("external-delete"));
 TestTrue(TEXT("External tombstone commits"), ExternalMutation(TEXT("UPDATE chat_sessions SET is_deleted=1 WHERE session_id='external-delete';")));
 TestTrue(TEXT("External deletion retires stale write"), Commit(Deleted,Error) == ENeoStackHistoryCommit::Obsolete);
 auto Busy = Seed(TEXT("busy-begin"));
 Store.SnapshotTestBusyAfterSteps = 0; // One-shot SQLITE_BUSY at BEGIN, not a real concurrent lock.
 TestTrue(TEXT("Busy begin is failure, never success"), Commit(Busy,Error) == ENeoStackHistoryCommit::Failed);
 Store.SnapshotTestBusyAfterSteps = INDEX_NONE;
 TestTrue(TEXT("Same owner retries busy begin"), Commit(Busy,Error) == ENeoStackHistoryCommit::Committed);
 // A second own commit uses the cursor advanced by the first commit, without recapture.
 Busy.Messages[0].ContentBlocks[0].Text = TEXT("second own commit"); ++Busy.Revision;
 TestTrue(TEXT("Committed own writes advance durable ownership"), Commit(Busy,Error) == ENeoStackHistoryCommit::Committed);
 auto CommitBusy = Seed(TEXT("busy-commit"));
 Store.bProducerTestBusyCommit = true; // One-shot SQLITE_BUSY at the actual COMMIT boundary.
 TestTrue(TEXT("Busy commit is not a durable acknowledgement"), Commit(CommitBusy,Error) == ENeoStackHistoryCommit::Failed);
 Store.SnapshotTestBusyAfterSteps = INDEX_NONE;
 TArray<FACPChatMessage> Loaded; Store.LoadMessages(CommitBusy.SessionId,Loaded);
 TestTrue(TEXT("Busy commit rollback restores original row"), Loaded.Num()==1 && Loaded[0].ContentBlocks[0].Text==TEXT("original"));
 TestTrue(TEXT("Busy commit can retry without recapturing"), Commit(CommitBusy,Error)==ENeoStackHistoryCommit::Committed);
 TestTrue(TEXT("Inject write error before rollback failure"), Done(*Store.Database,TEXT("CREATE TEMP TRIGGER reject_sink_metadata BEFORE UPDATE ON chat_sessions BEGIN SELECT RAISE(ABORT,'fixture rollback failure'); END;")));
 const FGuid BeforeRollbackFailure = Store.StoreGeneration;
 Store.bSnapshotTestFailRollback = true;
 TestTrue(TEXT("Rollback failure remains a failed write"), Commit(CommitBusy,Error)==ENeoStackHistoryCommit::Failed);
 TestTrue(TEXT("Rollback failure invalidates old ownership"), Store.StoreGeneration != BeforeRollbackFailure && !Store.bInitialized);
 TestTrue(TEXT("Rollback failure is explicitly reported"), Error.Contains(TEXT("rollback failed")));
 Store.bSnapshotTestFailRollback = false;
 return true;
}
#endif
