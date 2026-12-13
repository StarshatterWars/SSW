// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Chat/ChatHistoryProducer.h"
#include "Chat/ChatStore.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformProcess.h"

FNeoStackHistoryProducer::FNeoStackHistoryProducer(FSnapshot InSnapshot, FNeoStackChatStore* InStore)
	: Snapshot(MoveTemp(InSnapshot)), Writer([this, InStore](const FNeoStackHistoryWrite& Queued, FString& Error)
	{
		if (Queued.Kind == ENeoStackHistoryWriteKind::ResetOwnership) { Tokens.Remove(Queued.SessionId); return ENeoStackHistoryCommit::Committed; }
		const FGuid* Acquired = AcquiredOwners.Find(Queued.SessionId);
		const bool bInitial = !Acquired || *Acquired != Queued.ProducerOwner;
		if (bInitial) Tokens.Remove(Queued.SessionId);
		auto& Store = InStore ? *InStore : FNeoStackChatStore::Get(); auto* Token = Tokens.Find(Queued.SessionId);
		if (!Token)
		{
			FToken Captured;
			FNeoStackStoredHistoryBaseline Expected;
			Expected.SessionId = Queued.SessionId; Expected.StoreGeneration = Queued.InitialStoreGeneration;
			Expected.MutationRevision = Queued.InitialMutationRevision;
			Expected.State = static_cast<ENeoStackStoredBaselineState>(Queued.InitialBaselineState);
			if (!Store.CaptureProducerWriteToken(Queued.SessionId, Captured.Generation, Captured.Epoch,
				bInitial && Queued.bHasInitialBaseline ? &Expected : nullptr, bInitial && Queued.bRequireInitiallyMissing))
			{ Error = TEXT("History changed since this chat was opened, or storage is unavailable. Keep unsaved text and reload before saving."); return ENeoStackHistoryCommit::Failed; }
			Token = &Tokens.Add(Queued.SessionId, Captured);
			AcquiredOwners.Add(Queued.SessionId, Queued.ProducerOwner);
		}
		FNeoStackHistoryWrite Write = Queued; Write.StoreGeneration = Token->Generation; Write.SessionEpoch = Token->Epoch;
		const auto Outcome = Store.CommitProducerWrite(Write, Error);
		if (Outcome == ENeoStackHistoryCommit::Committed && Write.Kind != ENeoStackHistoryWriteKind::Row) Tokens.Remove(Queued.SessionId);
		if (Outcome == ENeoStackHistoryCommit::Obsolete)
		{ Error = TEXT("History changed or was deleted. Reload before saving this chat."); return ENeoStackHistoryCommit::Failed; }
		return Outcome;
	}) {}
FNeoStackHistoryProducer::~FNeoStackHistoryProducer() { check(bStopped); }

FNeoStackHistoryProducer::FState& FNeoStackHistoryProducer::Touch(const FACPSessionMetadata& Metadata)
{ auto& S = States.FindOrAdd(Metadata.SessionId); S.Metadata = Metadata; return S; }
void FNeoStackHistoryProducer::Ready(const FString& Id, FState& S)
{ if (!S.bReadyQueued && S.Error.IsEmpty() && !S.bPaused) { S.bReadyQueued = true; ReadyOwners.PushLast(Id); } }
void FNeoStackHistoryProducer::AdoptLoaded(const FACPSessionMetadata& Metadata, const FNeoStackStoredHistoryBaseline& Baseline)
{
	check(IsInGameThread()); check(!States.Contains(Metadata.SessionId));
	auto& S = Touch(Metadata); S.bHasInitialBaseline = true;
	S.InitialStoreGeneration = Baseline.StoreGeneration; S.InitialMutationRevision = Baseline.MutationRevision;
	S.InitialBaselineState = static_cast<uint8>(Baseline.State);
}
void FNeoStackHistoryProducer::Dirty(const FACPSessionMetadata& Metadata, int32 Index)
{
	check(IsInGameThread()); if (bStopped) return;
	auto& S = Touch(Metadata); S.MetadataRevision = ++NextRevision; S.bMetadataDirty = true;
	if (Index >= 0) { if (!S.DirtyRows.Contains(Index)) S.DirtyOrder.PushLast(Index); S.DirtyRows.Add(Index, NextRevision); }
	Ready(Metadata.SessionId, S);
}
void FNeoStackHistoryProducer::SetProviderBinding(const FACPSessionMetadata& Metadata, FNeoStackHistoryProviderBinding Binding)
{
	check(IsInGameThread()); if (bStopped) return;
	auto& S = Touch(Metadata); S.ProviderBinding = MoveTemp(Binding);
	S.MetadataRevision = ++NextRevision; S.bMetadataDirty = true; Ready(Metadata.SessionId, S);
}
void FNeoStackHistoryProducer::Clear(const FACPSessionMetadata& Metadata)
{
	check(IsInGameThread()); if (bStopped) return;
	auto& S = Touch(Metadata); S.DirtyRows.Reset(); S.DirtyOrder.Reset();
	S.ClearRevision = ++NextRevision; S.MetadataRevision = NextRevision; S.bMetadataDirty = true; Ready(Metadata.SessionId, S);
}
bool FNeoStackHistoryProducer::Barrier(const FACPSessionMetadata& Metadata, FCompletion Completion, FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	if (bStopped) { Error = TEXT("History storage is shutting down."); return false; }
	auto& S = Touch(Metadata);
	if (S.Completion || S.bPaused) { Error = TEXT("A history operation is already pending for this chat."); return false; }
	S.bBarrierRequested = true; S.Completion = MoveTemp(Completion); S.Error.Reset();
	Writer.Retry(Metadata.SessionId); Ready(Metadata.SessionId, S); return true;
}
FString FNeoStackHistoryProducer::GetError(const FString& Id) const
{ const auto* S = States.Find(Id); return S ? S->Error : FString(); }
void FNeoStackHistoryProducer::Retry(const FString& Id)
{ check(IsInGameThread()); if (auto* S = States.Find(Id)) { S->Error.Reset(); Changed.Add(Id); Ready(Id, *S); } Writer.Retry(Id); }
void FNeoStackHistoryProducer::ReleaseBarrier(const FString& Id, bool bStoreChanged)
{
	check(IsInGameThread()); if (auto* S = States.Find(Id))
	{
		S->bPaused = false; S->bResetToken |= bStoreChanged;
		// A failed checkpoint may still be retained in the writer for retry,
		// but its completed client must not leave a later retry paused forever.
		if (!S->Completion) { S->bBarrierRequested = false; S->bClientCheckpoint = false; }
		Ready(Id, *S);
	}
}
bool FNeoStackHistoryProducer::HasPendingRow(const FString& Id, int32 Index) const
{ const auto* S = States.Find(Id); return S && (S->ClearRevision || S->DirtyRows.Contains(Index) || S->SubmittedRows.Contains(Index)); }
bool FNeoStackHistoryProducer::IsSettled(const FString& Id) const
{ const auto* S = States.Find(Id); return !S || (!S->ClearRevision && !S->bMetadataDirty && S->DirtyRows.IsEmpty() && S->SubmittedRows.IsEmpty() && !S->BarrierSequence && S->Error.IsEmpty()); }
bool FNeoStackHistoryProducer::DiscardDeleted(const FString& Id)
{
	check(IsInGameThread()); const auto* S = States.Find(Id);
	if (S && (!S->bPaused || S->BarrierSequence || !S->SubmittedRows.IsEmpty())) return false;
	States.Remove(Id); return true;
}
void FNeoStackHistoryProducer::Retire(const FString& Id) { check(IsInGameThread()); check(IsSettled(Id)); States.Remove(Id); }
bool FNeoStackHistoryProducer::HasWork() const
{
	if (!ReadyOwners.IsEmpty()) return true;
	for (const auto& Pair : States)
		if (Pair.Value.Error.IsEmpty() && (Pair.Value.BarrierSequence || (!Pair.Value.bPaused && (!IsSettled(Pair.Key) || Pair.Value.bBarrierRequested)))) return true;
	return false;
}
void FNeoStackHistoryProducer::Pump()
{
	check(IsInGameThread()); if (bStopped) return;
	TArray<FNeoStackHistoryWriteResult> Results; Writer.TakeResults(Results);
	TArray<TPair<FCompletion, FString>> Completions;
	for (const auto& R : Results)
	{
		auto* S = States.Find(R.SessionId); if (!S || R.StoreGeneration != Lifetime) continue;
		if (!R.bCommitted)
		{ S->Error = R.Error; Changed.Add(R.SessionId); S->bPaused = false; if (S->Completion) Completions.Emplace(MoveTemp(S->Completion), S->Error); continue; }
		if (R.Kind == ENeoStackHistoryWriteKind::Row)
		{ if (const auto* Revision = S->SubmittedRows.Find(R.MessageIndex); Revision && *Revision <= R.Revision) S->SubmittedRows.Remove(R.MessageIndex); }
		else if (S->BarrierSequence == R.Sequence)
		{
			S->BarrierSequence = 0;
			if (S->bClientCheckpoint)
			{
				S->bClientCheckpoint = false; S->bBarrierRequested = false;
				if (S->Completion) Completions.Emplace(MoveTemp(S->Completion), FString());
			}
		}
		Ready(R.SessionId, *S);
	}
	// One admission per owner per round, bounded visits even for stale/failed entries.
	const int32 Visits = FMath::Min(ReadyOwners.Num(), 8);
	for (int32 Visit = 0; Visit < Visits; ++Visit)
	{
		FString Id; if (!ReadyOwners.TryPopFirst(Id)) break;
		auto* Found = States.Find(Id); if (!Found) continue;
		auto& S = *Found; S.bReadyQueued = false;
		if (!S.Error.IsEmpty() || S.bPaused || S.BarrierSequence) continue;
		const auto Fail = [&](const FString& Message)
		{ S.Error = Message; Changed.Add(Id); if (S.Completion) Completions.Emplace(MoveTemp(S.Completion), Message); };
		const auto Admit = [&](ENeoStackHistoryWriteKind Kind, int32 Index, uint64 Revision)
		{
			auto P = MakeShared<FNeoStackHistoryWrite, ESPMode::ThreadSafe>();
			P->SessionId = Id; P->Metadata = S.Metadata; P->StoreGeneration = Lifetime;
			P->Kind = Kind; P->Revision = Revision; P->MessageIndex = Index;
			P->ProducerOwner = S.Owner; P->bHasInitialBaseline = S.bHasInitialBaseline;
			P->bRequireInitiallyMissing = !S.bHasInitialBaseline;
			P->InitialStoreGeneration = S.InitialStoreGeneration; P->InitialMutationRevision = S.InitialMutationRevision;
			P->InitialBaselineState = S.InitialBaselineState;
			if (Kind != ENeoStackHistoryWriteKind::ResetOwnership) P->ProviderBinding = S.ProviderBinding;
			if (Kind == ENeoStackHistoryWriteKind::Row)
			{
				FACPChatMessage Message;
				if (!Snapshot(Id, Index, Message)) { Fail(TEXT("A dirty history row changed identity before it could be saved. Reload this chat before retrying.")); return false; }
				P->Messages.Add(MoveTemp(Message));
			}
			if (MeasureNeoStackHistoryWrite(*P) > 8 * 1024 * 1024)
			{ Fail(TEXT("This history row exceeds the save budget. Its unsaved content remains in this open chat.")); return false; }
			uint64 Sequence = 0; const auto Result = Writer.Enqueue(P, Sequence);
			if (Result == ENeoStackHistoryAdmission::Full) { Ready(Id, S); return false; }
			if (Result != ENeoStackHistoryAdmission::Accepted) { Fail(TEXT("History storage did not accept this row. Keep this chat open and retry.")); return false; }
			if (Kind != ENeoStackHistoryWriteKind::ResetOwnership) S.ProviderBinding.Reset();
			if (Kind == ENeoStackHistoryWriteKind::Row) S.SubmittedRows.Add(Index, Revision);
			else S.BarrierSequence = Sequence;
			return true;
		};
		if (S.bResetToken)
		{ if (Admit(ENeoStackHistoryWriteKind::ResetOwnership, INDEX_NONE, ++NextRevision)) S.bResetToken = false; continue; }
		if (S.ClearRevision)
		{ if (Admit(ENeoStackHistoryWriteKind::Replace, INDEX_NONE, S.ClearRevision)) { S.ClearRevision = 0; S.bMetadataDirty = false; } continue; }
		if (!S.DirtyOrder.IsEmpty())
		{
			const int32 Index = S.DirtyOrder[0];
			if (S.SubmittedRows.Contains(Index)) continue; // its receipt schedules this owner again
			if (Admit(ENeoStackHistoryWriteKind::Row, Index, S.DirtyRows.FindChecked(Index)))
			{ S.DirtyOrder.PopFirst(); S.DirtyRows.Remove(Index); S.bMetadataDirty = false; Ready(Id, S); }
			continue;
		}
		if (S.SubmittedRows.IsEmpty() && (S.bMetadataDirty || S.bBarrierRequested))
		{
			if (Admit(ENeoStackHistoryWriteKind::Checkpoint, INDEX_NONE, S.MetadataRevision))
			{ S.bMetadataDirty = false; S.bClientCheckpoint = S.bBarrierRequested; S.bPaused = S.bClientCheckpoint; }
		}
	}
	for (auto& Completion : Completions) Completion.Key(Completion.Value.IsEmpty(), Completion.Value);
}
void FNeoStackHistoryProducer::BeginShutdownDrain()
{
	check(IsInGameThread());
	for (auto& Pair : States) { Pair.Value.Completion = {}; Pair.Value.bPaused = false; Pair.Value.bBarrierRequested = false; Ready(Pair.Key, Pair.Value); }
}
bool FNeoStackHistoryProducer::Shutdown(FTimespan Timeout)
{
	check(IsInGameThread()); const double Deadline = FPlatformTime::Seconds() + Timeout.GetTotalSeconds();
	BeginShutdownDrain();
	while (HasWork() && FPlatformTime::Seconds() < Deadline)
	{ Pump(); FPlatformProcess::SleepNoStats(0.001f); }
	Pump(); Writer.StopAdmission();
	// Callbacks contain this. Once admitted work is sealed, join outside all manager
	// and store locks before destroying it, even if the grace deadline was exceeded.
	const bool Drained = Writer.Drain(FTimespan::MaxValue());
	Pump();
	bool Failed = !Drained || HasWork(); for (const auto& Pair : States) Failed |= !Pair.Value.Error.IsEmpty();
	bStopped = true; return !Failed;
}
