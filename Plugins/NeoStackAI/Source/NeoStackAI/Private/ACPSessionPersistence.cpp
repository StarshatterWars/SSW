// Copyright 2026 Betide Studio. All Rights Reserved.
#include "ACPSessionManager.h"
#include "Chat/ChatHistoryProducer.h"
#include "NeoStackAIModule.h"
#include "Async/Async.h"
#include "AgentRuntime/PromptImagePersistence.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformProcess.h"

void FACPSessionManager::EnsureHistoryProducerLocked()
{
	check(IsInGameThread());
	if (!HistoryProducer) HistoryProducer = MakeUnique<FNeoStackHistoryProducer>([this](const FString& Id, int32 Index, FACPChatMessage& Out)
	{
		FScopeLock Lock(&SessionLock); const auto* Session = ActiveSessions.Find(Id);
		if (!Session || !Session->Messages.IsValidIndex(Index)) return false;
		Out = Session->Messages[Index]; return true;
	});
}
void FACPSessionManager::ScheduleHistoryPersistenceLocked()
{
	if (HistoryPersistenceTicker.IsValid() || bHistoryPersistenceStopped || bFixtureWithoutStorage) return;
	HistoryPersistenceTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
	{
		PumpHistoryPersistence();
		if ((HistoryProducer && HistoryProducer->HasWork()) || !PendingHistoryCloses.IsEmpty()) return true;
		HistoryPersistenceTicker.Reset(); return false;
	}), 0.25f);
}
void FACPSessionManager::PumpHistoryPersistence()
{
	check(IsInGameThread()); if (bHistoryPersistenceStopped) return;
	TSet<FString> Notices = MoveTemp(PendingPersistenceNotices); PendingPersistenceNotices.Reset();
	for (const FString& Id : Notices) OnSessionPersistenceChanged.Broadcast(Id);
	if (!HistoryProducer) return;
	{
		FScopeLock Lock(&SessionLock);
		// Runtime stop is issued immediately after close admission by the caller.
		// Seal its latest tail on the next producer tick, not in the UI callback.
		for (const auto& Id : ClosingSessions)
		{
			auto* Session = ActiveSessions.Find(Id); if (!Session || Session->bIsLoadingHistory) continue;
			const int32 Index = Session->CurrentStreamingMessageIndex;
			if (Session->Messages.IsValidIndex(Index))
			{
				auto& Tail = Session->Messages[Index]; Tail.bIsStreaming = false;
				for (auto& Block : Tail.ContentBlocks) Block.bIsStreaming = false;
				Session->CurrentStreamingMessageIndex = INDEX_NONE;
				HistoryProducer->Dirty(Session->Metadata, Index); QueueMessageChange(Id, Index, INDEX_NONE, 0, true);
				QueueReadyAssistantImagesLocked(Id, Index);
			}
		}
	}
	HistoryProducer->Pump(); // snapshots reacquire SessionLock; callbacks hold no lock
	HistoryProducer->TakeChanged(Notices);
	for (const FString& Id : Notices) OnSessionPersistenceChanged.Broadcast(Id);
	{
		FScopeLock Lock(&SessionLock);
		for (auto SessionIt = DeferredHistoryImageRows.CreateIterator(); SessionIt; ++SessionIt)
		{
			auto* Session = ActiveSessions.Find(SessionIt.Key());
			if (!Session) { SessionIt.RemoveCurrent(); continue; }
			for (auto RowIt = SessionIt.Value().CreateIterator(); RowIt; ++RowIt)
			{
				const int32 Index = *RowIt;
				if (HistoryProducer->HasPendingRow(SessionIt.Key(), Index)) continue;
				if (Session->Messages.IsValidIndex(Index) && !Session->bIsLoadingHistory)
				{
					auto& Message = Session->Messages[Index];
					for (int32 Part = 0; Part < Message.ContentBlocks.Num(); ++Part)
						for (auto& Image : Message.ContentBlocks[Part].ToolResultImages)
							if (Image.CapturedBase64 && Image.SaveState == EACPUserImageSaveState::NotRequested)
								QueueUserImageSaveLocked(SessionIt.Key(), Index, Message.MessageId, Image, Part);
				}
				RowIt.RemoveCurrent();
			}
			if (SessionIt.Value().IsEmpty()) SessionIt.RemoveCurrent();
		}
	}
	TArray<FString> Completed;
	for (const auto& Pair : PendingHistoryCloses)
	{
		const FString& Id = Pair.Key;
		bool Waiting = false;
		FString Error;
		{
			FScopeLock Lock(&SessionLock);
			const auto* Failed = FailedHistoryImages.Find(Id);
			if (Failed && !Failed->IsEmpty()) Error = TEXT("An accepted image could not be saved. This chat remains open; retry the image before closing.");
			Waiting = DeferredHistoryImageRows.Contains(Id)
				|| PendingImageWrites.ContainsByPredicate([&](const FPendingImageWrite& Item) { return Item.SessionId == Id; })
				|| DeferredAssistantImages.ContainsByPredicate([&](const FDeferredAssistantImage& Item) { return Item.Identity.SessionId == Id; });
		}
		// Capture completion may have dirtied its row after the checkpoint.
		// Unpause/reseal first so the sidecar is not waiting on a paused row.
		if (!HistoryProducer->IsSettled(Id)) { Completed.Add(Id); continue; }
		if (Waiting && Error.IsEmpty() && FPlatformTime::Seconds() < Pair.Value.Deadline) continue;
		if (Waiting && Error.IsEmpty()) Error = TEXT("Saving accepted images took too long. This chat remains open; retry when image processing finishes.");
		Completed.Add(Id);
	}
	for (const FString& Id : Completed)
	{
		auto Pending = MoveTemp(PendingHistoryCloses.FindChecked(Id)); PendingHistoryCloses.Remove(Id);
		FString Error;
		{
			FScopeLock Lock(&SessionLock);
			const auto* Failed = FailedHistoryImages.Find(Id);
			if (Failed && !Failed->IsEmpty()) Error = TEXT("An accepted image could not be saved. Retry the image before closing this chat.");
			else if (FPlatformTime::Seconds() >= Pending.Deadline) Error = TEXT("Saving accepted images took too long. This chat remains open.");
		}
		if (!Error.IsEmpty())
		{
			{ FScopeLock Lock(&SessionLock); ClosingSessions.Remove(Id); }
			ReleasePersistenceBarrier(Id, false);
			if (Pending.Completion) Pending.Completion(false, Error);
			continue;
		}
		if (!HistoryProducer->IsSettled(Id))
		{
			ReleasePersistenceBarrier(Id, false);
			{ FScopeLock Lock(&SessionLock); ClosingSessions.Remove(Id); }
			const auto Shared = MakeShared<TFunction<void(bool, const FString&)>>(MoveTemp(Pending.Completion));
			if (!RequestCloseSession(Id, [Shared](bool Ok, const FString& Message) { if (*Shared) (*Shared)(Ok, Message); }, Error))
				if (*Shared) (*Shared)(false, Error);
			continue;
		}
		const bool Closed = CloseSession(Id);
		if (Pending.Completion) Pending.Completion(Closed, Closed ? FString() : TEXT("The latest history remains unsaved. This chat remains open."));
	}

}
bool FACPSessionManager::IsSessionClosing(const FString& Id) const
{ FScopeLock Lock(&SessionLock); return ClosingSessions.Contains(Id); }
bool FACPSessionManager::IsSessionPersistenceBusy(const FString& Id) const
{ FScopeLock Lock(&SessionLock); return ClosingSessions.Contains(Id) || PersistenceBarrierSessions.Contains(Id) || SessionMutationReservations.Contains(Id); }
FString FACPSessionManager::GetSessionPersistenceError(const FString& Id) const
{ FScopeLock Lock(&SessionLock); return HistoryProducer ? HistoryProducer->GetError(Id) : FString(); }
bool FACPSessionManager::RetrySessionPersistence(const FString& Id)
{
	check(IsInGameThread()); FScopeLock Lock(&SessionLock);
	if (!HistoryProducer || bHistoryPersistenceStopped || !ActiveSessions.Contains(Id) || HistoryProducer->GetError(Id).IsEmpty()) return false;
	HistoryProducer->Retry(Id); ScheduleHistoryPersistenceLocked(); return true;
}
bool FACPSessionManager::QueueProviderBinding(const FString& Id, const FString& ProviderId, const FString& Transport,
	const FString& AgentConfigId, const FString& ResumeCursorJson, const FString& RuntimePayloadJson, const FString& Status)
{
	check(IsInGameThread()); FScopeLock Lock(&SessionLock);
	const auto* Session = ActiveSessions.Find(Id);
	if (!Session || bHistoryPersistenceStopped) return false;
	EnsureHistoryProducerLocked();
	FNeoStackHistoryProviderBinding Binding;
	Binding.ProviderId = ProviderId; Binding.Transport = Transport; Binding.AgentConfigId = AgentConfigId;
	Binding.ResumeCursorJson = ResumeCursorJson; Binding.RuntimePayloadJson = RuntimePayloadJson; Binding.Status = Status;
	HistoryProducer->SetProviderBinding(Session->Metadata, MoveTemp(Binding));
	ScheduleHistoryPersistenceLocked(); return true;
}
bool FACPSessionManager::BeginSessionMutation(const FString& Id, FString& Error)
{
	check(IsInGameThread()); FScopeLock Lock(&SessionLock); Error.Reset();
	if (Id.IsEmpty() || bHistoryPersistenceStopped || ClosingSessions.Contains(Id) || PersistenceBarrierSessions.Contains(Id) || SessionMutationReservations.Contains(Id))
	{ Error = TEXT("This chat is already finishing another action."); return false; }
	SessionMutationReservations.Add(Id); PendingPersistenceNotices.Add(Id); ScheduleHistoryPersistenceLocked(); return true;
}
void FACPSessionManager::EndSessionMutation(const FString& Id)
{ check(IsInGameThread()); FScopeLock Lock(&SessionLock); SessionMutationReservations.Remove(Id); PendingPersistenceNotices.Add(Id); ScheduleHistoryPersistenceLocked(); }
bool FACPSessionManager::RequestPersistenceBarrier(const FString& Id, TFunction<void(bool, const FString&)> Completion, FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	FScopeLock Lock(&SessionLock); const auto* Session = ActiveSessions.Find(Id);
	if (!Session || bHistoryPersistenceStopped) { Error = TEXT("This chat is unavailable or storage is shutting down."); return false; }
	EnsureHistoryProducerLocked();
	if (!HistoryProducer->Barrier(Session->Metadata, MoveTemp(Completion), Error)) return false;
	PersistenceBarrierSessions.Add(Id); PendingPersistenceNotices.Add(Id);
	ScheduleHistoryPersistenceLocked(); return true;
}
void FACPSessionManager::ReleasePersistenceBarrier(const FString& Id, bool bStoreChanged)
{
	check(IsInGameThread()); FScopeLock Lock(&SessionLock);
	PersistenceBarrierSessions.Remove(Id); PendingPersistenceNotices.Add(Id);
	if (!HistoryProducer || bHistoryPersistenceStopped) return;
	if (const auto* Session = ActiveSessions.Find(Id); Session && bStoreChanged && !Session->bIsLoadingHistory)
		HistoryProducer->Dirty(Session->Metadata, INDEX_NONE);
	HistoryProducer->ReleaseBarrier(Id, bStoreChanged); ScheduleHistoryPersistenceLocked();
}
bool FACPSessionManager::RequestCloseSession(const FString& Id, TFunction<void(bool, const FString&)> Completion, FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	{
		FScopeLock Lock(&SessionLock);
		if (!ActiveSessions.Contains(Id) || ClosingSessions.Contains(Id) || SessionMutationReservations.Contains(Id) || PersistenceBarrierSessions.Contains(Id)) { Error = TEXT("This chat is already closed or is being saved."); return false; }
		ClosingSessions.Add(Id);
	}
	const bool Accepted = RequestPersistenceBarrier(Id, [this, Id, Completion = MoveTemp(Completion)](bool Ok, const FString& SaveError) mutable
	{
		if (!Ok)
		{
			{ FScopeLock Lock(&SessionLock); ClosingSessions.Remove(Id); }
			ReleasePersistenceBarrier(Id, false); if (Completion) Completion(false, SaveError); return;
		}
		if (HistoryProducer && !HistoryProducer->IsSettled(Id))
		{
			// Late accepted provider output arrived while the checkpoint was in flight.
			ReleasePersistenceBarrier(Id, false);
			{ FScopeLock Lock(&SessionLock); ClosingSessions.Remove(Id); }
			const auto SharedCompletion = MakeShared<TFunction<void(bool, const FString&)>>(MoveTemp(Completion)); FString RetryError;
			if (!RequestCloseSession(Id, [SharedCompletion](bool Success, const FString& Message) { if (*SharedCompletion) (*SharedCompletion)(Success, Message); }, RetryError))
				if (*SharedCompletion) (*SharedCompletion)(false, RetryError);
			return;
		}
		// A durable row/checkpoint does not imply accepted image sidecars have
		// published. The manager pump stages those first and owns final retirement.
		FPendingHistoryClose Pending;
		Pending.Completion = MoveTemp(Completion);
		Pending.Deadline = FPlatformTime::Seconds() + 30.0;
		PendingHistoryCloses.Add(Id, MoveTemp(Pending));
	}, Error);
	if (!Accepted) { FScopeLock Lock(&SessionLock); ClosingSessions.Remove(Id); }
	return Accepted;
}
bool FACPSessionManager::CompletePersistenceDeletion(const FString& Id, FString& Error)
{
	check(IsInGameThread()); Error.Reset();
	{
		FScopeLock Lock(&SessionLock);
		if (HistoryProducer && !HistoryProducer->DiscardDeleted(Id)) { Error = TEXT("This chat still has history work in progress."); return false; }
	}
	return CloseSession(Id);
}
bool FACPSessionManager::PollHistoryImagePersistence()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (ImagePersistencePollForTest) return ImagePersistencePollForTest();
#endif
	return bOwnsPromptImageService && NeoStackPromptImages::PollPersistence();
}

bool FACPSessionManager::ShutdownPersistence()
{
	check(IsInGameThread());
	if (HistoryPersistenceTicker.IsValid()) { FTSTicker::RemoveTicker(HistoryPersistenceTicker); HistoryPersistenceTicker.Reset(); }
	if (bHistoryPersistenceStopped) return true;
	// Publishers are stopped by module shutdown before this call. Seal all tails.
	{ FScopeLock Lock(&SessionLock); for (const auto& Pair : ActiveSessions) ClosingSessions.Add(Pair.Key); }
	// Publishers/background mutation jobs have stopped. Drain both pipelines
	// together: capture completion can dirty a row; its commit admits a sidecar.
	PendingHistoryCloses.Reset();
	if (HistoryProducer) HistoryProducer->BeginShutdownDrain();
	const double Deadline = FPlatformTime::Seconds() + 30.0;
	bool ImagesPending = false;
	do
	{
		ImagesPending = PollHistoryImagePersistence();
		PumpHistoryPersistence();
		if ((!HistoryProducer || !HistoryProducer->HasWork()) && !ImagesPending && DeferredHistoryImageRows.IsEmpty()) break;
		FPlatformProcess::SleepNoStats(0.001f);
	} while (FPlatformTime::Seconds() < Deadline);
	bool Saved = !ImagesPending && DeferredHistoryImageRows.IsEmpty();
	if (HistoryProducer) Saved &= HistoryProducer->Shutdown(FTimespan::Zero());
	for (const auto& Pair : FailedHistoryImages) Saved &= Pair.Value.IsEmpty();
	bHistoryPersistenceStopped = true;
	if (HistoryPersistenceTicker.IsValid()) { FTSTicker::RemoveTicker(HistoryPersistenceTicker); HistoryPersistenceTicker.Reset(); }
	if (!Saved) UE_LOG(LogNeoStackAI, Error, TEXT("History shutdown completed with unsaved rows; persistence failures were retained and were not reported as saved."));
	return Saved;
}
