// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatHistoryWriter.h"
#include "Misc/ScopeLock.h"

namespace
{
FString HistoryOwner(const FNeoStackHistoryWrite& Write) { return Write.StoreGeneration.ToString() + TEXT(":") + Write.SessionId; }
}

FNeoStackHistoryWriter::FNeoStackHistoryWriter(FSink InSink, uint64 InMaxBytes, int32 InMaxOperations)
 : Sink(MoveTemp(InSink)), MaxBytes(InMaxBytes), MaxOperations(FMath::Max(1, InMaxOperations)) {}
FNeoStackHistoryWriter::~FNeoStackHistoryWriter()
{
 // Pipe callbacks capture this: destruction must follow an explicit owner drain.
 check(!Pipe.HasWork());
}
ENeoStackHistoryAdmission FNeoStackHistoryWriter::Enqueue(FPayload Payload, uint64& OutSequence)
{
 OutSequence = 0;
 if (Payload->SessionId.IsEmpty() || Payload->SessionId.Len() > 128 || Payload->Messages.Num() > 200 || !Payload->StoreGeneration.IsValid()
  || (Payload->Kind == ENeoStackHistoryWriteKind::Row && (Payload->MessageIndex < 0 || Payload->Messages.Num() != 1))) return ENeoStackHistoryAdmission::Invalid;
 const uint64 PayloadBytes = MeasureNeoStackHistoryWrite(*Payload);
 FScopeLock Guard(&Mutex);
 if (!bAccepting) return ENeoStackHistoryAdmission::Stopped;
 int32 ReplaceIndex = INDEX_NONE;
 if (Payload->Kind == ENeoStackHistoryWriteKind::Row)
 {
  for (int32 I = Pending.Num() - 1; I >= 0; --I)
  {
   const auto& Existing = *Pending[I].Payload;
   if (Existing.SessionId != Payload->SessionId) continue;
   if (Pending[I].Sequence == ActiveSequence || FailedOwners.Contains(HistoryOwner(Existing))) break;
   if (Existing.Kind != ENeoStackHistoryWriteKind::Row || Existing.SessionEpoch != Payload->SessionEpoch
    || Existing.StoreGeneration != Payload->StoreGeneration) break;
   if (Existing.MessageIndex == Payload->MessageIndex)
   {
    if (Existing.Revision >= Payload->Revision) return ENeoStackHistoryAdmission::Stale;
    ReplaceIndex = I; break;
   }
  }
 }
 const uint64 ReplacedBytes = ReplaceIndex == INDEX_NONE ? 0 : Pending[ReplaceIndex].AccountedBytes;
 if (PayloadBytes > MaxBytes || Bytes - ReplacedBytes > MaxBytes - PayloadBytes
  || Pending.Num() + Results.Num() - (ReplaceIndex == INDEX_NONE ? 0 : 1) >= MaxOperations) return ENeoStackHistoryAdmission::Full;
 if (ReplaceIndex != INDEX_NONE) Pending.RemoveAt(ReplaceIndex, 1, EAllowShrinking::No);
 Bytes = Bytes - ReplacedBytes + PayloadBytes;
 OutSequence = ++NextSequence;
 // Move the replacement to the tail: its newer metadata must not precede older rows.
 Pending.Add({MoveTemp(Payload), OutSequence, PayloadBytes});
 ScheduleLocked();
 return ENeoStackHistoryAdmission::Accepted;
}
void FNeoStackHistoryWriter::ScheduleLocked()
{
 if (bScheduled || !Pending.ContainsByPredicate([this](const FPending& Item) { return !FailedOwners.Contains(HistoryOwner(*Item.Payload)); })) return;
 bScheduled = true;
 Pipe.Launch(UE_SOURCE_LOCATION, [this] { Run(); }, UE::Tasks::ETaskPriority::BackgroundNormal);
}
void FNeoStackHistoryWriter::Run()
{
 // One row/transaction at a time; all queue bookkeeping stays outside the sink.
 for (;;)
 {
  TOptional<FPending> Item;
  {
   FScopeLock Guard(&Mutex);
   const int32 Index = Pending.IndexOfByPredicate([this](const FPending& Row) { return !FailedOwners.Contains(HistoryOwner(*Row.Payload)); });
   if (Index == INDEX_NONE) { ActiveSequence = 0; bScheduled = false; return; }
   Item.Emplace(Pending[Index]); ActiveSequence = Item->Sequence;
  }
  FString Error;
  const ENeoStackHistoryCommit Outcome = Sink(*Item->Payload, Error);
  FScopeLock Guard(&Mutex);
  FNeoStackHistoryWriteResult Result;
  Result.StoreGeneration = Item->Payload->StoreGeneration; Result.Sequence = Item->Sequence; Result.Revision = Item->Payload->Revision; Result.SessionEpoch = Item->Payload->SessionEpoch;
  Result.SessionId = Item->Payload->SessionId; Result.Kind = Item->Payload->Kind; Result.bCommitted = Outcome == ENeoStackHistoryCommit::Committed; Result.Outcome = Outcome; Result.MessageIndex = Item->Payload->MessageIndex; Result.Error = Error.Left(1024);
  // Retries update the same receipt until the UI consumes it; never grow feedback per retry.
  if (auto* Existing = Results.FindByPredicate([&Result](const auto& Row) { return Row.Sequence == Result.Sequence; })) *Existing = MoveTemp(Result);
  else Results.Add(MoveTemp(Result));
  ActiveSequence = 0;
  if (Outcome == ENeoStackHistoryCommit::Failed) { FailedOwners.Add(HistoryOwner(*Item->Payload)); continue; }
  const int32 FinishedIndex = Pending.IndexOfByPredicate([&](const FPending& Row) { return Row.Sequence == Item->Sequence; });
  check(FinishedIndex != INDEX_NONE);
  Bytes -= Pending[FinishedIndex].AccountedBytes; Pending.RemoveAt(FinishedIndex, 1, EAllowShrinking::No);
 }
}
void FNeoStackHistoryWriter::TakeResults(TArray<FNeoStackHistoryWriteResult>& OutResults)
{
 FScopeLock Guard(&Mutex); OutResults = MoveTemp(Results); Results.Reset();
}
void FNeoStackHistoryWriter::Retry(const FString& SessionId)
{
 FScopeLock Guard(&Mutex);
 if (SessionId.IsEmpty()) FailedOwners.Reset();
 else for (const auto& Item : Pending) if (Item.Payload->SessionId == SessionId) FailedOwners.Remove(HistoryOwner(*Item.Payload));
 ScheduleLocked();
}
void FNeoStackHistoryWriter::StopAdmission() { FScopeLock Guard(&Mutex); bAccepting = false; }
bool FNeoStackHistoryWriter::Drain(FTimespan Timeout)
{
 { FScopeLock Guard(&Mutex); if (bAccepting) return false; }
 if (!Pipe.WaitUntilEmpty(Timeout)) return false;
 FScopeLock Guard(&Mutex); return Pending.IsEmpty() && FailedOwners.IsEmpty();
}
int32 FNeoStackHistoryWriter::PendingCount() const { FScopeLock Guard(&Mutex); return Pending.Num(); }
uint64 FNeoStackHistoryWriter::PendingBytes() const { FScopeLock Guard(&Mutex); return Bytes; }
