// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatStore.h"
#include "Chat/ChatHistoryWriter.h"
#include "SQLitePreparedStatement.h"
#include "Misc/ScopeLock.h"

bool FNeoStackChatStore::CaptureProducerWriteToken(const FString& SessionId, FGuid& OutGeneration, uint64& OutEpoch,
 const FNeoStackStoredHistoryBaseline* InitialBaseline, bool bRequireMissing)
{
 check(!IsInGameThread());
 OutGeneration.Invalidate(); OutEpoch = 0;
 if (SessionId.IsEmpty()) return false;
 // Capture activates/verifies the existing durable trigger schema on this worker.
 FNeoStackStoredHistoryBaseline Baseline;
 if (CaptureHistoryBaseline(SessionId, Baseline) != ENeoStackStoredSnapshotResult::Ready) return false;
 if (InitialBaseline && (InitialBaseline->SessionId != SessionId || InitialBaseline->StoreGeneration != Baseline.StoreGeneration
  || InitialBaseline->MutationRevision != Baseline.MutationRevision || InitialBaseline->State != Baseline.State)) return false;
 if (bRequireMissing && (Baseline.State != ENeoStackStoredBaselineState::Missing || Baseline.MutationRevision != 0)) return false;
 FScopeLock Guard(&Lock);
 if (Baseline.StoreGeneration != StoreGeneration) return false;
 uint64& Epoch = ProducerWriteEpochs.FindOrAdd(SessionId);
 if (const auto* Existing = ProducerWriteOwnership.Find(SessionId);
  Existing && Existing->Epoch == Epoch && Existing->Baseline.StoreGeneration == StoreGeneration)
 {
  // Repeated capture is not authority to overwrite another editor's changes.
  if (Existing->Baseline.MutationRevision != Baseline.MutationRevision)
  {
   if (!InitialBaseline) return false;
   // A deliberately reloaded snapshot may replace an old local owner, but it
   // must retire that owner's queued tokens rather than blessing stale writes.
   ++Epoch;
   FProducerWriteOwnership Owner; Owner.Epoch = Epoch; Owner.Baseline = Baseline;
   ProducerWriteOwnership.Add(SessionId, MoveTemp(Owner));
  }
 }
 else
 {
  if (ProducerWriteOwnership.Contains(SessionId) && !InitialBaseline) return false;
  FProducerWriteOwnership Owner; Owner.Epoch = Epoch; Owner.Baseline = MoveTemp(Baseline); ProducerWriteOwnership.Add(SessionId, MoveTemp(Owner));
 }
 OutGeneration = StoreGeneration; OutEpoch = Epoch;
 return true;
}

bool FNeoStackChatStore::LoadSessionForProducer(const FString& SessionId, FACPSessionMetadata& OutMetadata,
 TArray<FACPChatMessage>& OutMessages, FNeoStackStoredHistoryBaseline& OutBaseline, FString& Error)
{
 OutMetadata = {}; OutMessages.Reset(); OutBaseline = {}; Error.Reset();
 FScopeLock Guard(&Lock);
 FNeoStackStoredHistoryBaseline Baseline;
 if (CaptureHistoryBaseline(SessionId, Baseline) != ENeoStackStoredSnapshotResult::Ready
  || !ExecuteSnapshotStatementDone(TEXT("BEGIN;")))
 { Error = TEXT("Saved history could not be read. It remains unchanged; retry opening this chat."); return false; }
 FACPSessionMetadata Metadata; TArray<FACPChatMessage> Messages;
 bool Ok = CaptureHistoryBaselineInternal(SessionId, Baseline) == ENeoStackStoredSnapshotResult::Ready
  && Baseline.State != ENeoStackStoredBaselineState::Deleted;
 if (Ok && Baseline.State == ENeoStackStoredBaselineState::Present) Ok = LoadSession(SessionId, Metadata);
 if (Ok && Baseline.State == ENeoStackStoredBaselineState::Missing)
 { Metadata.SessionId = SessionId; Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime::Now(); }
 ENeoStackStoredMessagesRead Read = ENeoStackStoredMessagesRead::Error;
 // Native replay owns legacy migration. Reading must not start a nested write
 // transaction or change the baseline belonging to these loaded bytes.
 if (Ok) { LoadMessages(SessionId, Messages, &Read, false); Ok = Read != ENeoStackStoredMessagesRead::Error; }
 if (Ok && ExecuteSnapshotStatementDone(TEXT("COMMIT;")))
 { OutMetadata = MoveTemp(Metadata); OutMessages = MoveTemp(Messages); OutBaseline = MoveTemp(Baseline); return true; }
 Error = TEXT("Saved history could not be read consistently. It remains unchanged; retry opening this chat.");
 if (!ExecuteSnapshotStatementDone(TEXT("ROLLBACK;")))
 {
  StoreGeneration = FGuid::NewGuid(); ProducerWriteEpochs.Reset(); ProducerWriteOwnership.Reset();
  DiscardDatabase(); bInitialized = false;
 }
 return false;
}

ENeoStackHistoryCommit FNeoStackChatStore::CommitProducerWrite(const FNeoStackHistoryWrite& Write, FString& Error)
{
 check(!IsInGameThread());
 Error.Reset();
 if (Write.Kind == ENeoStackHistoryWriteKind::ResetOwnership || Write.SessionId.IsEmpty() || Write.Messages.Num() > 200 || MeasureNeoStackHistoryWrite(Write) > 8 * 1024 * 1024
  || (Write.Kind != ENeoStackHistoryWriteKind::Delete && Write.Metadata.SessionId != Write.SessionId)
  || (Write.Kind == ENeoStackHistoryWriteKind::Row && (Write.Messages.Num() != 1 || Write.MessageIndex < 0))
  || (Write.Kind == ENeoStackHistoryWriteKind::Checkpoint && (Write.Messages.Num() > 1 || (Write.Messages.Num() == 1 && Write.MessageIndex < 0))))
 { Error = TEXT("Invalid or oversized history write."); return ENeoStackHistoryCommit::Failed; }
 FScopeLock Guard(&Lock);
 if (!OpenIfNeeded()) { Error = TEXT("History storage is unavailable."); return ENeoStackHistoryCommit::Failed; }
 if (Write.StoreGeneration != StoreGeneration || Write.SessionEpoch != ProducerWriteEpochs.FindOrAdd(Write.SessionId))
  return ENeoStackHistoryCommit::Obsolete;
 if (!ExecuteSnapshotStatementDone(TEXT("BEGIN IMMEDIATE;"))) { Error = Database->GetLastError(); return ENeoStackHistoryCommit::Failed; }
 const auto Rollback = [this, &Error]
 {
  if (!ExecuteSnapshotStatementDone(TEXT("ROLLBACK;")))
  {
   Error += TEXT(" History rollback failed; storage must be reopened.");
   StoreGeneration = FGuid::NewGuid(); ProducerWriteEpochs.Reset(); ProducerWriteOwnership.Reset();
   DiscardDatabase(); bInitialized = false;
  }
 };
 FNeoStackStoredHistoryBaseline Current;
 const auto Capture = CaptureHistoryBaselineInternal(Write.SessionId, Current);
 if (Capture != ENeoStackStoredSnapshotResult::Ready)
 { Error = TEXT("History revision could not be read."); Rollback(); return ENeoStackHistoryCommit::Failed; }
 if (Current.State == ENeoStackStoredBaselineState::Deleted && Write.Kind != ENeoStackHistoryWriteKind::Delete)
 { Rollback(); return Error.IsEmpty() ? ENeoStackHistoryCommit::Obsolete : ENeoStackHistoryCommit::Failed; }
 const auto* Owner = ProducerWriteOwnership.Find(Write.SessionId);
 if (!Owner || Owner->Epoch != Write.SessionEpoch || Owner->Baseline.StoreGeneration != StoreGeneration)
 { Rollback(); return Error.IsEmpty() ? ENeoStackHistoryCommit::Obsolete : ENeoStackHistoryCommit::Failed; }
 if (Current.MutationRevision != Owner->Baseline.MutationRevision)
 { Error = TEXT("History changed in another editor; reload before saving."); Rollback(); return ENeoStackHistoryCommit::Failed; }
 bool Ok = true;
 if (Write.Kind == ENeoStackHistoryWriteKind::Delete)
 {
  auto Delete = Database->PrepareStatement(TEXT("INSERT INTO chat_sessions(session_id,agent_name,is_deleted) VALUES(?1,'',1) ON CONFLICT(session_id) DO UPDATE SET is_deleted=1;"));
  Ok = Delete.IsValid();
  if (Ok) { Delete.SetBindingValueByIndex(1, Write.SessionId); Ok = StepSnapshotStatement(Delete) == ESQLitePreparedStatementStepResult::Done; }
 }
 else
 {
  Ok = UpsertSessionInternal(Write.Metadata, true);
  if (Ok && Write.ProviderBinding)
  {
   const auto& B = Write.ProviderBinding.GetValue();
   Ok = UpsertProviderBindingInternal(Write.SessionId, B.ProviderId, B.Transport, B.AgentConfigId,
    B.ResumeCursorJson, B.RuntimePayloadJson, B.Status, true);
  }
  if (Ok && Write.Kind == ENeoStackHistoryWriteKind::Replace)
  {
   for (const TCHAR* Table : {TEXT("chat_messages_v2"), TEXT("chat_messages")})
   {
    auto Delete = Database->PrepareStatement(*FString::Printf(TEXT("DELETE FROM %s WHERE session_id=?1;"), Table));
    Ok = Delete.IsValid(); if (Ok) { Delete.SetBindingValueByIndex(1, Write.SessionId); Ok = StepSnapshotStatement(Delete) == ESQLitePreparedStatementStepResult::Done; }
    if (!Ok) break;
   }
  }
  for (int32 I = 0; Ok && I < Write.Messages.Num(); ++I)
  {
   // The worker owns this mutable serialization copy. Shared image-publication
   // identities are read under the same lock as CommitUserImageSidecar, so a
   // committed reference cannot be replaced by an older captured empty reference.
   FACPChatMessage Message = Write.Messages[I];
   Ok = SaveMessageInternal(Write.SessionId, Write.Kind == ENeoStackHistoryWriteKind::Replace ? I : Write.MessageIndex, Message, true);
  }
 }
 FNeoStackStoredHistoryBaseline CommittedBaseline;
 if (Ok) Ok = CaptureHistoryBaselineInternal(Write.SessionId, CommittedBaseline) == ENeoStackStoredSnapshotResult::Ready;
#if WITH_DEV_AUTOMATION_TESTS
 // Exercise the exact COMMIT boundary without requiring concurrent file handles,
 // which Unreal's custom SQLite VFS deliberately excludes.
 if (Ok && bProducerTestBusyCommit) { bProducerTestBusyCommit = false; SnapshotTestBusyAfterSteps = 0; }
#endif
 if (Ok && ExecuteSnapshotStatementDone(TEXT("COMMIT;")))
 {
  if (Write.Kind != ENeoStackHistoryWriteKind::Row) ++ProducerWriteEpochs.FindOrAdd(Write.SessionId);
  FProducerWriteOwnership CommittedOwner; CommittedOwner.Epoch = ProducerWriteEpochs.FindOrAdd(Write.SessionId);
  CommittedOwner.Baseline = MoveTemp(CommittedBaseline); ProducerWriteOwnership.Add(Write.SessionId, MoveTemp(CommittedOwner));
  return ENeoStackHistoryCommit::Committed;
 }
 Error = Database->GetLastError(); if (Error.IsEmpty()) Error = TEXT("History write did not commit.");
 Rollback(); return ENeoStackHistoryCommit::Failed;
}
