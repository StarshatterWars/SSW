// Copyright 2026 Betide Studio. All Rights Reserved.

// Upload half of the session mirror: registration (create + executor
// attach), journal backfill, batched `append` flushes, and the dirty-tracked
// config `state` publish. Journal intake lives in NeoStackSessionMirror.cpp,
// the command/pickup channel in NeoStackSessionMirrorRemote.cpp.

#include "NeoStackSessionMirror.h"

#include "Async/Async.h"
#include "ACPSessionManager.h"
#include "AgentService.h"
#include "Misc/Guid.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackSessionJournal.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	// Matches the shared executor flush interval of 100 ms so remote viewers
	// see the same streaming cadence; the upload cadence IS the perceived
	// streaming smoothness on every remote surface.
	constexpr float FlushDelaySeconds = 0.1f;
	// One append frame's record cap — MAX_RECORDS_PER_BATCH in the gateway
	// protocol; bigger frames are refused.
	constexpr int32 MaxRecordsPerBatch = 256;
	// Shared protocol limits. Producers target 1 MiB so the append envelope
	// remains below the gateway's 1.5 MiB frame and SQLite's 2 MiB row cap.
	constexpr int32 MaxAppendBatchBytes = 1024 * 1024;
	constexpr int32 MaxJournalRecordBytes = 512 * 1024;
	// A half-open WebSocket can accept the frame locally without ever
	// delivering it or closing. Reconnect so hello repairs the watermark and
	// the retained journal batch is retried idempotently.
	constexpr float AppendAckTimeoutSeconds = 10.0f;

	bool ParseConfigOptions(const FString& Json, TArray<TSharedPtr<FJsonValue>>& Out)
	{
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		return FJsonSerializer::Deserialize(Reader, Out);
	}

	int32 JsonObjectUtf8Bytes(const TSharedRef<FJsonObject>& Object)
	{
		FString Json;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(Object, Writer);
		return FTCHARToUTF8(*Json).Length();
	}

	int32 JsonValueUtf8Bytes(const TSharedPtr<FJsonValue>& Value)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		return Value.IsValid() && Value->TryGetObject(Object)
			? JsonObjectUtf8Bytes((*Object).ToSharedRef())
			: MaxJournalRecordBytes + 1;
	}
}
void FNeoStackSessionMirror::RegisterSession(const FString& SessionId)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || State->bRegistering || State->bRegistered || State->bReleased)
	{
		return;
	}
	State->bRegistering = true;

	// The chat id IS the server session id (the Durable Object's name).
	// Editor-initiated sessions mint one; the create call is idempotent and
	// refuses to reassign ownership, so a retry cannot steal a chat.
	if (State->ServerSessionId.IsEmpty())
	{
		FGuid ChatGuid = FGuid::NewGuid();
		// Platform FGuid words do not guarantee RFC bits in their textual layout.
		// Match the gateway's UUID version/variant contract (Core/Misc/Guid.cpp).
		ChatGuid.B = (ChatGuid.B & ~0x0000f000u) | 0x00004000u;
		ChatGuid.C = (ChatGuid.C & ~0xc0000000u) | 0x80000000u;
		State->ServerSessionId = ChatGuid.ToString(EGuidFormats::DigitsWithHyphensLower);
	}
	const FString ChatId = State->ServerSessionId;
	FString ProviderSessionId;
	if (const FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(SessionId))
	{
		ProviderSessionId = Session->Metadata.AgentSessionId;
	}
	FNeoGatewayClient::Get().CreateSession(
		ChatId,
		ProductAgentIdFor(State->AgentName),
		ProviderSessionId,
		[this, SessionId, ChatId](bool bOk, const FString& Error, const FString& Code)
		{
			if (bShutdown)
			{
				return;
			}
			FMirroredSession* State = Sessions.Find(SessionId);
			if (!State)
			{
				return;
			}
			if (!bOk)
			{
				// NOT_ENTITLED means the account has no cloud sync, not a
				// fault: stop retrying and log once.
				if (Code == TEXT("NOT_ENTITLED"))
				{
					// Clear both, as ReleaseSession does — the bReleased guard
					// makes bRegistering unreachable today, but leaving a stale
					// "registration in flight" behind is how the next reader of
					// that flag gets it wrong.
					State->bRegistering = false;
					State->bReleased = true;
					State->ReleasedServerSessionId = State->ServerSessionId;
					State->ReleaseReason = Error;
					UE_LOG(LogNeoStackAI, Log,
						TEXT("[mirror] cloud sync is off for this account (%s) — "
							 "the session stays local. %s"),
						*Code, *Error);
					OnRemoteStatusChanged.Broadcast();
					return;
				}
				// The next journal record retries registration.
				State->bRegistering = false;
				State->LastUploadErrorCode = Code;
				State->LastUploadErrorMessage = Error;
				UE_LOG(LogNeoStackAI, Warning, TEXT("[mirror] session create failed for %s: %s"), *SessionId, *Error);
				OnRemoteStatusChanged.Broadcast();
				return;
			}
			// Executor attach; hello completes registration
			// (HandleGatewaySessionOpened seeds the watermark + backfills).
			FNeoGatewayClient::Get().OpenSession(ChatId, State->ServerSeq);
		});
}

void FNeoStackSessionMirror::BackfillFromJournal(const FString& SessionId)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State)
	{
		return;
	}
	const int64 Generation = ++State->BackfillGeneration;
	Async(EAsyncExecution::ThreadPool, [this, SessionId, Generation]()
	{
		TArray<TSharedPtr<FJsonValue>> Records;
		const bool bRead = FNeoStackSessionJournal::ReadRecords(SessionId, Records);
		AsyncTask(ENamedThreads::GameThread,
			[this, SessionId, Generation, bRead, Records = MoveTemp(Records)]() mutable
			{
				if (bShutdown)
				{
					return;
				}
				FMirroredSession* Current = Sessions.Find(SessionId);
				if (!Current || Current->bReleased || Current->BackfillGeneration != Generation)
				{
					return;
				}
				if (!bRead)
				{
					UE_LOG(LogNeoStackAI, Warning,
						TEXT("[mirror] cannot read journal for backfill of %s"), *SessionId);
					return;
				}

				// Live appends can race the worker read. Merge by sequence instead
				// of resetting Pending, so a record written after the snapshot is
				// never dropped from the upload lane.
				TMap<int64, TSharedPtr<FJsonValue>> BySeq;
				auto AddUpload = [&BySeq, Current](const TSharedPtr<FJsonValue>& Value)
				{
					const TSharedPtr<FJsonObject>* Object = nullptr;
					double Seq = -1.0;
					if (Value.IsValid() && Value->TryGetObject(Object) &&
						(*Object)->TryGetNumberField(TEXT("seq"), Seq) &&
						static_cast<int64>(Seq) > Current->ServerSeq)
					{
						BySeq.Add(static_cast<int64>(Seq), Value);
					}
				};
				for (const TSharedPtr<FJsonValue>& Pending : Current->Pending)
				{
					AddUpload(Pending);
				}
				for (const TSharedPtr<FJsonValue>& Value : Records)
				{
					const TSharedPtr<FJsonObject>* Record = nullptr;
					double Seq = -1.0;
					if (Value.IsValid() && Value->TryGetObject(Record) &&
						(*Record)->TryGetNumberField(TEXT("seq"), Seq) &&
						static_cast<int64>(Seq) > Current->ServerSeq)
					{
						BySeq.Add(static_cast<int64>(Seq), ToUploadRecord(Record->ToSharedRef()));
					}
				}
				TArray<int64> Sequences;
				BySeq.GetKeys(Sequences);
				Sequences.Sort();
				Current->Pending.Reset(Sequences.Num());
				for (const int64 Seq : Sequences)
				{
					Current->Pending.Add(BySeq.FindChecked(Seq));
				}
				if (!Current->Pending.IsEmpty())
				{
					ScheduleFlush(SessionId);
				}
			});
	});
}

TSharedPtr<FJsonValue> FNeoStackSessionMirror::ToUploadRecord(const TSharedRef<FJsonObject>& JournalRecord)
{
	// {seq, ts, kind, payload} with payload = the record minus its envelope —
	// `{...payload, kind}` reconstructs the journal record on the consumer.
	TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
	for (const auto& Pair : JournalRecord->Values)
	{
		const FString Key(*Pair.Key);
		if (Key != TEXT("seq") && Key != TEXT("ts") && Key != TEXT("kind"))
		{
			Payload->SetField(Pair.Key, Pair.Value);
		}
	}
	TSharedRef<FJsonObject> Upload = MakeShared<FJsonObject>();
	Upload->SetNumberField(TEXT("seq"), JournalRecord->GetNumberField(TEXT("seq")));
	Upload->SetNumberField(TEXT("ts"), JournalRecord->GetNumberField(TEXT("ts")));
	Upload->SetStringField(TEXT("kind"), JournalRecord->GetStringField(TEXT("kind")));
	Upload->SetObjectField(TEXT("payload"), Payload);
	const int32 EncodedBytes = JsonObjectUtf8Bytes(Upload);
	if (EncodedBytes > MaxJournalRecordBytes)
	{
		// Keep the full journal record locally, but advance remote delivery with
		// a deterministic, schema-valid meta marker instead of retrying an
		// impossible frame forever. Keeping the original kind with a generic
		// payload would poison replay for every strict ACP consumer.
		const FString OriginalKind = Upload->GetStringField(TEXT("kind"));
		TSharedRef<FJsonObject> Omitted = MakeShared<FJsonObject>();
		Omitted->SetStringField(TEXT("type"), TEXT("neostackRecordOmitted"));
		Omitted->SetBoolField(TEXT("neostackOmitted"), true);
		Omitted->SetStringField(TEXT("reason"), TEXT("record_too_large"));
		Omitted->SetStringField(TEXT("originalKind"), OriginalKind);
		Omitted->SetNumberField(TEXT("originalBytes"), EncodedBytes);
		Upload->SetStringField(TEXT("kind"), TEXT("meta"));
		Upload->SetObjectField(TEXT("payload"), Omitted);
	}
	return MakeShared<FJsonValueObject>(Upload);
}

void FNeoStackSessionMirror::ScheduleFlush(const FString& SessionId)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || State->bFlushArmed)
	{
		return;
	}
	State->bFlushArmed = true;
	FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackSessionMirrorFlush"), FlushDelaySeconds,
		[this, SessionId](float) -> bool
		{
			if (!bShutdown)
			{
				if (FMirroredSession* Armed = Sessions.Find(SessionId))
				{
					Armed->bFlushArmed = false;
				}
				Flush(SessionId);
			}
			return false;
		});
}

void FNeoStackSessionMirror::Flush(const FString& SessionId)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || !bActive || !State->bRegistered || State->bUploadStalled ||
		State->Pending.IsEmpty() || State->bFlushInFlight)
	{
		return;
	}
	if (!FNeoGatewayClient::Get().IsSessionConnected(State->ServerSessionId))
	{
		// Keep the queue; the reconnect's hello re-runs backfill, which
		// rebuilds Pending above the authoritative watermark.
		return;
	}

	TArray<TSharedPtr<FJsonValue>> Batch;
	Batch.Reserve(FMath::Min(State->Pending.Num(), MaxRecordsPerBatch));
	int32 BatchBytes = 128; // append envelope, appendId, brackets, and commas
	for (const TSharedPtr<FJsonValue>& Record : State->Pending)
	{
		if (Batch.Num() >= MaxRecordsPerBatch)
		{
			break;
		}
		const int32 RecordBytes = JsonValueUtf8Bytes(Record);
		if (!Batch.IsEmpty() && BatchBytes + RecordBytes + 1 > MaxAppendBatchBytes)
		{
			break;
		}
		Batch.Add(Record);
		BatchBytes += RecordBytes + 1;
	}
	FString AppendId;
	if (!FNeoGatewayClient::Get().SendAppend(State->ServerSessionId, Batch, AppendId))
	{
		ScheduleFlush(SessionId); // socket dropped mid-flush — retain and retry
		return;
	}
	State->bFlushInFlight = true;
	State->InFlightAppendId = AppendId;
	double FirstSeq = -1.0;
	const TSharedPtr<FJsonObject>* FirstRecord = nullptr;
	if (!Batch.IsEmpty() && Batch[0].IsValid() && Batch[0]->TryGetObject(FirstRecord))
	{
		(*FirstRecord)->TryGetNumberField(TEXT("seq"), FirstSeq);
	}
	State->InFlightFirstSeq = static_cast<int64>(FirstSeq);
	if (State->LastAttemptedFirstSeq == State->InFlightFirstSeq)
	{
		++State->SameBatchAttempts;
	}
	else
	{
		State->LastAttemptedFirstSeq = State->InFlightFirstSeq;
		State->SameBatchAttempts = 1;
		State->bGapRecoveryAttempted = false;
	}
	CancelAppendAckTimeout(*State);
	State->AppendAckTimeoutTicker = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NeoStackSessionMirrorAppendAckTimeout"), AppendAckTimeoutSeconds,
		[this, SessionId, AppendId](float) -> bool
		{
			if (bShutdown)
			{
				return false;
			}
			FMirroredSession* TimedOut = Sessions.Find(SessionId);
			if (!TimedOut || !TimedOut->bFlushInFlight || TimedOut->InFlightAppendId != AppendId)
			{
				return false;
			}
			TimedOut->AppendAckTimeoutTicker.Reset();
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("[mirror] append acknowledgement timed out for %s; reconnecting"), *SessionId);
			if (TimedOut->SameBatchAttempts >= 3)
			{
				TimedOut->bFlushInFlight = false;
				TimedOut->bUploadStalled = true;
				TimedOut->LastUploadErrorCode = TEXT("APPEND_ACK_TIMEOUT");
				TimedOut->LastUploadErrorMessage = TEXT("The gateway did not acknowledge this journal batch after 3 attempts.");
				TimedOut->LastUploadErrorSeq = TimedOut->InFlightFirstSeq;
				TimedOut->InFlightAppendId.Reset();
				FNeoGatewayClient::Get().ReportReliabilityFailure(TimedOut->ServerSessionId,
					TEXT("journal_upload_stalled"), TEXT("APPEND_ACK_TIMEOUT"),
					TimedOut->LastUploadErrorMessage);
				OnRemoteStatusChanged.Broadcast();
				return false;
			}
			// Pending and the journal remain intact. The new hello carries the
			// durable watermark, clears the in-flight gate, and re-backfills only
			// records the gateway still lacks.
			FNeoGatewayClient& Gateway = FNeoGatewayClient::Get();
			Gateway.CloseSession(TimedOut->ServerSessionId);
			Gateway.OpenSession(TimedOut->ServerSessionId, TimedOut->ServerSeq);
			return false;
		});
}

void FNeoStackSessionMirror::CancelAppendAckTimeout(FMirroredSession& State)
{
	if (State.AppendAckTimeoutTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(State.AppendAckTimeoutTicker);
		State.AppendAckTimeoutTicker.Reset();
	}
}

void FNeoStackSessionMirror::PushStateIfChanged(const FString& SessionId)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || !bActive || !State->bRegistered)
	{
		return;
	}

	// Publish ONLY what the session object cannot derive from the journal:
	// the executor's config options (this machine is the source of truth for
	// a session it runs — a Mac viewing a Windows session must render the
	// Windows machine's models). Status and title are the object's own
	// derivation; publishing them is refused territory.
	const FString ConfigOptionsJson = FAgentService::Get().GetSessionConfigOptions(SessionId);
	if (ConfigOptionsJson == State->LastPushedConfigOptions)
	{
		return;
	}
	TArray<TSharedPtr<FJsonValue>> ConfigOptions;
	if (!ParseConfigOptions(ConfigOptionsJson, ConfigOptions))
	{
		return;
	}
	const TSharedRef<FJsonObject> StateObject = MakeShared<FJsonObject>();
	StateObject->SetArrayField(TEXT("configOptions"), ConfigOptions);
	if (FNeoGatewayClient::Get().SendState(State->ServerSessionId, StateObject))
	{
		State->LastPushedConfigOptions = ConfigOptionsJson;
	}
	// Send failure keeps the dirty marker; the next record or reconnect
	// retries.
}

void FNeoStackSessionMirror::ReleaseSession(FMirroredSession& State)
{
	const FString ReleasedServerId = State.ServerSessionId;
	State.ReleasedServerSessionId = ReleasedServerId;
	CancelAppendAckTimeout(State);
	State.bReleased = true;
	State.bRegistered = false;
	State.bRegistering = false;
	State.Pending.Reset();
	State.bFlushInFlight = false;
	State.InFlightAppendId.Reset();
	State.InFlightFirstSeq = -1;
	if (!ReleasedServerId.IsEmpty())
	{
		PickupsInFlight.Remove(ReleasedServerId);
		FNeoGatewayClient::Get().CloseSession(ReleasedServerId);
		// Terminal release means this local copy is now a fork. Unbind it so a
		// future assignment for the same server chat can be adopted afresh.
		State.ServerSessionId.Reset();
	}
	OnRemoteStatusChanged.Broadcast();
}

bool FNeoStackSessionMirror::StopRemoteControl(const FString& SessionId)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || State->ServerSessionId.IsEmpty() || State->bReleased)
	{
		return false;
	}
	const FString ServerId = State->ServerSessionId;
	FNeoGatewayClient::Get().RejectAssignment(ServerId, TEXT("released by editor"));
	State->ReleaseReason = TEXT("released by editor");
	State->RemoteOrigin.Reset();
	State->bRemoteControlled = false;
	State->bRemoteTurnInFlight = false;
	ReleaseSession(*State);
	return true;
}
