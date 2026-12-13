// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "ACPSessionTypes.h"
#include "Tasks/Pipe.h"

/** Ordered immutable producer snapshots. Non-row operations seal coalescing. */
enum class ENeoStackHistoryWriteKind : uint8 { Row, Replace, Delete, Checkpoint, ResetOwnership };
struct FNeoStackHistoryProviderBinding
{
	FString ProviderId, Transport, AgentConfigId, ResumeCursorJson, RuntimePayloadJson, Status;
};
struct FNeoStackHistoryWrite
{
 ENeoStackHistoryWriteKind Kind = ENeoStackHistoryWriteKind::Row;
 FString SessionId;
 FGuid StoreGeneration;
 uint64 SessionEpoch = 0, Revision = 0;
 int32 MessageIndex = INDEX_NONE;
 FACPSessionMetadata Metadata;
 TArray<FACPChatMessage> Messages;
 TOptional<FNeoStackHistoryProviderBinding> ProviderBinding;
 // Initial authority belongs to this exact in-memory incarnation, not merely ID.
 FGuid ProducerOwner, InitialStoreGeneration;
 int64 InitialMutationRevision = 0;
 uint8 InitialBaselineState = 0;
 bool bHasInitialBaseline = false, bRequireInitiallyMissing = false;
};
// Conservative owned-allocation charge, including retained shared images/presentation.
// Shared allocations are charged per reference; no caller-supplied budget is trusted.
uint64 MeasureNeoStackHistoryWrite(const FNeoStackHistoryWrite& Write);

enum class ENeoStackHistoryCommit : uint8 { Committed, Obsolete, Failed };
struct FNeoStackHistoryWriteResult
{
 FGuid StoreGeneration;
 uint64 Sequence = 0, Revision = 0, SessionEpoch = 0;
 FString SessionId, Error;
 ENeoStackHistoryWriteKind Kind = ENeoStackHistoryWriteKind::Row;
 bool bCommitted = false;
 int32 MessageIndex = INDEX_NONE;
 ENeoStackHistoryCommit Outcome = ENeoStackHistoryCommit::Failed;
};
enum class ENeoStackHistoryAdmission : uint8 { Accepted, Full, Stopped, Invalid, Stale };

/**
 * One nonconcurrent drain, bounded immutable admission and explicit acknowledgements.
 * A successful admission means queued, never durable. The caller retains rejected
 * snapshots/dirty state and polls results; a failed owner stays queued until Retry.
 * Unrelated store/session owners continue; barriers remain ordered within an owner.
 * The sink must enforce store generation, epoch and tombstone checks transactionally.
 * It must not wait for the game thread. No UI callback runs on this worker.
 */
class FNeoStackHistoryWriter final
{
public:
 using FPayload = TSharedRef<const FNeoStackHistoryWrite, ESPMode::ThreadSafe>;
 using FSink = TFunction<ENeoStackHistoryCommit(const FNeoStackHistoryWrite&, FString&)>;
 explicit FNeoStackHistoryWriter(FSink InSink, uint64 InMaxBytes = 8 * 1024 * 1024, int32 InMaxOperations = 128);
 ~FNeoStackHistoryWriter();
 // Row snapshots acknowledge the latest committed revision (including superseded
 // older revisions of that row), not every admission sequence. Barrier sequences
 // never coalesce and have their own exact acknowledgement.
 ENeoStackHistoryAdmission Enqueue(FPayload Payload, uint64& OutSequence);
 void TakeResults(TArray<FNeoStackHistoryWriteResult>& OutResults);
 // Retry one session across retained store generations, or all when empty.
 // The failed head still precedes that owner's later rows and barriers.
 void Retry(const FString& SessionId = FString());
 void StopAdmission();
 // Shutdown only: caller must stop producers first and hold no database/session lock.
 // False means failed/pending writes remain; the owner must retain dirty state.
 bool Drain(FTimespan Timeout);
 int32 PendingCount() const;
 uint64 PendingBytes() const;
private:
 struct FPending
 {
  FPayload Payload;
  uint64 Sequence, AccountedBytes;
 };
 void ScheduleLocked();
 void Run();
 FSink Sink;
 mutable FCriticalSection Mutex;
 TArray<FPending> Pending;
 TArray<FNeoStackHistoryWriteResult> Results;
 UE::Tasks::FPipe Pipe{TEXT("NeoStack history writer")};
 uint64 MaxBytes, Bytes = 0, NextSequence = 0;
 int32 MaxOperations;
 TSet<FString> FailedOwners;
 uint64 ActiveSequence = 0;
 bool bAccepting = true, bScheduled = false;
};
