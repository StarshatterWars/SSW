// Copyright 2026 Betide Studio. All Rights Reserved.

// Remote half of the session mirror: the gateway command inbox
// (prompt/cancel/set_config/permission_response), assigned-session pickup,
// and adoption of chats started on other surfaces. Journal intake + uploads
// live in NeoStackSessionMirror.cpp / NeoStackSessionMirrorUpload.cpp.

#include "NeoStackSessionMirror.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"

#include "ACPAgentManager.h"
#include "AgentService.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackSessionJournal.h"
#include "UserPreferencesSubsystem.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
	// Adoption replay caps, matching the shared viewer-replay bounds: a
	// huge journal must not balloon adoption memory. A truncated adoption
	// still works — the journal seed just starts later, and every seq the
	// executor appends stays above the server watermark either way.
	constexpr int32 AdoptMaxRecords = 5000;
	constexpr int32 AdoptMaxBytes = 8 * 1024 * 1024;

	bool ActionWasAccepted(const FString& ResultJson)
	{
		TSharedPtr<FJsonObject> Result;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
		bool bAccepted = false;
		return FJsonSerializer::Deserialize(Reader, Result) && Result.IsValid() &&
			Result->TryGetBoolField(TEXT("accepted"), bAccepted) && bAccepted;
	}

	/** errorCode from a service action result ("runtime_unavailable", …). */
	FString ActionErrorCode(const FString& ResultJson)
	{
		TSharedPtr<FJsonObject> Result;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
		FString Code;
		if (FJsonSerializer::Deserialize(Reader, Result) && Result.IsValid())
		{
			Result->TryGetStringField(TEXT("errorCode"), Code);
		}
		return Code;
	}

	/** Human-facing message from a service action result. */
	FString ActionErrorMessage(const FString& ResultJson)
	{
		TSharedPtr<FJsonObject> Result;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
		FString Message;
		if (FJsonSerializer::Deserialize(Reader, Result) && Result.IsValid())
		{
			Result->TryGetStringField(TEXT("message"), Message);
		}
		return Message;
	}

	/** First installed ACP agent (chat-gateway agents can't mirror). The
	 *  gateway assignment carries no agent choice yet, so a fresh assigned
	 *  chat runs the editor's default agent. */
	FString DefaultLocalAgentName()
	{
		FACPAgentManager& AgentMgr = FACPAgentManager::Get();
		for (const FString& Name : AgentMgr.GetAvailableAgentNames())
		{
			if (!AgentMgr.IsChatGatewayAgent(Name))
			{
				return Name;
			}
		}
		return FString();
	}
}

// ── Gateway session-socket delegates ────────────────────────────────────

FString FNeoStackSessionMirror::SessionIdForChat(const FString& ChatId) const
{
	for (const auto& Pair : Sessions)
	{
		if (Pair.Value.ServerSessionId == ChatId)
		{
			return Pair.Key;
		}
	}
	return FString();
}

void FNeoStackSessionMirror::HandleGatewaySessionOpened(const FString& ChatId, int64 ServerLastSeq)
{
	if (bShutdown)
	{
		return;
	}
	const FString SessionId = SessionIdForChat(ChatId);
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || State->bReleased)
	{
		return;
	}
	PickupsInFlight.Remove(ChatId);
	State->bRegistering = false;
	State->bRegistered = true;
	CancelAppendAckTimeout(*State);
	// Any unacknowledged batch remains in the journal. Rebuild it above the
	// authoritative watermark and use a fresh append id after reconnect.
	State->bFlushInFlight = false;
	State->InFlightAppendId.Reset();
	// hello.lastSeq is the authoritative upload watermark — an optimistic
	// advance lost to a dropped socket rewinds here and backfill re-queues.
	State->ServerSeq = ServerLastSeq;
	UE_LOG(LogNeoStackAI, Log, TEXT("[mirror] session %s attached as executor of %s (watermark %lld)"),
		*SessionId, *ChatId, ServerLastSeq);
	OnRemoteStatusChanged.Broadcast();
	BackfillFromJournal(SessionId);
	PushStateIfChanged(SessionId);
	// Anything still held from before the (re)connect goes now.
	DrainCommandQueue(SessionId);
}

void FNeoStackSessionMirror::HandleGatewayAppendAck(
	const FString& ChatId,
	const FString& AppendId,
	int64 AcceptedThroughSeq)
{
	const FString SessionId = SessionIdForChat(ChatId);
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || !State->bFlushInFlight || State->InFlightAppendId != AppendId)
	{
		return;
	}
	CancelAppendAckTimeout(*State);
	State->Pending.RemoveAll([AcceptedThroughSeq](const TSharedPtr<FJsonValue>& Value)
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		double Seq = -1.0;
		return Value.IsValid() && Value->TryGetObject(Row) &&
			(*Row)->TryGetNumberField(TEXT("seq"), Seq) && static_cast<int64>(Seq) <= AcceptedThroughSeq;
	});
	State->ServerSeq = FMath::Max(State->ServerSeq, AcceptedThroughSeq);
	State->bFlushInFlight = false;
	State->InFlightAppendId.Reset();
	State->InFlightFirstSeq = -1;
	State->SameBatchAttempts = 0;
	State->LastAttemptedFirstSeq = -1;
	State->bGapRecoveryAttempted = false;
	State->LastUploadErrorCode.Reset();
	State->LastUploadErrorMessage.Reset();
	State->LastUploadErrorSeq = -1;
	OnRemoteStatusChanged.Broadcast();
	if (!State->Pending.IsEmpty())
	{
		ScheduleFlush(SessionId);
	}
}

void FNeoStackSessionMirror::HandleGatewayAppendFailed(
	const FString& ChatId,
	const FString& AppendId,
	const FString& Code,
	const FString& Message)
{
	const FString SessionId = SessionIdForChat(ChatId);
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || !State->bFlushInFlight || State->InFlightAppendId != AppendId)
	{
		return;
	}
	CancelAppendAckTimeout(*State);
	State->bFlushInFlight = false;
	State->InFlightAppendId.Reset();
	State->LastUploadErrorCode = Code;
	State->LastUploadErrorMessage = Message.IsEmpty() ? Code : Message;
	State->LastUploadErrorSeq = State->InFlightFirstSeq;

	if (Code == TEXT("JOURNAL_GAP") && !State->bGapRecoveryAttempted && State->SameBatchAttempts < 3)
	{
		State->bGapRecoveryAttempted = true;
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("[mirror] journal gap for %s at seq %lld; rebuilding once from the gateway watermark"),
			*SessionId, State->InFlightFirstSeq);
		FNeoGatewayClient& Gateway = FNeoGatewayClient::Get();
		Gateway.CloseSession(ChatId);
		Gateway.OpenSession(ChatId, State->ServerSeq);
		return;
	}

	FNeoGatewayClient::Get().ReportReliabilityFailure(ChatId,
		TEXT("journal_append_rejected"), Code, State->LastUploadErrorMessage);
	State->bUploadStalled = true;
	UE_LOG(LogNeoStackAI, Error,
		TEXT("[mirror] journal upload stalled for %s at seq %lld: %s %s"),
		*SessionId, State->LastUploadErrorSeq, *Code, *State->LastUploadErrorMessage);
	OnRemoteStatusChanged.Broadcast();
}

void FNeoStackSessionMirror::HandleGatewaySessionCommands(const FString& ChatId, const TArray<TSharedPtr<FJsonValue>>& Commands)
{
	if (bShutdown)
	{
		return;
	}
	const FString SessionId = SessionIdForChat(ChatId);
	if (!SessionId.IsEmpty())
	{
		DispatchCommands(SessionId, Commands);
	}
}

void FNeoStackSessionMirror::HandleGatewaySessionClosed(
	const FString& ChatId,
	bool bTerminal,
	const FString& Code,
	const FString& Reason)
{
	if (bShutdown || !bTerminal)
	{
		// Non-terminal closes reconnect inside FNeoGatewayClient; the next
		// hello re-runs backfill. Nothing to do here.
		return;
	}
	const FString SessionId = SessionIdForChat(ChatId);
	if (FMirroredSession* State = Sessions.Find(SessionId))
	{
		// SUPERSEDED: another device took the executor role (a handoff away
		// from this editor). FORBIDDEN: access revoked. Either way the local
		// copy stays usable but is a fork from here on.
		UE_LOG(LogNeoStackAI, Log, TEXT("[mirror] session %s released (%s)"), *SessionId, *Reason);
		// Already-connected sockets receive SESSION_DELETED. A reconnect after
		// the tombstone exists deliberately uses the backward-compatible
		// terminal FORBIDDEN code, with this exact owner-only reason.
		const bool bSessionDeleted = Code == TEXT("SESSION_DELETED") ||
			(Code == TEXT("FORBIDDEN") && Reason == TEXT("Session was deleted"));
		if (bSessionDeleted)
		{
			State->bJournalDeletePending = true;
			TryQueueJournalDeletion(SessionId, *State);
		}
		ReleaseSession(*State);
	}
}

bool FNeoStackSessionMirror::TryQueueJournalDeletion(
	const FString& SessionId,
	FMirroredSession& State)
{
	const bool bDurable = State.Journal.IsValid()
		? State.Journal->Delete()
		: FNeoStackSessionJournal::DeleteClosed(SessionId);
	if (!bDurable)
	{
		State.bJournalDeletePending = true;
		State.bUploadStalled = true;
		State.LastUploadErrorCode = TEXT("JOURNAL_DELETE_INTENT_FAILED");
		State.LastUploadErrorMessage = TEXT("Could not persist journal deletion; retrying");
		UE_LOG(LogNeoStackAI, Error,
			TEXT("[mirror] journal deletion intent for %s was not durable; retrying"),
			*SessionId);
		return false;
	}
	State.bJournalDeletePending = false;
	State.Journal.Reset();
	return true;
}

// ── Command dispatch (transport-independent) ────────────────────────────

void FNeoStackSessionMirror::DispatchCommands(const FString& SessionId, const TArray<TSharedPtr<FJsonValue>>& Commands)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || State->bReleased)
	{
		return;
	}
	// Retain first, dispatch second: a command that cannot run YET (the
	// agent process is still starting) must survive in order and retry, not
	// depend on the gateway redelivering after a socket bounce.
	for (const TSharedPtr<FJsonValue>& Value : Commands)
	{
		const TSharedPtr<FJsonObject>* Command = nullptr;
		double Seq = 0.0;
		if (!Value.IsValid() || !Value->TryGetObject(Command) ||
			!(*Command)->TryGetNumberField(TEXT("seq"), Seq))
		{
			continue;
		}
		const int64 CommandSeq = static_cast<int64>(Seq);
		if (CommandSeq <= State->LastCommandSeq)
		{
			continue; // already dispatched (unacked redelivery)
		}
		const bool bAlreadyQueued = State->CommandQueue.ContainsByPredicate(
			[CommandSeq](const TSharedPtr<FJsonValue>& Queued)
			{
				const TSharedPtr<FJsonObject>* Existing = nullptr;
				double ExistingSeq = 0.0;
				return Queued.IsValid() && Queued->TryGetObject(Existing) &&
					(*Existing)->TryGetNumberField(TEXT("seq"), ExistingSeq) &&
					static_cast<int64>(ExistingSeq) == CommandSeq;
			});
		if (!bAlreadyQueued)
		{
			State->CommandQueue.Add(Value);
		}
	}
	DrainCommandQueue(SessionId);
}

void FNeoStackSessionMirror::DrainCommandQueue(const FString& SessionId)
{
	TArray<int64> DispatchedSeqs;
	for (;;)
	{
		// Re-resolved every pass: DispatchCommand re-enters the mirror (a
		// remote prompt journals its write-ahead record) and can grow the
		// Sessions map, invalidating any held pointer.
		FMirroredSession* State = Sessions.Find(SessionId);
		if (!State || State->bReleased || State->CommandQueue.IsEmpty())
		{
			break;
		}
		const TSharedPtr<FJsonValue> Value = State->CommandQueue[0];
		const TSharedPtr<FJsonObject>* Command = nullptr;
		double Seq = 0.0;
		FString Kind;
		FString Origin;
		if (!Value.IsValid() || !Value->TryGetObject(Command) ||
			!(*Command)->TryGetNumberField(TEXT("seq"), Seq) ||
			!(*Command)->TryGetStringField(TEXT("kind"), Kind))
		{
			State->CommandQueue.RemoveAt(0);
			continue;
		}
		const int64 CommandSeq = static_cast<int64>(Seq);
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		(*Command)->TryGetObjectField(TEXT("payload"), Payload);
		(*Command)->TryGetStringField(TEXT("origin"), Origin);

		const ECommandDispatchOutcome Outcome =
			DispatchCommand(SessionId, CommandSeq, Kind, Origin, Payload ? *Payload : nullptr);

		State = Sessions.Find(SessionId);
		if (!State || State->bReleased)
		{
			break;
		}
		if (Outcome == ECommandDispatchOutcome::Retry)
		{
			// Transient: keep the command (and everything behind it, order
			// preserved) and retry shortly — readiness signals also drain.
			if (!State->bCommandRetryArmed)
			{
				State->bCommandRetryArmed = true;
				FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackSessionMirrorCommandRetry"), 2.0f,
					[this, SessionId](float) -> bool
					{
						if (!bShutdown)
						{
							if (FMirroredSession* Armed = Sessions.Find(SessionId))
							{
								Armed->bCommandRetryArmed = false;
							}
							DrainCommandQueue(SessionId);
						}
						return false;
					});
			}
			break;
		}
		// Dispatched — or Failed permanently, which acks too: a command that
		// can never succeed must not wedge the queue behind it (the failure
		// was already surfaced by DispatchCommand).
		State->CommandQueue.RemoveAt(0);
		State->LastCommandSeq = CommandSeq;
		DispatchedSeqs.Add(CommandSeq);
	}
	if (!DispatchedSeqs.IsEmpty())
	{
		AckCommands(SessionId, DispatchedSeqs);
	}
}

FNeoStackSessionMirror::ECommandDispatchOutcome FNeoStackSessionMirror::DispatchCommand(
	const FString& SessionId, int64 CommandSeq, const FString& Kind, const FString& Origin, const TSharedPtr<FJsonObject>& Payload)
{
	UE_LOG(LogNeoStackAI, Log, TEXT("[mirror] remote command %s (seq %lld) for session %s"), *Kind, CommandSeq, *SessionId);

	if (Kind == TEXT("prompt") && Payload.IsValid())
	{
		// v1 remote prompts: concatenate the text blocks. Routed through the
		// same service path the WebUI uses, so the user turn is persisted and
		// journaled (write-ahead prompt record) like a local send.
		FString Text;
		const TArray<TSharedPtr<FJsonValue>>* Blocks = nullptr;
		if (Payload->TryGetArrayField(TEXT("prompt"), Blocks))
		{
			for (const TSharedPtr<FJsonValue>& BlockValue : *Blocks)
			{
				const TSharedPtr<FJsonObject>* Block = nullptr;
				FString BlockText;
				if (BlockValue->TryGetObject(Block) && (*Block)->TryGetStringField(TEXT("text"), BlockText))
				{
					if (!Text.IsEmpty())
					{
						Text += TEXT("\n");
					}
					Text += BlockText;
				}
			}
		}
		if (Text.IsEmpty())
		{
			return ECommandDispatchOutcome::Failed;
		}
		const FString Result = FAgentService::Get().SendPrompt(SessionId, Text);
		if (!ActionWasAccepted(Result))
		{
			const FString Code = ActionErrorCode(Result);
			// The runtime not being attached yet is the normal state for the
			// first seconds of a fresh pickup — hold the prompt and retry.
			if (Code == TEXT("runtime_unavailable"))
			{
				UE_LOG(LogNeoStackAI, Log,
					TEXT("[mirror] prompt for %s waiting on the runtime — will retry"), *SessionId);
				return ECommandDispatchOutcome::Retry;
			}
			// Permanent refusal: surface it IN the transcript so every
			// surface sees why nothing answered, then let the queue move on.
			UE_LOG(LogNeoStackAI, Warning, TEXT("[mirror] remote prompt failed for %s: %s"), *SessionId, *Result);
			FMirroredSession* State = Sessions.Find(SessionId);
			if (State)
			{
				State->RemoteOrigin = Origin;
				State->bRemoteControlled = true;
				State->bRemoteTurnInFlight = true;
			}
			const FString Message = ActionErrorMessage(Result);
			TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
			Record->SetStringField(TEXT("kind"), TEXT("turnError"));
			Record->SetStringField(TEXT("type"), TEXT("turnError"));
			Record->SetStringField(TEXT("message"), Message.IsEmpty()
				? FString(TEXT("The editor could not run this message."))
				: Message);
			AppendRecord(SessionId, State ? State->AgentName : FString(), Record);
			return ECommandDispatchOutcome::Failed;
		}
		// The in-editor composer renders its own user bubble; a remote prompt
		// has no composer, so an open chat pane would show the agent answering
		// a question that is not on screen. Push the user turn as a display
		// update (SendPrompt already persisted it — flag stops a double-add).
		{
			const FMirroredSession* State = Sessions.Find(SessionId);
			FACPSessionUpdate UserTurn;
			UserTurn.SessionId = SessionId;
			UserTurn.UpdateType = EACPUpdateType::UserMessageChunk;
			// SendPrompt persists the trimmed text — display the same bytes.
			UserTurn.TextChunk = Text.TrimStartAndEnd();
			UserTurn.bAlreadyPersisted = true;
			FACPAgentManager::Get().OnAgentMessage.Broadcast(
				SessionId, State ? State->AgentName : FString(), UserTurn);
		}
		{
			const FString Source = Origin == TEXT("mobile") ? TEXT("mobile")
				: (Origin == TEXT("web") ? TEXT("web") : TEXT("another device"));
			FNotificationInfo Info(FText::FromString(TEXT("Remote control started")));
			Info.SubText = FText::FromString(FString::Printf(TEXT("A prompt from %s is running in this editor."), *Source));
			Info.ExpireDuration = 4.0f;
			FSlateNotificationManager::Get().AddNotification(Info);
			OnRemoteStatusChanged.Broadcast();
		}
		return ECommandDispatchOutcome::Dispatched;
	}
	else if (Kind == TEXT("cancel"))
	{
		// Cancelling an already-finished turn is an idempotent success.
		FAgentService::Get().CancelPrompt(SessionId);
		return ECommandDispatchOutcome::Dispatched;
	}
	else if (Kind == TEXT("set_config") && Payload.IsValid())
	{
		FString ConfigId;
		if (Payload->TryGetStringField(TEXT("configId"), ConfigId))
		{
			// String value ids and boolean toggles ride the same command. Preserve
			// the JSON scalar type because ACP boolean config values are not strings.
			const TSharedPtr<FJsonValue> ValueField = Payload->TryGetField(TEXT("value"));
			if (ValueField.IsValid()
				&& (ValueField->Type == EJson::String || ValueField->Type == EJson::Boolean))
			{
				FString ValueJson;
				const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ValueJson);
				FJsonSerializer::Serialize(ValueField.ToSharedRef(), TEXT(""), Writer);
				const FString Result =
					FAgentService::Get().SetSessionConfigOption(SessionId, ConfigId, ValueJson);
				if (ActionWasAccepted(Result))
				{
					return ECommandDispatchOutcome::Dispatched;
				}
				// A draft's config picks are ordered BEFORE its first prompt and
				// often land while the agent process is still starting. Keep the
				// command unacknowledged in the durable gateway queue until it
				// applies; a crash then redelivers the config before the prompt.
				if (ActionErrorCode(Result) == TEXT("session_not_ready"))
				{
					UE_LOG(LogNeoStackAI, Log,
						TEXT("[mirror] config %s for %s waiting on the session — will retry"),
						*ConfigId, *SessionId);
					return ECommandDispatchOutcome::Retry;
				}
				UE_LOG(LogNeoStackAI, Warning, TEXT("[mirror] set_config %s failed for %s: %s"),
					*ConfigId, *SessionId, *Result);
			}
		}
		// A config that cannot apply is a lost preference, not a lost
		// message — never worth blocking the queue for.
		return ECommandDispatchOutcome::Failed;
	}
	else if (Kind == TEXT("permission_response") && Payload.IsValid())
	{
		// Remote answer (web card) → the same client entry point the in-editor
		// card uses; first answer wins, the loser is a no-op.
		FString RequestId;
		if (!Payload->TryGetStringField(TEXT("requestId"), RequestId))
		{
			return ECommandDispatchOutcome::Failed;
		}
		FString OptionId;
		const TSharedPtr<FJsonObject>* Outcome = nullptr;
		FString OutcomeKind;
		if (Payload->TryGetObjectField(TEXT("outcome"), Outcome) &&
			(*Outcome)->TryGetStringField(TEXT("outcome"), OutcomeKind) && OutcomeKind == TEXT("selected"))
		{
			(*Outcome)->TryGetStringField(TEXT("optionId"), OptionId);
		}
		if (OptionId.IsEmpty())
		{
			// Empty option id = cancelled outcome on the wire.
			if (FRuntimeHostSessionBridge::Get().HasLiveSession(SessionId))
			{
				FRuntimeHostSessionBridge::Get().RespondToPermission(SessionId, RequestId, FString());
				return ECommandDispatchOutcome::Dispatched;
			}
			return ECommandDispatchOutcome::Failed;
		}
		else
		{
			const FMirroredSession* State = Sessions.Find(SessionId);
			FACPAgentManager::Get().RespondToPermissionRequestForSession(
				SessionId, State ? State->AgentName : FString(), RequestId, OptionId);
			return State ? ECommandDispatchOutcome::Dispatched : ECommandDispatchOutcome::Failed;
		}
	}
	// Unknown command kinds can never succeed on this build — acking them is
	// the only move that keeps everything behind them deliverable.
	UE_LOG(LogNeoStackAI, Warning, TEXT("[mirror] unsupported command kind %s (seq %lld) for %s"),
		*Kind, CommandSeq, *SessionId);
	return ECommandDispatchOutcome::Failed;
}

void FNeoStackSessionMirror::AckCommands(const FString& SessionId, const TArray<int64>& Seqs)
{
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State)
	{
		return;
	}
	// Send failure is fine: LastCommandSeq keeps the redelivery from
	// re-executing, and the redelivered batch's dispatch re-acks.
	FNeoGatewayClient::Get().SendAck(State->ServerSessionId, Seqs);
}

// ── Assigned-session pickup + adoption ──────────────────────────────────

void FNeoStackSessionMirror::HandleAssignedSessions(const TArray<FString>& ChatIds)
{
	if (!bInitialized || bShutdown || !bActive)
	{
		return;
	}
	if (const UUserPreferencesSubsystem* Prefs = UUserPreferencesSubsystem::Get(); Prefs && !Prefs->bAcceptRemoteSessions)
	{
		for (const FString& ChatId : ChatIds)
		{
			if (!ChatId.IsEmpty())
			{
				RejectAssigned(ChatId, TEXT("Remote sessions are disabled in this editor."));
			}
		}
		return;
	}
	for (const FString& ChatId : ChatIds)
	{
		if (ChatId.IsEmpty() || PickupsInFlight.Contains(ChatId) || !SessionIdForChat(ChatId).IsEmpty())
		{
			continue;
		}
		PickupsInFlight.Add(ChatId);
		FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackSessionMirrorPickupTimeout"), 60.0f,
			[this, ChatId](float) -> bool
			{
				if (!bShutdown && PickupsInFlight.Remove(ChatId) > 0)
				{
					UE_LOG(LogNeoStackAI, Warning,
						TEXT("[mirror] pickup guard expired for %s; allowing a fresh offer"), *ChatId);
				}
				return false;
			});

		// One replay decides the path: empty journal = fresh web-initiated
		// chat, anything else = a chat that lived on another surface and is
		// being continued in this editor.
		FNeoGatewayClient::Get().FetchReplay(ChatId, AdoptMaxRecords, AdoptMaxBytes,
			[this, ChatId](bool bOk, const TArray<TSharedPtr<FJsonValue>>& Rows, int64 ServerLastSeq)
			{
				if (bShutdown)
				{
					return;
				}
				if (!bOk)
				{
					// Transient — drop the guard; the DeviceDO re-offers
					// unclaimed work on reconnect, and claimed-but-unadopted
					// costs nothing server-side.
					PickupsInFlight.Remove(ChatId);
					return;
				}
				if (Rows.IsEmpty())
				{
					PickupFresh(ChatId);
				}
				else
				{
					AdoptAssigned(ChatId, Rows, ServerLastSeq);
				}
			});
	}
}

void FNeoStackSessionMirror::PickupFresh(const FString& ChatId)
{
	const FString AssignedWorkspaceId =
		FNeoGatewayClient::Get().GetAssignedLocalWorkspaceId(ChatId);
	if (!AssignedWorkspaceId.IsEmpty() &&
		AssignedWorkspaceId != FNeoGatewayClient::LocalWorkspaceId())
	{
		RejectAssigned(ChatId, FString::Printf(
			TEXT("This editor has %s open, not the project you picked."),
			FApp::GetProjectName()));
		return;
	}

	// An explicit agent choice is an identity constraint, not a hint. Only an
	// older assignment with no agent id may use the editor's default.
	FString AgentName;
	const FString AssignedAgentId = FNeoGatewayClient::Get().GetAssignedAgentId(ChatId);
	if (!AssignedAgentId.IsEmpty())
	{
		AgentName = ResolveLocalAgentName(AssignedAgentId);
		if (AgentName.IsEmpty())
		{
			RejectAssigned(ChatId, FString::Printf(
				TEXT("%s is not installed in this editor."), *AssignedAgentId));
			return;
		}
	}
	if (AgentName.IsEmpty())
	{
		AgentName = DefaultLocalAgentName();
	}
	if (AgentName.IsEmpty())
	{
		RejectAssigned(ChatId, TEXT("No ACP agent is installed in this editor."));
		return;
	}

	// CreateSession is synchronous (the ACP process spawn is async underneath),
	// so the mirror state below is seeded before any journal record can fire —
	// the pickup owns the web-created chat and auto-register cannot duplicate it.
	FString LocalSessionId;
	{
		TSharedPtr<FJsonObject> Result;
		const FString ResultJson = FAgentService::Get().CreateSession(AgentName);
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
		if (FJsonSerializer::Deserialize(Reader, Result) && Result.IsValid())
		{
			Result->TryGetStringField(TEXT("sessionId"), LocalSessionId);
		}
	}
	if (LocalSessionId.IsEmpty())
	{
		RejectAssigned(ChatId, FString::Printf(
			TEXT("Could not start a %s session in this editor."), *AgentName));
		return;
	}

	FMirroredSession* State = EnsureSession(LocalSessionId, AgentName);
	State->ServerSessionId = ChatId;
	State->bRemoteControlled = true;
	State->bRegistering = true; // attach in flight — suppress auto-register
	// Eager journal so the attach's backfill uploads the seq-0 meta record.
	if (!EnsureJournalOpen(LocalSessionId, *State))
	{
		return; // EnsureJournalOpen surfaced and rejected the pickup.
	}
	FNeoGatewayClient::Get().OpenSession(ChatId, /*SinceSeq*/ -1);
}

void FNeoStackSessionMirror::AdoptAssigned(const FString& ChatId, const TArray<TSharedPtr<FJsonValue>>& Rows, int64 ServerLastSeq)
{
	// The seq-0 meta record names the agent the chat ran on.
	FString AgentId;
	if (!Rows.IsEmpty())
	{
		const TSharedPtr<FJsonObject>* Row = nullptr;
		const TSharedPtr<FJsonObject>* Payload = nullptr;
		const TSharedPtr<FJsonObject>* Meta = nullptr;
		if (Rows[0].IsValid() && Rows[0]->TryGetObject(Row) &&
			(*Row)->TryGetObjectField(TEXT("payload"), Payload) &&
			(*Payload)->TryGetObjectField(TEXT("meta"), Meta))
		{
			(*Meta)->TryGetStringField(TEXT("agentId"), AgentId);
		}
	}
	FString AgentName = AgentId.IsEmpty() ? FString() : ResolveLocalAgentName(AgentId);
	if (AgentName.IsEmpty())
	{
		// The chat's own agent isn't installed here — the default agent can
		// still continue the transcript (fresh process either way).
		AgentName = DefaultLocalAgentName();
	}
	if (AgentName.IsEmpty())
	{
		RejectAssigned(ChatId, TEXT("No ACP agent is installed in this editor."));
		return;
	}

	FString LocalSessionId;
	{
		TSharedPtr<FJsonObject> Result;
		const FString ResultJson = FAgentService::Get().CreateSession(AgentName);
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
		if (FJsonSerializer::Deserialize(Reader, Result) && Result.IsValid())
		{
			Result->TryGetStringField(TEXT("sessionId"), LocalSessionId);
		}
	}
	if (LocalSessionId.IsEmpty())
	{
		RejectAssigned(ChatId, FString::Printf(
			TEXT("Could not start a %s session in this editor."), *AgentName));
		return;
	}

	FMirroredSession* State = EnsureSession(LocalSessionId, AgentName);
	State->ServerSessionId = ChatId;
	State->bRemoteControlled = true;
	State->bRegistering = true;

	// Seed the local journal from the server's history so this editor renders
	// the whole conversation and future appends continue above the watermark.
	// The agent process itself starts fresh: the transcript continues, the
	// model's working memory does not.
	TSharedPtr<FNeoStackSessionJournal> Journal = MakeShared<FNeoStackSessionJournal>();
	if (Journal->CreateFromServerRows(LocalSessionId, Rows))
	{
		State->Journal = Journal;
		// A transcript whose last turn never closed came from an executor
		// that died mid-turn. This editor is the executor now — close the
		// stale turn (the record uploads above the watermark, so the server
		// and every viewer drop back to idle too).
		if (JournalHasUnclosedTurn(LocalSessionId))
		{
			AppendForcedTurnEnd(LocalSessionId, AgentName, /*bReconciled*/ true);
			State = Sessions.Find(LocalSessionId);
			if (!State)
			{
				return;
			}
		}
	}
	else
	{
		// Seed failed (exists/disk): fall back to a fresh journal; uploads
		// still stay above the server watermark via ServerSeq.
		if (!EnsureJournalOpen(LocalSessionId, *State))
		{
			return; // EnsureJournalOpen surfaced and rejected the pickup.
		}
	}
	State->ServerSeq = ServerLastSeq;

	UE_LOG(LogNeoStackAI, Log, TEXT("[mirror] adopting chat %s as %s (%s, %d replayed records)"),
		*ChatId, *LocalSessionId, *AgentName, Rows.Num());
	FNeoGatewayClient::Get().OpenSession(ChatId, ServerLastSeq);
}

void FNeoStackSessionMirror::RejectAssigned(const FString& ServerId, const FString& Message)
{
	PickupsInFlight.Remove(ServerId);
	const FString VisibleError = FString::Printf(TEXT("Declined a remote session: %s"), *Message);
	if (FRecentRejection* Existing = RecentRejections.FindByPredicate(
		[&ServerId](const FRecentRejection& Rejection) { return Rejection.ChatId == ServerId; }))
	{
		Existing->Error = VisibleError;
	}
	else
	{
		if (RecentRejections.Num() >= 16)
		{
			RecentRejections.RemoveAt(0);
		}
		RecentRejections.Add({ServerId, VisibleError});
	}
	UE_LOG(LogNeoStackAI, Warning, TEXT("[mirror] %s (%s)"), *VisibleError, *ServerId);
	FNotificationInfo Info(FText::FromString(VisibleError));
	Info.ExpireDuration = 8.0f;
	Info.bUseLargeFont = false;
	FSlateNotificationManager::Get().AddNotification(Info);
	OnRemoteStatusChanged.Broadcast();
	// The catalog row flips to error with this message — that's what un-hangs
	// the initiating surface's spinner.
	FNeoGatewayClient::Get().RejectAssignment(ServerId, Message);
	FNeoGatewayClient::Get().ReportReliabilityFailure(ServerId,
		TEXT("assignment_rejected"), TEXT("ASSIGNMENT_REJECTED"), Message);
}

FString FNeoStackSessionMirror::ResolveLocalAgentName(const FString& AgentId)
{
	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	for (const FString& Name : AgentMgr.GetAvailableAgentNames())
	{
		if (AgentMgr.IsChatGatewayAgent(Name))
		{
			continue; // ACP sessions only
		}
		if (ProductAgentIdFor(Name) == AgentId)
		{
			return Name;
		}
	}
	return FString();
}
