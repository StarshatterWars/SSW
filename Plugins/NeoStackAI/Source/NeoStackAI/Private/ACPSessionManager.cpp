// Copyright 2026 Betide Studio. All Rights Reserved.

#include "ACPSessionManager.h"
#include "AgentRuntime/PromptPresentation.h"
#include "AgentRuntime/PromptImageCapture.h"
#include "AgentRuntime/PromptImagePersistence.h"
#include "Chat/ChatStore.h"
#include "Chat/ChatHistoryProducer.h"
#include "NeoStackAIModule.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/PlatformTime.h"

FACPSessionManager& FACPSessionManager::Get()
{
	static FACPSessionManager Instance;
	return Instance;
}

FACPSessionManager::FACPSessionManager(bool bLoadTitles)
	: bFixtureWithoutStorage(!bLoadTitles), bOwnsPromptImageService(bLoadTitles)
{
	if (bLoadTitles) LoadCustomTitles();
}

FACPSessionManager::~FACPSessionManager()
{
	if (HistoryProducer && !bHistoryPersistenceStopped) ShutdownPersistence();
	if (HistoryPersistenceTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(HistoryPersistenceTicker);
	for (auto& Item : DeferredAssistantImages) Item.Eligibility->Store(false);
	if (MessageChangeTicker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(MessageChangeTicker);
}

#if WITH_DEV_AUTOMATION_TESTS
TSharedRef<FACPSessionManager, ESPMode::ThreadSafe> FACPSessionManager::CreateWithoutStorageForTest()
{
	check(IsInGameThread());
	return TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe>(new FACPSessionManager(false),
		[](FACPSessionManager* Instance) { delete Instance; }).ToSharedRef();
}

bool FACPSessionManager::SeedSessionForTest(const FString& SessionId, TArray<FACPChatMessage>&& Messages)
{
	check(IsInGameThread());
	if (!bFixtureWithoutStorage || SessionId.IsEmpty() || SessionId.Len() > 128
		|| Messages.IsEmpty() || Messages.Num() > 200) return false;
	FScopeLock Lock(&SessionLock);
	if (!ActiveSessions.IsEmpty()) return false;
	TSet<FGuid> Ids;
	for (const auto& Message : Messages)
	{
		if (!Message.MessageId.IsValid() || Ids.Contains(Message.MessageId)
			|| Message.ContentBlocks.IsEmpty() || Message.ContentBlocks.Num() > 32) return false;
		Ids.Add(Message.MessageId);
	}
	FACPActiveSession Session;
	Session.Metadata.SessionId = SessionId;
	Session.Metadata.Title = TEXT("Isolated matched chat fixture");
	Session.Metadata.MessageCount = Messages.Num();
	Session.bIsConnected = true;
	Session.Messages = MoveTemp(Messages);
	ActiveSessions.Add(SessionId, MoveTemp(Session));
	InitializeSnapshotSession(SessionId);
	for (int32 Index = 0; Index < ActiveSessions.FindChecked(SessionId).Messages.Num(); ++Index)
		QueueMessageChange(SessionId, Index);
	return true;
}

bool FACPSessionManager::BeginMessageWithoutStorageForTest(const FString& SessionId, int32 MessageIndex)
{
	check(IsInGameThread());
	if (!bFixtureWithoutStorage) return false;
	FScopeLock Lock(&SessionLock);
	auto* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex)) return false;
	auto& Message = Session->Messages[MessageIndex];
	if (Message.Role != EACPMessageRole::Assistant || Message.ContentBlocks.IsEmpty()
		|| Message.ContentBlocks.Last().Type != EACPContentBlockType::Text) return false;
	Message.bIsStreaming = true;
	Message.ContentBlocks.Last().bIsStreaming = true;
	Session->CurrentStreamingMessageIndex = MessageIndex;
	QueueMessageChange(SessionId, MessageIndex);
	return true;
}

bool FACPSessionManager::FinishMessageWithoutStorageForTest(const FString& SessionId, int32 MessageIndex)
{
	check(IsInGameThread());
	if (!bFixtureWithoutStorage) return false;
	FScopeLock Lock(&SessionLock);
	auto* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex)) return false;
	auto& Message = Session->Messages[MessageIndex];
	Message.bIsStreaming = false;
	for (auto& Block : Message.ContentBlocks) Block.bIsStreaming = false;
	Session->CurrentStreamingMessageIndex = INDEX_NONE;
	QueueMessageChange(SessionId, MessageIndex);
	return true;
}
#endif

// ── Title generation ─────────────────────────────────────────────────

static FString GenerateTitleFromMessage(const FString& Message)
{
	FString Title = Message.Left(73); // 73 chars fits sidebar width at default font size without ellipsis overlap
	Title.ReplaceInline(TEXT("\n"), TEXT(" "));
	Title.ReplaceInline(TEXT("\r"), TEXT(""));
	Title.TrimStartAndEndInline();

	if (Title.Len() < Message.Len())
	{
		Title += TEXT("...");
	}

	return Title;
}

void FACPSessionManager::PersistSessionSnapshot(FACPActiveSession& Session, bool bIncludeMessages)
{
	if (bFixtureWithoutStorage || Session.bIsLoadingHistory || bHistoryPersistenceStopped) return;
	EnsureHistoryProducerLocked();
	if (bIncludeMessages && Session.Messages.IsEmpty()) HistoryProducer->Clear(Session.Metadata);
	else
	{
		HistoryProducer->Dirty(Session.Metadata, INDEX_NONE);
		if (bIncludeMessages) for (int32 Index = 0; Index < Session.Messages.Num(); ++Index) HistoryProducer->Dirty(Session.Metadata, Index);
	}
	ScheduleHistoryPersistenceLocked();
}
void FACPSessionManager::PersistMessageDelta(FACPActiveSession& Session, int32 MessageIndex)
{
	if (bFixtureWithoutStorage || Session.bIsLoadingHistory || bHistoryPersistenceStopped) return;
	EnsureHistoryProducerLocked(); HistoryProducer->Dirty(Session.Metadata, MessageIndex); ScheduleHistoryPersistenceLocked();
}

// ── Session Lifecycle ────────────────────────────────────────────────

FString FACPSessionManager::CreateSession(const FString& AgentName, const FString& ModelId)
{
	FScopeLock Lock(&SessionLock);

	FString SessionId = FGuid::NewGuid().ToString();

	FACPActiveSession NewSession;
	NewSession.Metadata.SessionId = SessionId;
	NewSession.Metadata.AgentName = AgentName;
	NewSession.Metadata.Title = TEXT("New conversation");
	NewSession.Metadata.CreatedAt = FDateTime::Now();
	NewSession.Metadata.LastModifiedAt = NewSession.Metadata.CreatedAt;
	NewSession.Metadata.MessageCount = 0;
	NewSession.Metadata.ModelId = ModelId;
	NewSession.bIsConnected = false;

	ActiveSessions.Add(SessionId, NewSession);
	InitializeSnapshotSession(SessionId);
	PersistSessionSnapshot(NewSession, true);

	UE_LOG(LogNeoStackAI, Log, TEXT("ACPSessionManager: Created session %s for agent %s"), *SessionId, *AgentName);

	AsyncTask(ENamedThreads::GameThread, [this, SessionId, Metadata = NewSession.Metadata]() {
		OnSessionCreated.Broadcast(SessionId, Metadata);
		BroadcastActiveSessionsChanged();
	});

	return SessionId;
}

bool FACPSessionManager::CloseSession(const FString& SessionId)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session)
	{
		return false;
	}

	// Legacy immediate callers may retire only an already committed owner.
	if (HistoryProducer && !HistoryProducer->IsSettled(SessionId)) return false;
	if (HistoryProducer) HistoryProducer->Retire(SessionId);
	ClosingSessions.Remove(SessionId); PersistenceBarrierSessions.Remove(SessionId); DeferredHistoryImageRows.Remove(SessionId);
	InvalidateImagePersistence(SessionId);
	RetireAssistantImagesLocked(SessionId);
	ActiveSessions.Remove(SessionId);
	MessageRevisions.Remove(SessionId);
	AppendHistories.Remove(SessionId);
	SnapshotSessions.Remove(SessionId);
	PendingMessageChanges.Remove(SessionId);

	if (CurrentSessionId == SessionId)
	{
		CurrentSessionId.Empty();

		if (auto It = ActiveSessions.CreateConstIterator(); It)
		{
			CurrentSessionId = It.Key();
		}
	}

	UE_LOG(LogNeoStackAI, Log, TEXT("ACPSessionManager: Closed session %s"), *SessionId);

	AsyncTask(ENamedThreads::GameThread, [this, SessionId]() {
		OnSessionClosed.Broadcast(SessionId);
		BroadcastActiveSessionsChanged();
	});

	return true;
}

bool FACPSessionManager::ResumeSession(const FString& SessionId, FString* OutError)
{
	return ResumeSessionFromStore(SessionId, FNeoStackChatStore::Get(), OutError);
}

bool FACPSessionManager::ResumeSessionFromStore(const FString& SessionId, FNeoStackChatStore& Store, FString* OutError)
{
	FScopeLock Lock(&SessionLock);
	if (OutError) OutError->Reset();
	if (SessionMutationReservations.Contains(SessionId) || ClosingSessions.Contains(SessionId) || PersistenceBarrierSessions.Contains(SessionId))
	{ if (OutError) *OutError = TEXT("This chat is finishing another action. Try again when it completes."); return false; }

	if (ActiveSessions.Contains(SessionId))
	{
		return SwitchToSession(SessionId);
	}

	FACPActiveSession Active;
	FNeoStackStoredHistoryBaseline Baseline;
	FString ReadError;
	if (!Store.LoadSessionForProducer(SessionId, Active.Metadata, Active.Messages, Baseline, ReadError))
	{
		if (OutError) *OutError = ReadError;
		return false;
	}
	Active.Metadata.MessageCount = Active.Messages.Num();
	// SQLite is authoritative for native renames. Legacy custom_titles.json
	// remains a fallback; never let an old alias overwrite a newer stored title.
	if (Active.Metadata.bHasCustomTitle)
	{
		PersistedCustomTitles.Add(SessionId, Active.Metadata.Title);
		if (!Active.Metadata.AgentSessionId.IsEmpty())
			PersistedCustomTitles.Add(Active.Metadata.AgentSessionId, Active.Metadata.Title);
	}
	Active.bIsConnected = false;
	Active.bIsLoadingHistory = true;

	if (!bFixtureWithoutStorage)
	{
		EnsureHistoryProducerLocked();
		HistoryProducer->AdoptLoaded(Active.Metadata, Baseline);
	}
	ActiveSessions.Add(SessionId, Active);
	InitializeSnapshotSession(SessionId);
	// Loading cached rows is not a mutation. A completed runtime replay checks
	// and repairs a missing/incomplete projection before enabling continuation.

	UE_LOG(LogNeoStackAI, Log, TEXT("ACPSessionManager: Resuming session %s (loading history from agent)"), *SessionId);

	AsyncTask(ENamedThreads::GameThread, [this, SessionId, Metadata = Active.Metadata]() {
		OnSessionCreated.Broadcast(SessionId, Metadata);
		BroadcastActiveSessionsChanged();
	});

	return SwitchToSession(SessionId);
}

bool FACPSessionManager::SwitchToSession(const FString& SessionId)
{
	FScopeLock Lock(&SessionLock);

	if (!ActiveSessions.Contains(SessionId))
	{
		return false;
	}

	if (CurrentSessionId == SessionId)
	{
		return true;
	}

	FString OldSessionId = CurrentSessionId;
	CurrentSessionId = SessionId;

	UE_LOG(LogNeoStackAI, Verbose, TEXT("ACPSessionManager: Switched from session %s to %s"), *OldSessionId, *SessionId);

	AsyncTask(ENamedThreads::GameThread, [this, OldSessionId, SessionId]() {
		OnSessionSwitched.Broadcast(OldSessionId, SessionId);
	});

	return true;
}

// ── Session Access ───────────────────────────────────────────────────

FACPActiveSession* FACPSessionManager::GetActiveSession(const FString& SessionId)
{
	FScopeLock Lock(&SessionLock);
	return ActiveSessions.Find(SessionId);
}

const FACPActiveSession* FACPSessionManager::GetActiveSession(const FString& SessionId) const
{
	FScopeLock Lock(&SessionLock);
	return ActiveSessions.Find(SessionId);
}

FACPActiveSession* FACPSessionManager::GetCurrentSession()
{
	if (CurrentSessionId.IsEmpty())
	{
		return nullptr;
	}
	return GetActiveSession(CurrentSessionId);
}

TArray<FString> FACPSessionManager::GetActiveSessionIds() const
{
	FScopeLock Lock(&SessionLock);
	TArray<FString> Ids;
	ActiveSessions.GetKeys(Ids);
	return Ids;
}

int32 FACPSessionManager::GetActiveSessionCount() const
{
	FScopeLock Lock(&SessionLock);
	return ActiveSessions.Num();
}

int32 FACPSessionManager::GetSessionMessageCount(const FString& SessionId) const
{
	FScopeLock Lock(&SessionLock);
	const FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	return Session ? Session->Messages.Num() : 0;
}

uint64 FACPSessionManager::GetSessionMessageRevision(const FString& SessionId, int32 MessageIndex) const
{
	FScopeLock Lock(&SessionLock);
	const TArray<uint64>* Revisions = MessageRevisions.Find(SessionId);
	return Revisions && Revisions->IsValidIndex(MessageIndex) ? (*Revisions)[MessageIndex] : 0;
}

bool FACPSessionManager::TryGetSessionMessage(const FString& SessionId, int32 MessageIndex, FACPChatMessage& OutMessage, uint64* OutRevision) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_ReadMessage);
	FScopeLock Lock(&SessionLock);
	if (OutRevision) *OutRevision = 0;
	const FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex)) return false;
	OutMessage = Session->Messages[MessageIndex];
	const TArray<uint64>* Revisions = MessageRevisions.Find(SessionId);
	if (OutRevision && Revisions && Revisions->IsValidIndex(MessageIndex)) *OutRevision = (*Revisions)[MessageIndex];
	return true;
}

bool FACPSessionManager::TryGetSessionMessageAppend(const FString& SessionId, int32 MessageIndex,
	const FACPMessageAppendCursor& Cursor, FACPMessageAppend& OutAppend) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_ReadMessageAppend);
	FScopeLock Lock(&SessionLock);
	OutAppend = FACPMessageAppend();
	const auto* Session = ActiveSessions.Find(SessionId);
	const auto* History = AppendHistories.Find(SessionId);
	const auto* Revisions = MessageRevisions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex) || !History || !Revisions
		|| !Revisions->IsValidIndex(MessageIndex) || History->Points.Num() < 2
		|| History->MessageIndex != MessageIndex || History->MessageId != Cursor.MessageId
		|| History->PartIndex != Cursor.PartIndex || Cursor.Revision == 0
		|| History->Points.Last().Revision != (*Revisions)[MessageIndex]
		|| Cursor.Revision >= History->Points.Last().Revision) return false;
	const auto* Point = History->Points.FindByPredicate([&](const FAppendPoint& Entry) { return Entry.Revision == Cursor.Revision; });
	if (!Point || Point->Characters != Cursor.SourceCharacters) return false;
	const auto& Message = Session->Messages[MessageIndex];
	if (Message.MessageId != Cursor.MessageId || Cursor.PartIndex != Message.ContentBlocks.Num() - 1
		|| !Message.ContentBlocks.IsValidIndex(Cursor.PartIndex)) return false;
	const auto& Part = Message.ContentBlocks[Cursor.PartIndex];
	const int32 Added = Part.Text.Len() - Point->Characters;
	if (Part.Type != History->Type || !Part.bIsStreaming || Part.Text.Len() != History->Points.Last().Characters
		|| Added <= 0 || Added > MaxMessageAppendCharacters) return false;
	OutAppend.Base = Cursor;
	OutAppend.Revision = History->Points.Last().Revision;
	OutAppend.Type = History->Type;
	OutAppend.Text = Part.Text.Mid(Point->Characters);
	return true;
}

int32 FACPSessionManager::GetSessionMessageRange(const FString& SessionId, int32 StartIndex, int32 MaxCount,
	TArray<FACPChatMessage>& OutMessages, TArray<uint64>* OutRevisions) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_ReadMessageRange);
	FScopeLock Lock(&SessionLock);
	OutMessages.Reset();
	if (OutRevisions) OutRevisions->Reset();
	const FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || MaxCount <= 0 || Session->Messages.IsEmpty()) return INDEX_NONE;
	const int32 First = FMath::Max(0, StartIndex);
	if (!Session->Messages.IsValidIndex(First)) return INDEX_NONE;
	const int32 Count = FMath::Min(FMath::Min(MaxCount, MaxMessageReadCount), Session->Messages.Num() - First);
	OutMessages.Append(Session->Messages.GetData() + First, Count);
	// A cursor must describe this exact snapshot, even if a producer updates
	// the session immediately after the read lock is released.
	if (OutRevisions)
	{
		const auto* Revisions = MessageRevisions.Find(SessionId);
		for (int32 Index = First; Index < First + Count; ++Index)
			OutRevisions->Add(Revisions && Revisions->IsValidIndex(Index) ? (*Revisions)[Index] : 0);
	}
	return First;
}

void FACPSessionManager::InitializeSnapshotSession(const FString& SessionId)
{
	InvalidateImagePersistence(SessionId);
	RetireAssistantImagesLocked(SessionId);
	FSnapshotSessionState State; State.Lifetime = NextSnapshotLifetime++;
	SnapshotSessions.Add(SessionId, MoveTemp(State));
}

bool FACPSessionManager::BeginTranscriptSnapshot(const FString& SessionId, int32 StartIndex, int32 MaxCount,
	FACPTranscriptSnapshotPlan& OutPlan) const
{
	// Clear/allocate owned output before locking; descriptors contain no strings.
	OutPlan = {}; OutPlan.SessionId = SessionId;
	OutPlan.Messages.SetNum(FMath::Clamp(MaxCount, 0, MaxMessageReadCount));
	FScopeLock Lock(&SessionLock);
	const auto* Session = ActiveSessions.Find(SessionId);
	const auto* State = SnapshotSessions.Find(SessionId);
	if (!Session || !State || MaxCount <= 0) { OutPlan.Messages.Reset(); return false; }
	OutPlan.Lifetime = State->Lifetime; OutPlan.Collection = State->Collection;
	OutPlan.Total = Session->Messages.Num();
	OutPlan.First = StartIndex == INDEX_NONE ? FMath::Max(0, OutPlan.Total - OutPlan.Messages.Num())
		: FMath::Clamp(StartIndex, 0, FMath::Max(0, OutPlan.Total - 1));
	const int32 Count = FMath::Min(OutPlan.Messages.Num(), OutPlan.Total - OutPlan.First);
	OutPlan.Messages.SetNum(Count, EAllowShrinking::No);
	const auto* Revisions = MessageRevisions.Find(SessionId);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 SourceIndex = OutPlan.First + Index;
		const auto& Source = Session->Messages[SourceIndex]; auto& Target = OutPlan.Messages[Index];
		Target.MessageId = Source.MessageId; Target.Role = Source.Role; Target.Timestamp = Source.Timestamp;
		Target.bStreaming = Source.bIsStreaming; Target.PartCount = Source.ContentBlocks.Num();
		Target.bStandaloneTextPrompt = Source.bStandaloneTextPrompt && Source.Contexts.IsEmpty() && Source.ProviderText.IsEmpty();
		Target.FinalTextCharacters = Source.ContentBlocks.IsEmpty() ? 0 : Source.ContentBlocks.Last().Text.Len();
		Target.Revision = Revisions && Revisions->IsValidIndex(SourceIndex) ? (*Revisions)[SourceIndex] : 0;
		Target.NonAppendGeneration = State->NonAppendGenerations.IsValidIndex(SourceIndex) ? State->NonAppendGenerations[SourceIndex] : 0;
	}
	return true;
}

bool FACPSessionManager::ValidateSnapshotMessage(const FACPActiveSession& Session, const FSnapshotSessionState& State,
	const FACPTranscriptSnapshotPlan& Plan, int32 Index, bool bRequireUnchangedSources) const
{
	if (State.Lifetime != Plan.Lifetime || State.Collection != Plan.Collection || !Plan.Messages.IsValidIndex(Index)
		|| Plan.First < 0 || Plan.First > Session.Messages.Num() || Index >= Session.Messages.Num() - Plan.First) return false;
	const int32 SourceIndex = Plan.First + Index;
	const auto& Source = Session.Messages[SourceIndex]; const auto& Target = Plan.Messages[Index];
	if (Source.MessageId != Target.MessageId) return false;
	if (!bRequireUnchangedSources) return true;
	const uint64 Generation = State.NonAppendGenerations.IsValidIndex(SourceIndex) ? State.NonAppendGenerations[SourceIndex] : 0;
	return Generation == Target.NonAppendGeneration && Source.ContentBlocks.Num() == Target.PartCount;
}

bool FACPSessionManager::ValidateTranscriptSnapshot(const FACPTranscriptSnapshotPlan& Plan, bool bRequireUnchangedSources) const
{
	FScopeLock Lock(&SessionLock);
	const auto* Session = ActiveSessions.Find(Plan.SessionId); const auto* State = SnapshotSessions.Find(Plan.SessionId);
	if (!Session || !State || State->Lifetime != Plan.Lifetime || State->Collection != Plan.Collection
		|| Plan.Messages.Num() > MaxMessageReadCount) return false;
	for (int32 Index = 0; Index < Plan.Messages.Num(); ++Index)
		if (!ValidateSnapshotMessage(*Session, *State, Plan, Index, bRequireUnchangedSources)) return false;
	return true;
}

EACPTranscriptSnapshotResult FACPSessionManager::ReadTranscriptSnapshotSlice(const FACPTranscriptSnapshotPlan& Plan,
	FACPTranscriptSnapshotCursor& Cursor, FACPTranscriptSnapshotSlice& OutSlice,
	FACPTranscriptSnapshotLockTiming* Timing) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_ReadTranscriptSlice);
	OutSlice.CharacterCount = OutSlice.RecordCount = 0;
	if (Timing) *Timing = {};
	const double WaitStarted = Timing ? FPlatformTime::Seconds() : 0;
	FScopeLock Lock(&SessionLock);
	// Declared after Lock, so every return samples immediately before the actual
	// unlock. HeldSeconds excludes unlock itself and includes instrumentation.
	struct FFinishLockTiming
	{
		FACPTranscriptSnapshotLockTiming* Output;
		double HeldStarted;
		~FFinishLockTiming() { if (Output) Output->HeldSeconds = FPlatformTime::Seconds() - HeldStarted; }
	} FinishTiming{Timing, Timing ? FPlatformTime::Seconds() : 0};
	if (Timing) Timing->WaitSeconds = FinishTiming.HeldStarted - WaitStarted;
	const auto* Session = ActiveSessions.Find(Plan.SessionId); const auto* State = SnapshotSessions.Find(Plan.SessionId);
	if (!Session || !State || State->Lifetime != Plan.Lifetime || State->Collection != Plan.Collection
		|| Plan.Messages.Num() > MaxMessageReadCount || Cursor.Message < 0 || Cursor.Message > Plan.Messages.Num()
		|| Cursor.Part < 0 || Cursor.Field < -1 || Cursor.Field > 5 || Cursor.Offset < 0) return EACPTranscriptSnapshotResult::Obsolete;
	while (Cursor.Message < Plan.Messages.Num() && OutSlice.RecordCount < FACPTranscriptSnapshotSlice::MaxRecords
		&& OutSlice.CharacterCount < FACPTranscriptSnapshotSlice::MaxCharacters)
	{
		if (!ValidateSnapshotMessage(*Session, *State, Plan, Cursor.Message, true)) return EACPTranscriptSnapshotResult::Obsolete;
		const auto& Descriptor = Plan.Messages[Cursor.Message];
		const auto& Message = Session->Messages[Plan.First + Cursor.Message];
		if (Cursor.Part >= FMath::Max(1, Descriptor.PartCount))
		{ ++Cursor.Message; Cursor.Part = 0; Cursor.Field = -1; Cursor.Offset = 0; continue; }
		const FACPContentBlock* Part = Message.ContentBlocks.IsValidIndex(Cursor.Part) ? &Message.ContentBlocks[Cursor.Part] : nullptr;
		if (Cursor.Field == -1)
		{
			auto& Record = OutSlice.Records[OutSlice.RecordCount++]; Record = {};
			Record.Message = Cursor.Message; Record.Part = Cursor.Part; Record.Field = -1;
			Record.Type = Part ? Part->Type : EACPContentBlockType::Text;
			Record.Timestamp = Part ? Part->Timestamp : FDateTime();
			Record.bSuccess = !Part || Part->bToolSuccess; Record.ImageCount = Part ? Part->ToolResultImages.Num() : 0;
			Cursor.Field = 0; continue;
		}
		const FString* Source = nullptr;
		if (Part) switch (Cursor.Field)
		{
		case 0: Source = Part->Type == EACPContentBlockType::ToolCall ? &Part->ToolArguments
			: Part->Type == EACPContentBlockType::ToolResult ? &Part->ToolResultContent
			: Part->Type == EACPContentBlockType::Image ? nullptr : &Part->Text; break;
		case 1: Source = &Part->ToolCallId; break;
		case 2: Source = &Part->ToolName; break;
		case 3: Source = &Part->ToolCallKind; break;
		case 4: Source = &Part->ToolCallStatus; break;
		case 5: Source = &Part->ParentToolCallId; break;
		}
		int32 Length = Source ? Source->Len() : 0;
		if (Source && Cursor.Field == 0 && Cursor.Part == Descriptor.PartCount - 1 && Source == &Part->Text)
		{
			if (Length < Descriptor.FinalTextCharacters) return EACPTranscriptSnapshotResult::Obsolete;
			Length = Descriptor.FinalTextCharacters;
		}
		if (Cursor.Offset > Length) return EACPTranscriptSnapshotResult::Obsolete;
		if (Cursor.Offset < Length)
		{
			const int32 Count = FMath::Min(Length - Cursor.Offset, FACPTranscriptSnapshotSlice::MaxCharacters - OutSlice.CharacterCount);
			auto& Record = OutSlice.Records[OutSlice.RecordCount++]; Record = {};
			Record.Message = Cursor.Message; Record.Part = Cursor.Part; Record.Field = Cursor.Field;
			Record.Offset = OutSlice.CharacterCount; Record.Characters = Count;
			FMemory::Memcpy(OutSlice.Characters + OutSlice.CharacterCount, **Source + Cursor.Offset, Count * sizeof(TCHAR));
			OutSlice.CharacterCount += Count; Cursor.Offset += Count;
		}
		if (Cursor.Offset == Length)
		{
			Cursor.Offset = 0;
			if (++Cursor.Field > 5) { Cursor.Field = -1; ++Cursor.Part; }
		}
	}
	return Cursor.Message == Plan.Messages.Num() ? EACPTranscriptSnapshotResult::Complete : EACPTranscriptSnapshotResult::Pending;
}

bool FACPSessionManager::BeginSessionToolImageRead(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
 int32 PartIndex, int32 ImageIndex, int32 MaxEncodedCharacters, FACPToolImageReadToken& OutToken, FString& Error) const
{
 FText Message;
 const bool Success = BeginSessionToolImageRead(SessionId, MessageIndex, MessageId, PartIndex, ImageIndex, MaxEncodedCharacters, OutToken, Message);
 Error = Message.ToString(); return Success;
}
bool FACPSessionManager::ReadSessionToolImageSlice(const FACPToolImageReadToken& Token, int32 Offset,
 FACPToolImageReadChunk& OutChunk, FString& Error) const
{
 FText Message;
 const bool Success = ReadSessionToolImageSlice(Token, Offset, OutChunk, Message);
 Error = Message.ToString(); return Success;
}

bool FACPSessionManager::BeginSessionToolImageRead(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
	int32 PartIndex, int32 ImageIndex, int32 MaxEncodedCharacters, FACPToolImageReadToken& OutToken, FText& Error) const
{
	OutToken = {}; OutToken.SessionId = SessionId; Error = FText();
	FScopeLock Lock(&SessionLock);
	const auto* Session = ActiveSessions.Find(SessionId); const auto* State = SnapshotSessions.Find(SessionId);
	if (!Session || !State || !Session->Metadata.SessionId.Equals(SessionId, ESearchCase::CaseSensitive)
		|| !Session->Messages.IsValidIndex(MessageIndex) || Session->Messages[MessageIndex].MessageId != MessageId)
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Error6ea6f4b280", "This message is no longer available in the active chat."); return false; }
	const auto& Message = Session->Messages[MessageIndex];
	if (!Message.ContentBlocks.IsValidIndex(PartIndex) || (Message.ContentBlocks[PartIndex].Type != EACPContentBlockType::ToolResult && Message.ContentBlocks[PartIndex].Type != EACPContentBlockType::Image && !(Message.Role == EACPMessageRole::User && Message.ContentBlocks[PartIndex].Type == EACPContentBlockType::Text))
		|| !Message.ContentBlocks[PartIndex].ToolResultImages.IsValidIndex(ImageIndex))
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Error41939e006e", "This recorded image is no longer available."); return false; }
	const auto& Image = Message.ContentBlocks[PartIndex].ToolResultImages[ImageIndex];
	if (!NeoStackPromptImages::MatchesAttachment(Message, Image))
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Errorc995cb7c00", "This image no longer matches its recorded attachment identity."); return false; }
	if (Image.bCapturePending) { Error = NSLOCTEXT("NeoStack.ImageRead", "Error4652d574c6", "This image is still being prepared. Open Images again shortly."); return false; }
	if (!Image.CaptureError.IsEmpty()) { Error = FText::FromString(Image.CaptureError.Left(256)); return false; }
	const FString& Encoded = Image.CapturedBase64 ? *Image.CapturedBase64 : Image.Base64Data;
	if (MaxEncodedCharacters < 0 || Encoded.Len() > MaxEncodedCharacters
		|| Image.MimeType.Len() > 128 || Image.GetRecordedFileName().Len() > 256)
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Error56ec67e3eb", "This image exceeds the bounded preview size."); return false; }
	if (Encoded.IsEmpty() && Image.GetRecordedFileName().IsEmpty())
	{ Error = Image.AttachmentId.IsValid()
		? NSLOCTEXT("NeoStack.ImageRead", "Errord739f5cb60", "The original image bytes are no longer in this chat, and no saved copy is recorded. To use an image again, attach it in a new message.")
		: NSLOCTEXT("NeoStack.ImageRead", "Error6254a9bf00", "This recorded image has no available preview data."); return false; }
	OutToken.MessageIndex = MessageIndex; OutToken.MessageId = MessageId; OutToken.PartIndex = PartIndex; OutToken.ImageIndex = ImageIndex;
	OutToken.Lifetime = State->Lifetime; OutToken.Collection = State->Collection;
	OutToken.NonAppendGeneration = State->NonAppendGenerations.IsValidIndex(MessageIndex) ? State->NonAppendGenerations[MessageIndex] : 0;
	OutToken.EncodedCharacters = Encoded.Len();
	OutToken.Header.MimeType = Image.MimeType; OutToken.Header.StoredFileName = Image.GetRecordedFileName();
	OutToken.Header.MediaId = Image.MediaId; OutToken.Header.AttachmentId = Image.AttachmentId; OutToken.Header.Width = Image.Width; OutToken.Header.Height = Image.Height;
	return true;
}

bool FACPSessionManager::ReadSessionToolImageSlice(const FACPToolImageReadToken& Token, int32 Offset,
	FACPToolImageReadChunk& OutChunk, FText& Error) const
{
	OutChunk.Count = 0; Error = FText();
	FScopeLock Lock(&SessionLock);
	const auto* Session = ActiveSessions.Find(Token.SessionId); const auto* State = SnapshotSessions.Find(Token.SessionId);
	if (!Session || !State || !Session->Metadata.SessionId.Equals(Token.SessionId, ESearchCase::CaseSensitive)
		|| State->Lifetime != Token.Lifetime || State->Collection != Token.Collection
		|| !Session->Messages.IsValidIndex(Token.MessageIndex)
		|| Session->Messages[Token.MessageIndex].MessageId != Token.MessageId)
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Error92529dc1c4", "The chat changed while reading this image. Open the image again."); return false; }
	const uint64 Generation = State->NonAppendGenerations.IsValidIndex(Token.MessageIndex) ? State->NonAppendGenerations[Token.MessageIndex] : 0;
	const auto& Message = Session->Messages[Token.MessageIndex];
	if (Generation != Token.NonAppendGeneration || !Message.ContentBlocks.IsValidIndex(Token.PartIndex)
		|| (Message.ContentBlocks[Token.PartIndex].Type != EACPContentBlockType::ToolResult && Message.ContentBlocks[Token.PartIndex].Type != EACPContentBlockType::Image && !(Message.Role == EACPMessageRole::User && Message.ContentBlocks[Token.PartIndex].Type == EACPContentBlockType::Text))
		|| !Message.ContentBlocks[Token.PartIndex].ToolResultImages.IsValidIndex(Token.ImageIndex))
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Error3617e5ae28", "The tool result changed while reading this image. Open the image again."); return false; }
	const auto& Image = Message.ContentBlocks[Token.PartIndex].ToolResultImages[Token.ImageIndex];
	if (Image.AttachmentId != Token.Header.AttachmentId || Image.MediaId != Token.Header.MediaId || !NeoStackPromptImages::MatchesAttachment(Message, Image))
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Errora92cb3c3c0", "The recorded image identity changed. Open the image again."); return false; }
	const FString& Encoded = Image.CapturedBase64 ? *Image.CapturedBase64 : Image.Base64Data;
	if (Encoded.Len() != Token.EncodedCharacters || Offset < 0 || Offset > Token.EncodedCharacters)
	{ Error = NSLOCTEXT("NeoStack.ImageRead", "Error0ef55b2bbe", "The image data changed while it was being read."); return false; }
	OutChunk.Count = FMath::Min(Token.EncodedCharacters - Offset, FACPTranscriptSnapshotSlice::MaxCharacters);
	if (OutChunk.Count > 0) FMemory::Memcpy(OutChunk.Characters, *Encoded + Offset, OutChunk.Count * sizeof(TCHAR));
	return true;
}

void FACPSessionManager::InvalidateImagePersistence(const FString& SessionId, int32 MessageIndex)
{
	// Called under SessionLock before ordinary persistence can race a worker.
	PendingImageWrites.RemoveAll([&](const FPendingImageWrite& Pending)
	{
		if (!Pending.SessionId.Equals(SessionId, ESearchCase::CaseSensitive) || (MessageIndex != INDEX_NONE && Pending.MessageIndex != MessageIndex)) return false;
		if (auto Publication = Pending.Publication.Pin()) Publication->bEligible.Store(false);
		return true;
	});
}

namespace
{
FACPUserImageSaveSnapshot ImageSaveSnapshot(const FACPToolImageReadToken& Identity, const FACPToolResultImage* Image)
{
	FACPUserImageSaveSnapshot Result; Result.Identity = Identity;
	if (!Image) return Result;
	if (Image->bCapturePending) { Result.State = EACPUserImageSaveState::Preparing; return Result; }
	if (!Image->CaptureError.IsEmpty()) { Result.State = EACPUserImageSaveState::Unavailable; return Result; }
	if (!Image->GetRecordedFileName().IsEmpty()) Result.State = EACPUserImageSaveState::Saved;
	else if (Image->SidecarPublication) Result.State = EACPUserImageSaveState::Saving;
	else if (!Image->CapturedBase64 || Image->CapturedBase64->IsEmpty()) Result.State = EACPUserImageSaveState::MissingOriginal;
	else Result.State = Image->SaveState;
	Result.bCanRetry = Image->CapturedBase64 && !Image->CapturedBase64->IsEmpty()
		&& (Result.State == EACPUserImageSaveState::NotRequested || Result.State == EACPUserImageSaveState::Busy || Result.State == EACPUserImageSaveState::Failed);
	return Result;
}
}

// Caller holds SessionLock; no payload copies or filesystem access.
const FACPToolResultImage* FACPSessionManager::FindUserImageForSave(const FACPToolImageReadToken& Identity) const
{
	const auto* Session = ActiveSessions.Find(Identity.SessionId); const auto* State = SnapshotSessions.Find(Identity.SessionId);
	if (!Session || !State || !Session->Metadata.SessionId.Equals(Identity.SessionId, ESearchCase::CaseSensitive)
		|| State->Lifetime != Identity.Lifetime || State->Collection != Identity.Collection
		|| !Session->Messages.IsValidIndex(Identity.MessageIndex) || !State->NonAppendGenerations.IsValidIndex(Identity.MessageIndex)
		|| State->NonAppendGenerations[Identity.MessageIndex] != Identity.NonAppendGeneration) return nullptr;
	const auto& Message = Session->Messages[Identity.MessageIndex];
	if (Message.MessageId != Identity.MessageId || !Message.ContentBlocks.IsValidIndex(Identity.PartIndex)
		|| !Message.ContentBlocks[Identity.PartIndex].ToolResultImages.IsValidIndex(Identity.ImageIndex)) return nullptr;
	const auto& Part = Message.ContentBlocks[Identity.PartIndex]; const auto& Image = Part.ToolResultImages[Identity.ImageIndex];
	if (Image.MediaId.IsValid())
	{
		if (Message.Role != EACPMessageRole::Assistant || Part.Type != EACPContentBlockType::Image || Part.ToolResultImages.Num() != 1
			|| Image.AttachmentId.IsValid() || Identity.Header.AttachmentId.IsValid() || Image.MediaId != Identity.Header.MediaId) return nullptr;
	}
	else if (Message.Role != EACPMessageRole::User || Identity.PartIndex != 0 || Message.ContentBlocks.Num() != 1
		|| Part.Type != EACPContentBlockType::Text || Identity.Header.MediaId.IsValid() || !Identity.Header.AttachmentId.IsValid()
		|| Image.AttachmentId != Identity.Header.AttachmentId || !NeoStackPromptImages::MatchesAttachment(Message, Image)) return nullptr;
	return &Image;
}

bool FACPSessionManager::BeginUserImageSaveRead(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId,
	int32 PartIndex, int32 ImageIndex, FACPUserImageSaveSnapshot& Out) const
{
	Out = {}; FScopeLock Lock(&SessionLock);
	const auto* Session = ActiveSessions.Find(SessionId); const auto* State = SnapshotSessions.Find(SessionId);
	if (!Session || !State || !Session->Metadata.SessionId.Equals(SessionId, ESearchCase::CaseSensitive)
		|| !Session->Messages.IsValidIndex(MessageIndex) || !State->NonAppendGenerations.IsValidIndex(MessageIndex)) return false;
	const auto& Message = Session->Messages[MessageIndex];
	if (Message.MessageId != MessageId || !Message.ContentBlocks.IsValidIndex(PartIndex)
		|| !Message.ContentBlocks[PartIndex].ToolResultImages.IsValidIndex(ImageIndex)) return false;
	const auto& Image = Message.ContentBlocks[PartIndex].ToolResultImages[ImageIndex];
	FACPToolImageReadToken Identity; Identity.SessionId = SessionId; Identity.MessageIndex = MessageIndex; Identity.MessageId = MessageId;
	Identity.PartIndex = PartIndex; Identity.ImageIndex = ImageIndex; Identity.Header.AttachmentId = Image.AttachmentId; Identity.Header.MediaId = Image.MediaId;
	Identity.Lifetime = State->Lifetime; Identity.Collection = State->Collection; Identity.NonAppendGeneration = State->NonAppendGenerations[MessageIndex];
	const auto* Found = FindUserImageForSave(Identity); if (!Found) return false;
	Out = ImageSaveSnapshot(Identity, Found); return true;
}

FACPUserImageSaveSnapshot FACPSessionManager::ReadUserImageSaveState(const FACPToolImageReadToken& Identity) const
{
	FScopeLock Lock(&SessionLock); return ImageSaveSnapshot(Identity, FindUserImageForSave(Identity));
}

void FACPSessionManager::QueueUserImageSaveLocked(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId, FACPToolResultImage& Image, int32 PartIndex)
{
	if (!bFixtureWithoutStorage && HistoryProducer && HistoryProducer->HasPendingRow(SessionId, MessageIndex))
	{
		DeferredHistoryImageRows.FindOrAdd(SessionId).Add(MessageIndex);
		Image.SaveState = EACPUserImageSaveState::NotRequested; ScheduleHistoryPersistenceLocked(); return;
	}

	TSharedPtr<FACPImageSidecarPublication, ESPMode::ThreadSafe> Publication;
	EACPUserImageSaveState State = EACPUserImageSaveState::Unavailable;
#if WITH_DEV_AUTOMATION_TESTS
	if (bFixtureWithoutStorage || AssistantPersistenceForTest || ImagePersistenceQueueForTest)
	{
		if (Image.MediaId.IsValid())
		{ if (AssistantPersistenceForTest) Publication = AssistantPersistenceForTest(SessionId, MessageIndex, MessageId, Image, &State, PartIndex); }
		else if (ImagePersistenceQueueForTest) Publication = ImagePersistenceQueueForTest(SessionId, MessageIndex, MessageId, Image, &State);
	}
	else
#endif
	Publication = NeoStackPromptImages::QueuePersistence(SessionId, MessageIndex, MessageId, Image, &State, PartIndex);
	Image.SaveState = State;
	if (Publication)
	{ Image.SidecarPublication = Publication; Image.SaveState = EACPUserImageSaveState::Saving; PendingImageWrites.Add({SessionId, MessageIndex, Publication}); }
	if (Publication) FailedHistoryImages.FindOrAdd(SessionId).Remove(Image.GetSaveIdentity());
	else FailedHistoryImages.FindOrAdd(SessionId).Add(Image.GetSaveIdentity());
}

bool FACPSessionManager::RetryUserImageSave(const FACPToolImageReadToken& Identity)
{
	check(IsInGameThread());
	bool bAdmitted = false;
	{
		FScopeLock Lock(&SessionLock);
		const auto* Found = FindUserImageForSave(Identity);
		if (!ImageSaveSnapshot(Identity, Found).bCanRetry) return false;
		auto& Session = ActiveSessions[Identity.SessionId];
		if (Session.bIsLoadingHistory || (Identity.Header.MediaId.IsValid() && Session.Messages[Identity.MessageIndex].bIsStreaming)) return false;
		auto& Image = Session.Messages[Identity.MessageIndex].ContentBlocks[Identity.PartIndex].ToolResultImages[Identity.ImageIndex];
		QueueUserImageSaveLocked(Identity.SessionId, Identity.MessageIndex, Identity.MessageId, Image, Identity.PartIndex);
		bAdmitted = Image.SidecarPublication.IsValid();
		QueueImageSaveNoticeLocked(Identity.SessionId, Identity.MessageId, Identity.Header.GetSaveIdentity());
	}
	return bAdmitted;
}

void FACPSessionManager::FinishImagePersistence(const FString& SessionId, int32 MessageIndex, const FGuid& MessageId, const FGuid& AttachmentId,
	const TSharedRef<FACPImageSidecarPublication, ESPMode::ThreadSafe>& Publication, bool bNotify, int32 PartIndex)
{
	check(IsInGameThread()); bool bChanged = false;
	{
		FScopeLock Lock(&SessionLock);
		PendingImageWrites.RemoveAll([&](const FPendingImageWrite& Pending) { return Pending.Publication.Pin() == Publication; });
		auto* Session = ActiveSessions.Find(SessionId);
		if (!Session || !Session->Metadata.SessionId.Equals(SessionId, ESearchCase::CaseSensitive) || !Session->Messages.IsValidIndex(MessageIndex)) return;
		auto& Message = Session->Messages[MessageIndex];
		if (Message.MessageId != MessageId || !Message.ContentBlocks.IsValidIndex(PartIndex)) return;
		const bool bAssistant = Message.Role == EACPMessageRole::Assistant && Message.ContentBlocks[PartIndex].Type == EACPContentBlockType::Image;
		if (!bAssistant && (Message.Role != EACPMessageRole::User || PartIndex != 0 || Message.ContentBlocks.Num() != 1)) return;
		for (auto& Image : Message.ContentBlocks[PartIndex].ToolResultImages)
		{
			if (Image.GetSaveIdentity() != AttachmentId || Image.MediaId.IsValid() != bAssistant || Image.SidecarPublication != Publication) continue;
			if (Publication->bCommitted.Load())
			{
				Image.StoredFileName = Publication->FileName;
				Image.CapturedBase64.Reset();
				Image.SaveState = EACPUserImageSaveState::Saved;
				FailedHistoryImages.FindOrAdd(SessionId).Remove(AttachmentId);
			}
			else { Image.SaveState = EACPUserImageSaveState::Failed; FailedHistoryImages.FindOrAdd(SessionId).Add(AttachmentId); }
			Image.SidecarPublication.Reset(); bChanged = true;
		}
		if (bChanged && bNotify) QueueImageSaveNoticeLocked(SessionId, MessageId, AttachmentId);
	}
}

FACPToolResultImage* FACPSessionManager::FindAssistantImageLocked(const FACPAssistantImageIdentity& Identity)
{
	auto* Session = ActiveSessions.Find(Identity.SessionId); const auto* State = SnapshotSessions.Find(Identity.SessionId);
	if (!Session || !State || !Session->Metadata.SessionId.Equals(Identity.SessionId, ESearchCase::CaseSensitive)
		|| State->Lifetime != Identity.Lifetime || State->Collection != Identity.Collection
		|| !Session->Messages.IsValidIndex(Identity.MessageIndex)) return nullptr;
	auto& Message = Session->Messages[Identity.MessageIndex];
	if (Message.MessageId != Identity.MessageId || Message.Role != EACPMessageRole::Assistant
		|| !Message.ContentBlocks.IsValidIndex(Identity.PartIndex)) return nullptr;
	auto& Part = Message.ContentBlocks[Identity.PartIndex];
	if (Part.Type != EACPContentBlockType::Image || Part.ToolResultImages.Num() != 1) return nullptr;
	auto& Image = Part.ToolResultImages[0];
	return Identity.MediaId.IsValid() && Image.MediaId == Identity.MediaId && !Image.AttachmentId.IsValid() ? &Image : nullptr;
}

void FACPSessionManager::RetireAssistantImagesLocked(const FString& SessionId, int32 MessageIndex)
{
	if (MessageIndex == INDEX_NONE) FailedHistoryImages.Remove(SessionId);
	else if (const auto* Session = ActiveSessions.Find(SessionId); Session && Session->Messages.IsValidIndex(MessageIndex))
		if (auto* Failed = FailedHistoryImages.Find(SessionId))
			for (const auto& Part : Session->Messages[MessageIndex].ContentBlocks)
				for (const auto& Image : Part.ToolResultImages) Failed->Remove(Image.GetSaveIdentity());
	DeferredAssistantImages.RemoveAll([&](const FDeferredAssistantImage& Item)
	{
		if (!Item.Identity.SessionId.Equals(SessionId, ESearchCase::CaseSensitive)
			|| (MessageIndex != INDEX_NONE && Item.Identity.MessageIndex != MessageIndex)) return false;
		Item.Eligibility->Store(false); return true;
	});
}

void FACPSessionManager::AppendAssistantImage(const FString& SessionId, int32 MessageIndex, const FACPAssistantImageSource& Source)
{
	check(IsInGameThread()); FScopeLock Lock(&SessionLock);
	auto* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Metadata.SessionId.Equals(SessionId, ESearchCase::CaseSensitive)
		|| Session->CurrentStreamingMessageIndex != MessageIndex || !Session->Messages.IsValidIndex(MessageIndex)) return;
	auto& Message = Session->Messages[MessageIndex];
	if (Message.Role != EACPMessageRole::Assistant || !Message.bIsStreaming) return;
	FACPContentBlock Part; Part.Type = EACPContentBlockType::Image;
	FACPToolResultImage Image; Image.MediaId = FGuid::NewGuid(); Image.MimeType = Source.MimeType.Left(128);
	Image.CaptureError = Source.Error.Left(256); Image.SaveState = EACPUserImageSaveState::Unavailable;
	Part.ToolResultImages.Add(MoveTemp(Image)); const int32 PartIndex = Message.ContentBlocks.Add(MoveTemp(Part));
	QueueMessageChange(SessionId, MessageIndex);
	auto& Recorded = Message.ContentBlocks[PartIndex].ToolResultImages[0];
	const auto& State = SnapshotSessions.FindChecked(SessionId);
	FACPAssistantImageIdentity Identity; Identity.SessionId = SessionId; Identity.MessageIndex = MessageIndex;
	Identity.MessageId = Message.MessageId; Identity.PartIndex = PartIndex; Identity.MediaId = Recorded.MediaId;
	Identity.Lifetime = State.Lifetime; Identity.Collection = State.Collection;
	if (Recorded.CaptureError.IsEmpty() && Source.EncodedValue)
	{
		if (DeferredAssistantImages.Num() >= 32)
			Recorded.CaptureError = TEXT("Too many images are waiting to be saved. This image was not retained.");
		else
		{
			const auto Eligible = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(true);
			bool Admitted = false;
#if WITH_DEV_AUTOMATION_TESTS
			if (bFixtureWithoutStorage || AssistantCaptureForTest)
			{ if (AssistantCaptureForTest) Admitted = AssistantCaptureForTest(Identity, Source, Eligible); }
			else
#endif
			Admitted = NeoStackPromptImages::QueueAssistantCapture(Identity, Source, Eligible);
			if (Admitted)
			{
				Recorded.bCapturePending = true; Recorded.CaptureEligibility = Eligible;
				DeferredAssistantImages.Add({Identity, Eligible});
			}
			else Recorded.CaptureError = TEXT("This image could not be retained for preparation. Image processing may be busy.");
		}
	}
	if (!bFixtureWithoutStorage) PersistMessageDelta(*Session, MessageIndex);
}

void FACPSessionManager::FinishAssistantImageCapture(const FACPAssistantImageIdentity& Identity,
	const TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility, FACPToolResultImage&& Result, bool bNotify)
{
	check(IsInGameThread()); FScopeLock Lock(&SessionLock);
	auto* Image = FindAssistantImageLocked(Identity);
	if (!Image || !Image->bCapturePending || Image->CaptureEligibility != Eligibility) return;
	Image->bCapturePending = false; Image->CaptureEligibility.Reset();
	if (!Eligibility->Load() || !bNotify)
	{
		Image->CaptureError = TEXT("Image preparation was cancelled.");
		RetireAssistantImagesLocked(Identity.SessionId, Identity.MessageIndex); return;
	}
	Image->CapturedBase64 = MoveTemp(Result.CapturedBase64); Image->Width = Result.Width; Image->Height = Result.Height;
	Image->CaptureError = Result.CaptureError.Left(256);
	if (!Image->CapturedBase64 && Image->CaptureError.IsEmpty()) Image->CaptureError = TEXT("This assistant image could not be prepared.");
	if (!Image->CaptureError.IsEmpty()) FailedHistoryImages.FindOrAdd(Identity.SessionId).Add(Identity.MediaId);
	Image->SaveState = Image->CapturedBase64 ? EACPUserImageSaveState::NotRequested : EACPUserImageSaveState::Unavailable;
	// Metadata/source readiness never changes the transcript placeholder or text
	// revision. Existing preview/save observers are woken outside this lock.
	QueueImageSaveNoticeLocked(Identity.SessionId, Identity.MessageId, Identity.MediaId);
	QueueReadyAssistantImagesLocked(Identity.SessionId, Identity.MessageIndex);
}

void FACPSessionManager::QueueReadyAssistantImagesLocked(const FString& SessionId, int32 MessageIndex)
{
	TSet<int32> PreparedRows; // At most the bounded deferred-image count.
	for (int32 Index = DeferredAssistantImages.Num() - 1; Index >= 0; --Index)
	{
		const auto Item = DeferredAssistantImages[Index]; const auto& Identity = Item.Identity;
		if (!Identity.SessionId.Equals(SessionId, ESearchCase::CaseSensitive)
			|| (MessageIndex != INDEX_NONE && Identity.MessageIndex != MessageIndex)) continue;
		auto* Image = FindAssistantImageLocked(Identity);
		if (!Item.Eligibility->Load() || !Image)
		{ Item.Eligibility->Store(false); DeferredAssistantImages.RemoveAtSwap(Index, 1, EAllowShrinking::No); continue; }
		auto& Session = ActiveSessions.FindChecked(SessionId);
		if (Image->bCapturePending || Session.bIsLoadingHistory || Session.Messages[Identity.MessageIndex].bIsStreaming) continue;
		// Replay may have kept an older row with the same message count. Persist
		// only this exact newly accepted row before its bounded worker CAS; this
		// does not rescan/rebuild history or serialize captured image bytes.
		if (!bFixtureWithoutStorage && !PreparedRows.Contains(Identity.MessageIndex))
		{ PersistMessageDelta(Session, Identity.MessageIndex); PreparedRows.Add(Identity.MessageIndex); }
		// A failed capture still gets its bounded unavailable reason mirrored when
		// the replay/finalization gate opens; never send it to the sidecar writer.
		if (Image->CaptureError.IsEmpty()) QueueUserImageSaveLocked(SessionId, Identity.MessageIndex, Identity.MessageId, *Image, Identity.PartIndex);
		QueueImageSaveNoticeLocked(SessionId, Identity.MessageId, Identity.MediaId);
		DeferredAssistantImages.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	}
}

void FACPSessionManager::QueueMessageChange(const FString& SessionId, int32 MessageIndex, int32 AppendedPart, int32 PreviousCharacters, bool bPreserveImagePersistence)
{
	if (AppendedPart == INDEX_NONE && !bPreserveImagePersistence) InvalidateImagePersistence(SessionId, MessageIndex);
	const uint64 Revision = NextMessageRevision++;
	if (!SnapshotSessions.Contains(SessionId)) InitializeSnapshotSession(SessionId);
	auto& SnapshotState = SnapshotSessions.FindChecked(SessionId);
	TMap<int32, uint64>& Changes = PendingMessageChanges.FindOrAdd(SessionId);
	if (MessageIndex == INDEX_NONE)
	{
		++SnapshotState.Collection; SnapshotState.NonAppendGenerations.Reset();
		MessageRevisions.Remove(SessionId);
		Changes.Reset();
	}
	else
	{
		if (SnapshotState.NonAppendGenerations.Num() <= MessageIndex) SnapshotState.NonAppendGenerations.SetNumZeroed(MessageIndex + 1);
		if (AppendedPart == INDEX_NONE) SnapshotState.NonAppendGenerations[MessageIndex] = Revision;
		TArray<uint64>& Revisions = MessageRevisions.FindOrAdd(SessionId);
		if (Revisions.Num() <= MessageIndex) Revisions.SetNumZeroed(MessageIndex + 1);
		if (AppendedPart != INDEX_NONE)
		{
			const auto& Message = ActiveSessions.FindChecked(SessionId).Messages[MessageIndex];
			const auto& Part = Message.ContentBlocks[AppendedPart];
			auto& History = AppendHistories.FindOrAdd(SessionId);
			if (History.MessageId != Message.MessageId || History.MessageIndex != MessageIndex
				|| History.PartIndex != AppendedPart || History.Type != Part.Type || History.Points.IsEmpty()
				|| History.Points.Last().Revision != Revisions[MessageIndex]
				|| History.Points.Last().Characters != PreviousCharacters)
			{
				History = FAppendHistory(); History.MessageId = Message.MessageId;
				History.MessageIndex = MessageIndex; History.PartIndex = AppendedPart; History.Type = Part.Type;
				History.Points.Add({Revisions[MessageIndex], PreviousCharacters});
			}
			if (History.Points.Num() == 128) History.Points.RemoveAt(0, 1, EAllowShrinking::No);
			History.Points.Add({Revision, Part.Text.Len()});
		}
		Revisions[MessageIndex] = Revision;
	}
	if (AppendedPart == INDEX_NONE) AppendHistories.Remove(SessionId);
	Changes.Add(MessageIndex, Revision);
	ScheduleMessageNotificationsLocked();
}

void FACPSessionManager::QueueImageSaveNoticeLocked(const FString& SessionId, const FGuid& MessageId, const FGuid& AttachmentId)
{
	if (!bAllImageSaveNotices && !PendingImageSaveNotices.ContainsByPredicate([&](const FImageSaveNotice& Item)
		{ return Item.SessionId.Equals(SessionId, ESearchCase::CaseSensitive) && Item.MessageId == MessageId && Item.AttachmentId == AttachmentId; }))
	{
		if (PendingImageSaveNotices.Num() == 64) { PendingImageSaveNotices.Reset(); bAllImageSaveNotices = true; }
		else PendingImageSaveNotices.Add({SessionId, MessageId, AttachmentId});
	}
	ScheduleMessageNotificationsLocked();
}

void FACPSessionManager::ScheduleMessageNotificationsLocked()
{
	if (!MessageChangeTicker.IsValid())
	{
		MessageChangeTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			{
				FScopeLock Lock(&SessionLock);
				MessageChangeTicker.Reset();
			}
			FlushMessageChanges();
			return false;
		}), 0.001f); // A ticker added during a ticker callback must wait until the next frame.
	}
}

void FACPSessionManager::FlushMessageChanges()
{
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(NeoStack_MessageNotifications);
	TMap<FString, TMap<int32, uint64>> Changes;
	TArray<FImageSaveNotice> ImageNotices; bool bAllImages = false;
	{
		FScopeLock Lock(&SessionLock);
		Changes = MoveTemp(PendingMessageChanges);
		PendingMessageChanges.Reset();
		ImageNotices = MoveTemp(PendingImageSaveNotices); PendingImageSaveNotices.Reset();
		bAllImages = bAllImageSaveNotices; bAllImageSaveNotices = false;
	}
	for (const auto& Session : Changes)
	{
		// Reset must reach consumers before indices from the replacement collection.
		if (const uint64* Revision = Session.Value.Find(INDEX_NONE))
			OnSessionMessageChanged.Broadcast(Session.Key, INDEX_NONE, *Revision);
		for (const auto& Message : Session.Value)
			if (Message.Key != INDEX_NONE) OnSessionMessageChanged.Broadcast(Session.Key, Message.Key, Message.Value);
	}
	// A worker's Poll has returned before these callbacks can retry or shut down
	// the persistence service. No payloads or widget references are retained.
	if (bAllImages) OnUserImageSaveChanged.Broadcast(FString(), FGuid(), FGuid());
	else for (const auto& Item : ImageNotices) OnUserImageSaveChanged.Broadcast(Item.SessionId, Item.MessageId, Item.AttachmentId);

}

// ── Message Management ───────────────────────────────────────────────

void FACPSessionManager::AddUserMessage(
	const FString& SessionId,
	const FString& Message,
	const TArray<FACPMessageContext>& Contexts,
	const FString& ProviderMessage,
	bool bStandaloneTextPrompt,
	FACPUserPromptPresentationPtr Presentation, TArray<FACPToolResultImage>&& CapturedImages)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session)
	{
		return;
	}

	FACPChatMessage UserMsg;
	UserMsg.Role = EACPMessageRole::User;
	UserMsg.Timestamp = Presentation ? Presentation->Timestamp : FDateTime::Now();
	if (Presentation) UserMsg.MessageId = Presentation->MessageId;
	UserMsg.PromptPresentation = Presentation;
	UserMsg.bIsStreaming = false;
	UserMsg.Contexts = Contexts;
	UserMsg.ProviderText = ProviderMessage.Equals(Message, ESearchCase::CaseSensitive) ? FString() : ProviderMessage;
	UserMsg.bStandaloneTextPrompt = bStandaloneTextPrompt && !Message.IsEmpty()
		&& Contexts.IsEmpty() && UserMsg.ProviderText.IsEmpty();

	FACPContentBlock TextBlock;
	TextBlock.Type = EACPContentBlockType::Text;
	TextBlock.Text = Message;
	TextBlock.Timestamp = UserMsg.Timestamp;
	TextBlock.ToolResultImages = MoveTemp(CapturedImages);
	UserMsg.ContentBlocks.Add(MoveTemp(TextBlock));
	if (Presentation)
	{
		FString Encoded, Error;
		if (!NeoStackPromptPresentation::MatchesMessage(*Presentation, UserMsg)
			|| !NeoStackPromptPresentation::Serialize(*Presentation, Encoded, Error))
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("SessionManager: rejected inconsistent prompt display metadata"));
			return;
		}
	}

	for (const auto& Image : UserMsg.ContentBlocks[0].ToolResultImages)
		if (!Image.AttachmentId.IsValid() || !NeoStackPromptImages::MatchesAttachment(UserMsg, Image)) return;
	Session->Messages.Add(UserMsg);
	QueueMessageChange(SessionId, Session->Messages.Num() - 1);
	Session->Metadata.MessageCount = Session->Messages.Num();
	Session->Metadata.LastModifiedAt = FDateTime::Now();

	if (!Session->Metadata.bHasCustomTitle
		&& (Session->Metadata.Title == TEXT("New conversation") || Session->Metadata.Title.IsEmpty()))
	{
		Session->Metadata.Title = GenerateTitleFromMessage(Message);
	}

	FACPChatMessage MessageCopy = MoveTemp(UserMsg);
	// Notification consumers receive metadata. Only the canonical active message
	// retains captured bytes; the queued callback never extends their lifetime.
	for (auto& Part : MessageCopy.ContentBlocks) for (auto& Image : Part.ToolResultImages) Image.CapturedBase64.Reset();
	PersistSessionSnapshot(*Session, false);
	PersistMessageDelta(*Session, Session->Messages.Num() - 1);
	if (!bFixtureWithoutStorage && !Session->bIsLoadingHistory && IsInGameThread())
	{
		const int32 Index = Session->Messages.Num() - 1;
		for (auto& Image : Session->Messages[Index].ContentBlocks[0].ToolResultImages)
			QueueUserImageSaveLocked(SessionId, Index, Session->Messages[Index].MessageId, Image);
	}

	AsyncTask(ENamedThreads::GameThread, [this, SessionId, MessageCopy = MoveTemp(MessageCopy)]() {
		OnSessionMessageAdded.Broadcast(SessionId, MessageCopy);
	});
}

int32 FACPSessionManager::StartAssistantMessage(const FString& SessionId)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session)
	{
		return INDEX_NONE;
	}

	FACPChatMessage AssistantMsg;
	AssistantMsg.Role = EACPMessageRole::Assistant;
	AssistantMsg.Timestamp = FDateTime::Now();
	AssistantMsg.bIsStreaming = true;

	Session->Messages.Add(AssistantMsg);
	Session->CurrentStreamingMessageIndex = Session->Messages.Num() - 1;
	QueueMessageChange(SessionId, Session->CurrentStreamingMessageIndex);

	return Session->CurrentStreamingMessageIndex;
}

void FACPSessionManager::AppendContentBlock(const FString& SessionId, int32 MessageIndex, const FACPContentBlock& Block)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex))
	{
		return;
	}

	TArray<FACPContentBlock>& Blocks = Session->Messages[MessageIndex].ContentBlocks;

	// Providers often send arguments/title only after the initial empty call.
	// Keep that call's canonical input current even when this event also carries
	// output. Preserve its start timestamp for elapsed-time presentation.
	if (Block.Type == EACPContentBlockType::ToolResult && !Block.ToolCallId.IsEmpty())
	{
		for (FACPContentBlock& Call : Blocks)
		{
			if (Call.Type != EACPContentBlockType::ToolCall || Call.ToolCallId != Block.ToolCallId) continue;
			if (!Block.ToolArguments.IsEmpty()) Call.ToolArguments = Block.ToolArguments;
			if (!Block.ToolName.IsEmpty()) Call.ToolName = Block.ToolName;
			if (!Block.ToolCallKind.IsEmpty()) Call.ToolCallKind = Block.ToolCallKind;
			if (!Block.ToolCallStatus.IsEmpty()) Call.ToolCallStatus = Block.ToolCallStatus;
			break;
		}
	}

	// If a block with the same ToolCallId and type already exists, update it in-place
	if (!Block.ToolCallId.IsEmpty())
	{
		for (int32 i = Blocks.Num() - 1; i >= 0; --i)
		{
			FACPContentBlock& Existing = Blocks[i];
			if (Existing.ToolCallId == Block.ToolCallId && Existing.Type == Block.Type)
			{
				if (!Block.ToolCallKind.IsEmpty()) Existing.ToolCallKind = Block.ToolCallKind;
				if (!Block.ToolCallStatus.IsEmpty()) Existing.ToolCallStatus = Block.ToolCallStatus;
				if (Block.Type == EACPContentBlockType::ToolCall)
				{
					if (!Block.ToolArguments.IsEmpty())
					{
						Existing.ToolArguments = Block.ToolArguments;
					}
					if (!Block.ToolName.IsEmpty())
					{
						Existing.ToolName = Block.ToolName;
					}
					if (!Block.ParentToolCallId.IsEmpty())
					{
						Existing.ParentToolCallId = Block.ParentToolCallId;
					}
				}
				else if (Block.Type == EACPContentBlockType::ToolResult)
				{
					if (!Block.ToolName.IsEmpty()) Existing.ToolName = Block.ToolName;
					if (!Block.ToolArguments.IsEmpty()) Existing.ToolArguments = Block.ToolArguments;
					if (!Block.ToolResultContent.IsEmpty())
					{
						Existing.ToolResultContent = Block.ToolResultContent;
					}
					Existing.bToolSuccess = Block.bToolSuccess;
					if (Block.ToolResultImages.Num() > 0)
					{
						Existing.ToolResultImages = Block.ToolResultImages;
					}
					if (!Block.ParentToolCallId.IsEmpty())
					{
						Existing.ParentToolCallId = Block.ParentToolCallId;
					}
				}
				Existing.bIsStreaming = Block.bIsStreaming;
				Existing.Timestamp = Block.Timestamp;
				QueueMessageChange(SessionId, MessageIndex);

				FACPChatMessage MessageCopy = Session->Messages[MessageIndex];
				PersistMessageDelta(*Session, MessageIndex);
				AsyncTask(ENamedThreads::GameThread, [this, SessionId, MessageIndex, MessageCopy = MoveTemp(MessageCopy)]() {
					OnSessionMessageUpdated.Broadcast(SessionId, MessageIndex, MessageCopy);
				});
				return;
			}
		}
	}

	Blocks.Add(Block);
	QueueMessageChange(SessionId, MessageIndex);

	FACPChatMessage MessageCopy = Session->Messages[MessageIndex];
	PersistMessageDelta(*Session, MessageIndex);

	AsyncTask(ENamedThreads::GameThread, [this, SessionId, MessageIndex, MessageCopy = MoveTemp(MessageCopy)]() {
		OnSessionMessageUpdated.Broadcast(SessionId, MessageIndex, MessageCopy);
	});
}

void FACPSessionManager::AppendStreamingText(const FString& SessionId, int32 MessageIndex, EACPContentBlockType BlockType, const FString& TextChunk)
{
	if (TextChunk.IsEmpty()) return;
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex))
	{
		return;
	}

	FACPChatMessage& Message = Session->Messages[MessageIndex];

	// Only append to the LAST block if it matches type and is streaming
	FACPContentBlock* ExistingBlock = nullptr;
	if (Message.ContentBlocks.Num() > 0)
	{
		FACPContentBlock& Last = Message.ContentBlocks.Last();
		if (Last.Type == BlockType && Last.bIsStreaming)
		{
			ExistingBlock = &Last;
		}
	}

	const int32 PreviousCharacters = ExistingBlock ? ExistingBlock->Text.Len() : 0;
	const bool bProvenAppend = ExistingBlock && (BlockType == EACPContentBlockType::Text || BlockType == EACPContentBlockType::Thought);
	if (ExistingBlock)
	{
		ExistingBlock->Text += TextChunk;
	}
	else
	{
		FACPContentBlock NewBlock;
		NewBlock.Type = BlockType;
		NewBlock.Text = TextChunk;
		NewBlock.bIsStreaming = true;
		NewBlock.Timestamp = FDateTime::Now();
		Message.ContentBlocks.Add(NewBlock);
	}
	QueueMessageChange(SessionId, MessageIndex, bProvenAppend ? Message.ContentBlocks.Num() - 1 : INDEX_NONE, PreviousCharacters);
}

void FACPSessionManager::UpdateMessage(const FString& SessionId, int32 MessageIndex, const FACPChatMessage& Message)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex))
	{
		return;
	}

	RetireAssistantImagesLocked(SessionId, MessageIndex);
	Session->Messages[MessageIndex] = Message;
	QueueMessageChange(SessionId, MessageIndex);
	PersistMessageDelta(*Session, MessageIndex);
}

void FACPSessionManager::FinishMessage(const FString& SessionId, int32 MessageIndex)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || !Session->Messages.IsValidIndex(MessageIndex))
	{
		return;
	}

	FACPChatMessage& Message = Session->Messages[MessageIndex];
	Message.bIsStreaming = false;

	for (FACPContentBlock& Block : Message.ContentBlocks)
	{
		Block.bIsStreaming = false;
	}

	Session->Metadata.MessageCount = Session->Messages.Num();
	Session->Metadata.LastModifiedAt = FDateTime::Now();
	Session->CurrentStreamingMessageIndex = INDEX_NONE;
	QueueMessageChange(SessionId, MessageIndex);

	FACPChatMessage MessageCopy = Message;
	PersistSessionSnapshot(*Session, false);
	PersistMessageDelta(*Session, MessageIndex);
	QueueReadyAssistantImagesLocked(SessionId, MessageIndex);

	AsyncTask(ENamedThreads::GameThread, [this, SessionId, MessageIndex, MessageCopy = MoveTemp(MessageCopy)]() {
		OnSessionMessageUpdated.Broadcast(SessionId, MessageIndex, MessageCopy);
	});
}

void FACPSessionManager::ClearSessionMessages(const FString& SessionId)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session)
	{
		return;
	}

	RetireAssistantImagesLocked(SessionId);
	Session->Messages.Empty();
	QueueMessageChange(SessionId, INDEX_NONE);
	Session->Metadata.MessageCount = 0;
	Session->Metadata.Title = TEXT("New conversation");
	Session->Metadata.LastModifiedAt = FDateTime::Now();
	Session->CurrentStreamingMessageIndex = INDEX_NONE;
	PersistSessionSnapshot(*Session, true);
}

void FACPSessionManager::ResetSessionMessagesForReplay(const FString& SessionId)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session)
	{
		return;
	}

	RetireAssistantImagesLocked(SessionId);
	Session->Messages.Empty();
	QueueMessageChange(SessionId, INDEX_NONE);
	Session->Metadata.MessageCount = 0;
	Session->CurrentStreamingMessageIndex = INDEX_NONE;
	Session->bIsLoadingHistory = true;
}

// ── Session Metadata ─────────────────────────────────────────────────

void FACPSessionManager::UpdateSessionTitle(const FString& SessionId, const FString& NewTitle)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (Session && !Session->Metadata.bHasCustomTitle)
	{
		Session->Metadata.Title = NewTitle;
		Session->Metadata.LastModifiedAt = FDateTime::Now();
		PersistSessionSnapshot(*Session, false);
	}
}

void FACPSessionManager::UpdateSessionModel(const FString& SessionId, const FString& ModelId)
{
	if (ModelId.IsEmpty()) return;
	FScopeLock Lock(&SessionLock);
	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (!Session || Session->Metadata.ModelId == ModelId) return;
	Session->Metadata.ModelId = ModelId;
	PersistSessionSnapshot(*Session, false);
}

void FACPSessionManager::SetCustomTitle(const FString& SessionId, const FString& NewTitle)
{
	FString Error;
	if (!TrySetCustomTitle(SessionId, NewTitle, Error))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("Could not rename chat: %s"), *Error);
	}
}

bool FACPSessionManager::TrySetCustomTitle(const FString& SessionId, const FString& NewTitle, FString& OutError)
{
	check(IsInGameThread());
	OutError.Reset();
	const FString Title = NewTitle.TrimStartAndEnd();
	if (SessionId.IsEmpty() || Title.IsEmpty() || Title.Len() > 200)
	{
		OutError = TEXT("Choose a chat name between 1 and 200 characters.");
		return false;
	}
	if (IsSessionPersistenceBusy(SessionId) || (HistoryProducer && !HistoryProducer->IsSettled(SessionId)))
	{ OutError = TEXT("This chat is saving. Rename it from the chat list after saving finishes."); return false; }
	FACPSessionMetadata Known;
	{
		FScopeLock Lock(&SessionLock);
		if (const FACPActiveSession* Session = ActiveSessions.Find(SessionId)) Known = Session->Metadata;
	}
	auto& Store = FNeoStackChatStore::Get();
	if (Known.SessionId.IsEmpty() && !Store.LoadSession(SessionId, Known))
	{
		OutError = TEXT("This chat is no longer available. Refresh the chat list and try again.");
		return false;
	}
	if (!Store.RenameStoredSession(Known, Title))
	{
		OutError = TEXT("The chat name could not be saved. Local history may be unavailable, or the chat may have been deleted.");
		return false;
	}
	// SQLite is authoritative. Do not write an old sidefile or upsert a stale
	// full metadata snapshot after this targeted commit.
	ApplyPersistedCustomTitle(SessionId, Title);
	ReleasePersistenceBarrier(SessionId, true);
	return true;
}

void FACPSessionManager::ApplyPersistedCustomTitle(const FString& SessionId, const FString& NewTitle)
{
	check(IsInGameThread());
	FScopeLock Lock(&SessionLock);
	PersistedCustomTitles.Add(SessionId, NewTitle);
	if (FACPActiveSession* Session = ActiveSessions.Find(SessionId))
	{
		Session->Metadata.Title = NewTitle;
		Session->Metadata.bHasCustomTitle = true;
		if (!Session->Metadata.AgentSessionId.IsEmpty())
		{
			PersistedCustomTitles.Add(Session->Metadata.AgentSessionId, NewTitle);
		}
	}
}

void FACPSessionManager::SetSessionExternalId(const FString& SessionId, const FString& ExternalId)
{
	FScopeLock Lock(&SessionLock);
	if (FACPActiveSession* Session = ActiveSessions.Find(SessionId))
	{
		Session->Metadata.AgentSessionId = ExternalId;

		// If this session has a persisted custom title, also store it under the agent ID
		if (Session->Metadata.bHasCustomTitle)
		{
			PersistedCustomTitles.Add(SessionId, Session->Metadata.Title);
			if (!ExternalId.IsEmpty()) PersistedCustomTitles.Add(ExternalId, Session->Metadata.Title);
		}
		else if (const FString* Title = PersistedCustomTitles.Find(SessionId))
		{
			PersistedCustomTitles.Add(ExternalId, *Title);
			Session->Metadata.Title = *Title;
			Session->Metadata.bHasCustomTitle = true;
			SaveCustomTitles();
		}
		PersistSessionSnapshot(*Session, false);
	}
}

void FACPSessionManager::SetSessionConnected(const FString& SessionId, bool bConnected)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (Session)
	{
		Session->bIsConnected = bConnected;
	}
}

void FACPSessionManager::SetSessionLoadingHistory(const FString& SessionId, bool bLoading)
{
	FScopeLock Lock(&SessionLock);

	FACPActiveSession* Session = ActiveSessions.Find(SessionId);
	if (Session)
	{
		Session->bIsLoadingHistory = bLoading;
		if (!bLoading) QueueReadyAssistantImagesLocked(SessionId);
	}
}

void FACPSessionManager::BroadcastActiveSessionsChanged()
{
	TArray<FString> Ids = GetActiveSessionIds();
	OnActiveSessionsChanged.Broadcast(Ids);
}

// ── Custom Title Persistence ──────────────────────────────────────────

const FString* FACPSessionManager::GetPersistedCustomTitle(const FString& SessionId) const
{
	return PersistedCustomTitles.Find(SessionId);
}

FString FACPSessionManager::GetCustomTitlesPath() const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackAI"), TEXT("custom_titles.json"));
}

void FACPSessionManager::LoadCustomTitles()
{
	const FString Path = GetCustomTitlesPath();
	FString JsonStr;
	if (!FFileHelper::LoadFileToString(JsonStr, *Path))
	{
		return;
	}

	TSharedPtr<FJsonObject> JsonObj;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonStr);
	if (FJsonSerializer::Deserialize(Reader, JsonObj) && JsonObj.IsValid())
	{
		for (const auto& Pair : JsonObj->Values)
		{
			FString Title;
			if (Pair.Value->TryGetString(Title))
			{
				PersistedCustomTitles.Add(FString(*Pair.Key), Title);
			}
		}
	}

	UE_LOG(LogNeoStackAI, Log, TEXT("Loaded %d persisted custom titles"), PersistedCustomTitles.Num());
}

void FACPSessionManager::SaveCustomTitles()
{
	TSharedRef<FJsonObject> JsonObj = MakeShared<FJsonObject>();
	for (const auto& Pair : PersistedCustomTitles)
	{
		JsonObj->SetStringField(Pair.Key, Pair.Value);
	}

	FString JsonStr;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonStr);
	FJsonSerializer::Serialize(JsonObj, Writer);

	const FString Path = GetCustomTitlesPath();
	const FString Dir = FPaths::GetPath(Path);
	IFileManager::Get().MakeDirectory(*Dir, true);
	FFileHelper::SaveStringToFile(JsonStr, *Path);
}
