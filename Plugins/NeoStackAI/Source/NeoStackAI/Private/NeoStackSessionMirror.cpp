// Copyright 2026 Betide Studio. All Rights Reserved.

// Journal intake + upload half of the session mirror. The remote command
// channel and assigned-session pickup live in NeoStackSessionMirrorRemote.cpp.

#include "NeoStackSessionMirror.h"

#include "Async/Async.h"
#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "Misc/Paths.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "AgentService.h"
#include "Framework/Notifications/NotificationManager.h"
#include "NeoStackDeviceLink.h"
#include "NeoStackSessionJournal.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
	constexpr float RemotePollSeconds = 3.0f;

	const TCHAR* RemoteMirrorLabel(bool bReleased, bool bStalled)
	{ return bReleased ? TEXT("released") : bStalled ? TEXT("stalled") : TEXT("ok"); }
	const FString& RemoteMirrorError(const FString& UploadError, const FString& ReleaseReason)
	{ return UploadError.IsEmpty() ? ReleaseReason : UploadError; }

	const TCHAR* StatusForRecordKind(const FString& Kind)
	{
		if (Kind == TEXT("prompt"))
		{
			return TEXT("active");
		}
		if (Kind == TEXT("turnEnd") || Kind == TEXT("turnError"))
		{
			return TEXT("idle");
		}
		return nullptr;
	}
}

FNeoStackSessionMirror& FNeoStackSessionMirror::Get()
{
	static FNeoStackSessionMirror Instance;
	return Instance;
}

void FNeoStackSessionMirror::Initialize()
{
	check(IsInGameThread());
	if (bInitialized)
	{
		return;
	}
	bInitialized = true;
	DeviceId = FNeoStackDeviceLink::Get().GetDeviceId();
	ConnectionId = FNeoStackDeviceLink::Get().GetConnectionId();

	AuthChangedHandle = FNeoStackAIModule::GetAuthManager().OnStateChanged.AddLambda([this]()
	{
		HandleAuthChanged();
	});

	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	PromptSentHandle = AgentMgr.OnAgentPromptSent.AddRaw(this, &FNeoStackSessionMirror::HandlePromptSent);
	RawUpdateHandle = AgentMgr.OnAgentRawSessionUpdate.AddRaw(this, &FNeoStackSessionMirror::HandleRawUpdate);
	RawPermissionRequestHandle = AgentMgr.OnAgentRawPermissionRequest.AddRaw(this, &FNeoStackSessionMirror::HandleRawPermissionRequest);
	PermissionResolvedHandle = AgentMgr.OnAgentPermissionResolved.AddRaw(this, &FNeoStackSessionMirror::HandlePermissionResolved);
	PromptCompleteHandle = AgentMgr.OnAgentPromptComplete.AddRaw(this, &FNeoStackSessionMirror::HandlePromptComplete);
	AgentErrorHandle = AgentMgr.OnAgentError.AddRaw(this, &FNeoStackSessionMirror::HandleAgentError);
	AgentStateChangedHandle = AgentMgr.OnAgentStateChanged.AddRaw(this, &FNeoStackSessionMirror::HandleAgentStateChanged);
	ConfigOptionsAvailableHandle = FAgentService::Get().OnConfigOptionsAvailable.AddRaw(
		this, &FNeoStackSessionMirror::HandleConfigOptionsAvailable);

	FNeoGatewayClient& Gateway = FNeoGatewayClient::Get();
	AssignmentsHandle = Gateway.OnAssignments.AddRaw(this, &FNeoStackSessionMirror::HandleAssignedSessions);
	SessionOpenedHandle = Gateway.OnSessionOpened.AddRaw(this, &FNeoStackSessionMirror::HandleGatewaySessionOpened);
	SessionCommandsHandle = Gateway.OnSessionCommands.AddRaw(this, &FNeoStackSessionMirror::HandleGatewaySessionCommands);
	AppendAckHandle = Gateway.OnAppendAck.AddRaw(this, &FNeoStackSessionMirror::HandleGatewayAppendAck);
	AppendFailedHandle = Gateway.OnAppendFailed.AddRaw(this, &FNeoStackSessionMirror::HandleGatewayAppendFailed);
	SessionClosedHandle = Gateway.OnSessionClosed.AddRaw(this, &FNeoStackSessionMirror::HandleGatewaySessionClosed);

	// The socket replaced the remote poll; the ticker only sweeps journals
	// whose streamed appends were page-cache-only.
	PollTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackSessionMirrorPoll"), RemotePollSeconds,
		[this](float) -> bool
		{
			FlushJournals();
			return true;
		});
	NextJournalPruneAtSeconds = FPlatformTime::Seconds();

	HandleAuthChanged();
}

void FNeoStackSessionMirror::Shutdown()
{
	if (bShutdown || !bInitialized)
	{
		return;
	}

	// Settle open turns BEFORE tearing anything down: without a closing
	// record every other surface
	// keeps this session "active" (live stop button included) until the next
	// editor launch reconciles the journal.
	for (auto& Pair : Sessions)
	{
		if (Pair.Value.bTurnActive && !Pair.Value.bReleased)
		{
			AppendForcedTurnEnd(Pair.Key, Pair.Value.AgentName, /*bReconciled*/ false);
		}
		CancelAppendAckTimeout(Pair.Value);
	}

	bShutdown = true;

	FNeoStackAIModule::GetAuthManager().OnStateChanged.Remove(AuthChangedHandle);

	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	AgentMgr.OnAgentPromptSent.Remove(PromptSentHandle);
	AgentMgr.OnAgentRawSessionUpdate.Remove(RawUpdateHandle);
	AgentMgr.OnAgentRawPermissionRequest.Remove(RawPermissionRequestHandle);
	AgentMgr.OnAgentPermissionResolved.Remove(PermissionResolvedHandle);
	AgentMgr.OnAgentPromptComplete.Remove(PromptCompleteHandle);
	AgentMgr.OnAgentError.Remove(AgentErrorHandle);
	AgentMgr.OnAgentStateChanged.Remove(AgentStateChangedHandle);
	FAgentService::Get().OnConfigOptionsAvailable.Remove(ConfigOptionsAvailableHandle);

	FNeoGatewayClient& Gateway = FNeoGatewayClient::Get();
	Gateway.OnAssignments.Remove(AssignmentsHandle);
	Gateway.OnSessionOpened.Remove(SessionOpenedHandle);
	Gateway.OnSessionCommands.Remove(SessionCommandsHandle);
	Gateway.OnAppendAck.Remove(AppendAckHandle);
	Gateway.OnAppendFailed.Remove(AppendFailedHandle);
	Gateway.OnSessionClosed.Remove(SessionClosedHandle);

	if (PollTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(PollTicker);
		PollTicker.Reset();
	}
}

void FNeoStackSessionMirror::HandleConfigOptionsAvailable(
	const FString& SessionId,
	const FString& AgentName,
	const FString& /*ConfigOptionsJson*/)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	FMirroredSession* State = EnsureSession(SessionId, AgentName);
	if (!State)
	{
		return;
	}

	// Feed the device manifest: this machine's last-known options for this
	// agent are what OTHER machines' draft composers advertise when
	// targeting this editor.
	const FString OptionsJson = FAgentService::Get().GetSessionConfigOptions(SessionId);
	if (!OptionsJson.IsEmpty() && OptionsJson != TEXT("[]"))
	{
		FNeoStackDeviceLink::Get().UpdateAgentOptions(ProductAgentIdFor(AgentName), OptionsJson);
	}

	PushStateIfChanged(SessionId);

	// Options publishing means the runtime accepts work — retry any durable,
	// unacknowledged config command before the prompt ordered behind it.
	DrainCommandQueue(SessionId);
}

void FNeoStackSessionMirror::HandleAuthChanged()
{
	const bool bSignedIn =
		FNeoStackAIModule::GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn;
	if (bSignedIn == bActive)
	{
		return;
	}
	bActive = bSignedIn;
	if (!bActive)
	{
		// Registration/watermark state survives sign-out; uploads just pause
		// (the journal keeps everything; backfill covers the gap on resume).
		UE_LOG(LogNeoStackAI, Log, TEXT("[mirror] paused (signed out)"));
		return;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("[mirror] activating (device %s)"), *DeviceId);
	for (auto& Pair : Sessions)
	{
		FMirroredSession& State = Pair.Value;
		if (State.bReleased)
		{
			continue;
		}
		if (State.bRegistered)
		{
			// Reattach the executor socket; its hello re-runs backfill and
			// the state push (HandleGatewaySessionOpened).
			FNeoGatewayClient::Get().OpenSession(State.ServerSessionId, State.ServerSeq);
		}
		else if (!State.bRegistering)
		{
			RegisterSession(Pair.Key);
		}
	}
}

bool FNeoStackSessionMirror::ShouldMirror(const FString& SessionId, const FString& AgentName) const
{
	// Only ACP subprocess sessions are mirrored — chat-gateway sessions have
	// no ACP journal payloads.
	return bInitialized && !bShutdown && !SessionId.IsEmpty() &&
		!FACPAgentManager::Get().IsChatGatewayAgent(AgentName);
}

FNeoStackSessionMirror::FMirroredSession* FNeoStackSessionMirror::EnsureSession(const FString& SessionId, const FString& AgentName)
{
	const bool bNewSession = !Sessions.Contains(SessionId);
	FMirroredSession& State = Sessions.FindOrAdd(SessionId);
	if (State.AgentName.IsEmpty())
	{
		State.AgentName = AgentName;
	}
	if (bNewSession)
	{
		OnRemoteStatusChanged.Broadcast();
	}
	return &State;
}

TArray<TSharedPtr<FJsonValue>> FNeoStackSessionMirror::BuildRemoteSessionStatus() const
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	Rows.Reserve(Sessions.Num() + RecentRejections.Num());
	for (const auto& Pair : Sessions)
	{
		const FMirroredSession& State = Pair.Value;
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("localId"), Pair.Key);
		Row->SetStringField(TEXT("chatId"), State.ServerSessionId.IsEmpty()
			? State.ReleasedServerSessionId
			: State.ServerSessionId);
		Row->SetStringField(TEXT("mirror"), RemoteMirrorLabel(State.bReleased, State.bUploadStalled));
		const FString& Error = RemoteMirrorError(State.LastUploadErrorMessage, State.ReleaseReason);
		Row->SetStringField(TEXT("lastError"), Error);
		Row->SetStringField(TEXT("origin"), State.RemoteOrigin);
		Row->SetBoolField(TEXT("remoteControlled"), State.bRemoteControlled);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	for (const FRecentRejection& Rejection : RecentRejections)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("localId"), TEXT(""));
		Row->SetStringField(TEXT("chatId"), Rejection.ChatId);
		Row->SetStringField(TEXT("mirror"), TEXT("released"));
		Row->SetStringField(TEXT("lastError"), Rejection.Error);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	return Rows;
}

bool FNeoStackSessionMirror::GetRemoteSessionStatus(const FString& LocalSessionId, FNeoStackRemoteSessionStatus& Out) const
{
	check(IsInGameThread());
	Out = {};
	if (LocalSessionId.IsEmpty() || LocalSessionId.Len() > 256) return false;
	const FMirroredSession* State = Sessions.Find(LocalSessionId);
	if (!State) return false;
	Out.LocalId = LocalSessionId;
	const FString& ChatId = State->ServerSessionId.IsEmpty() ? State->ReleasedServerSessionId : State->ServerSessionId;
	Out.ChatId = ChatId.Left(256); Out.bChatIdTruncated = ChatId.Len() > 256;
	Out.Mirror = RemoteMirrorLabel(State->bReleased, State->bUploadStalled);
	const FString& Error = RemoteMirrorError(State->LastUploadErrorMessage, State->ReleaseReason);
	Out.LastError = Error.Left(2048); Out.bErrorTruncated = Error.Len() > 2048;
	Out.Origin = State->RemoteOrigin.Left(64); Out.bRemoteControlled = State->bRemoteControlled;
	return true;
}

bool FNeoStackSessionMirror::EnsureJournalOpen(const FString& SessionId, FMirroredSession& State)
{
	if (State.Journal.IsValid())
	{
		return true;
	}
	TSharedPtr<FNeoStackSessionJournal> Journal = MakeShared<FNeoStackSessionJournal>();
	bool bOpened = false;
	bool bReopenedExisting = false;
	if (FPaths::FileExists(FNeoStackSessionJournal::FilePathFor(SessionId)))
	{
		bOpened = Journal->OpenExisting(SessionId);
		bReopenedExisting = bOpened;
	}
	else
	{
		FString AcpSessionId;
		if (const FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(SessionId))
		{
			AcpSessionId = Session->Metadata.AgentSessionId;
		}
		bOpened = Journal->Create(SessionId, ProductAgentIdFor(State.AgentName), AcpSessionId,
			FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	}
	if (bOpened)
	{
		State.Journal = Journal;
		// A journal that still shows an open turn belonged to a process that
		// died mid-turn (the shutdown sweep closes turns on clean exits).
		// Close it the way a live cancellation would, so no surface is left
		// rendering a forever-running turn.
		if (bReopenedExisting && JournalHasUnclosedTurn(SessionId))
		{
			AppendForcedTurnEnd(SessionId, State.AgentName, /*bReconciled*/ true);
		}
	}
	else if (!State.bReleased)
	{
		State.bReleased = true;
		State.bUploadStalled = true;
		State.LastUploadErrorCode = TEXT("JOURNAL_UNAVAILABLE");
		State.LastUploadErrorMessage = FString::Printf(
			TEXT("journal unavailable: %s"),
			*FNeoStackSessionJournal::FilePathFor(SessionId));
		State.LastUploadErrorSeq = -1;
		State.ReleaseReason = State.LastUploadErrorMessage;
		UE_LOG(LogNeoStackAI, Error, TEXT("[mirror] %s"), *State.LastUploadErrorMessage);
		if (!State.ServerSessionId.IsEmpty() && PickupsInFlight.Contains(State.ServerSessionId))
		{
			RejectAssigned(State.ServerSessionId, State.LastUploadErrorMessage);
		}
		OnRemoteStatusChanged.Broadcast();
	}
	return bOpened;
}

void FNeoStackSessionMirror::AppendRecord(const FString& SessionId, const FString& AgentName, const TSharedRef<FJsonObject>& Record)
{
	FMirroredSession* State = EnsureSession(SessionId, AgentName);

	if (!EnsureJournalOpen(SessionId, *State))
	{
		// Already logged by the journal; without a seq there is nothing to
		// mirror — next record retries the open.
		return;
	}

	const int64 Seq = State->Journal->Append(Record);
	if (Seq == INDEX_NONE)
	{
		return;
	}

	FString Kind;
	Record->TryGetStringField(TEXT("kind"), Kind);
	if (const TCHAR* Status = StatusForRecordKind(Kind))
	{
		State->TurnStatus = Status;
		State->bTurnActive = (Kind == TEXT("prompt"));
	}

	if (!bActive || State->bReleased)
	{
		return; // journal keeps everything; backfill covers this on activation
	}
	if (!State->bRegistered)
	{
		if (!State->bRegistering)
		{
			RegisterSession(SessionId); // backfill will pick this record up
		}
		return;
	}
	State->Pending.Add(ToUploadRecord(Record));
	ScheduleFlush(SessionId);
	PushStateIfChanged(SessionId);
}

void FNeoStackSessionMirror::HandlePromptSent(const FString& SessionId, const FString& AgentName, const FString& PromptText)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	AppendRecord(SessionId, AgentName, BuildPromptRecord(PromptText));
}

TSharedRef<FJsonObject> FNeoStackSessionMirror::BuildPromptRecord(const FString& PromptText)
{
	// ACP ContentBlock[] with the text — written BEFORE the transport send.
	TSharedRef<FJsonObject> Block = MakeShared<FJsonObject>();
	Block->SetStringField(TEXT("type"), TEXT("text"));
	Block->SetStringField(TEXT("text"), PromptText);
	TArray<TSharedPtr<FJsonValue>> Blocks;
	Blocks.Add(MakeShared<FJsonValueObject>(Block));

	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("prompt"));
	// Canonical prompt payload: {type, content} — the shape every consumer
	// parses (the transcript digest reads
	// payload.content; a record carrying the blocks under any other field
	// renders as an EMPTY user message there, and the sender's optimistic
	// bubble times out into "Not sent — the agent never received this").
	Record->SetStringField(TEXT("type"), TEXT("prompt"));
	Record->SetArrayField(TEXT("content"), Blocks);
	return Record;
}

void FNeoStackSessionMirror::HandleRawUpdate(const FString& SessionId, const FString& AgentName, const TSharedRef<FJsonObject>& Update)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	// session/load history replay streams the whole transcript as updates —
	// journaling those would duplicate history on every resume.
	if (const FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(SessionId))
	{
		if (Session->bIsLoadingHistory)
		{
			return;
		}
	}
	AppendRecord(SessionId, AgentName, BuildUpdateRecord(Update));
}

TSharedRef<FJsonObject> FNeoStackSessionMirror::BuildUpdateRecord(
	const TSharedRef<FJsonObject>& Update)
{
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("update"));
	Record->SetObjectField(TEXT("update"), Update);
	return Record;
}

void FNeoStackSessionMirror::HandleRawPermissionRequest(const FString& SessionId, const FString& AgentName, const FString& RequestId, const TSharedRef<FJsonObject>& Params)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	// Canonical payload: {type, permissionId, request} — consumers key
	// permission cards by payload.permissionId and answer them by
	// echoing that id back as the command's requestId, so the journaled field
	// MUST be named permissionId (any other name renders a card that can
	// never be answered or resolved). The value stays the JSON-RPC wire id:
	// DispatchCommand routes the echoed id straight back into the client.
	AppendRecord(SessionId, AgentName, BuildPermissionRequestRecord(RequestId, Params));
}

TSharedRef<FJsonObject> FNeoStackSessionMirror::BuildPermissionRequestRecord(
	const FString& RequestId,
	const TSharedRef<FJsonObject>& Params)
{
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("permissionRequest"));
	Record->SetStringField(TEXT("type"), TEXT("permissionRequest"));
	Record->SetStringField(TEXT("permissionId"), RequestId);
	Record->SetObjectField(TEXT("request"), Params);
	return Record;
}

void FNeoStackSessionMirror::HandlePermissionResolved(const FString& SessionId, const FString& AgentName, const FString& RequestId, const FString& OptionId)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	TSharedRef<FJsonObject> Outcome = MakeShared<FJsonObject>();
	if (OptionId.IsEmpty())
	{
		Outcome->SetStringField(TEXT("outcome"), TEXT("cancelled"));
	}
	else
	{
		Outcome->SetStringField(TEXT("outcome"), TEXT("selected"));
		Outcome->SetStringField(TEXT("optionId"), OptionId);
	}
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("permissionResolved"));
	Record->SetStringField(TEXT("type"), TEXT("permissionResolved"));
	// Same id the permissionRequest record carried — consumers match on it.
	Record->SetStringField(TEXT("permissionId"), RequestId);
	Record->SetObjectField(TEXT("outcome"), Outcome);
	AppendRecord(SessionId, AgentName, Record);
}

void FNeoStackSessionMirror::HandlePromptComplete(const FString& SessionId, const FString& AgentName, const FString& StopReason)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	if (FMirroredSession* State = Sessions.Find(SessionId); State && State->bRemoteTurnInFlight)
	{
		State->bRemoteTurnInFlight = false;
		FNotificationInfo Info(FText::FromString(TEXT("Remote control finished")));
		Info.SubText = FText::FromString(TEXT("The remote turn completed in this editor."));
		Info.ExpireDuration = 4.0f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("turnEnd"));
	Record->SetStringField(TEXT("type"), TEXT("turnEnd"));
	Record->SetStringField(TEXT("stopReason"), StopReason.IsEmpty() ? TEXT("end_turn") : *StopReason);
	AppendRecord(SessionId, AgentName, Record);
}

void FNeoStackSessionMirror::HandleAgentError(const FString& SessionId, const FString& AgentName, int32 Code, const FString& Message)
{
	if (!ShouldMirror(SessionId, AgentName))
	{
		return;
	}
	// Only errors that terminate an active turn become turnError records —
	// agent errors outside a turn (session/list failures, set_mode, ...) are
	// editor noise, not transcript events.
	const FMirroredSession* State = Sessions.Find(SessionId);
	if (!State || !State->bTurnActive)
	{
		return;
	}
	// Canonical payload: {type, message} — viewers print payload.message (a
	// nested error object renders as the generic "The agent turn failed").
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("turnError"));
	Record->SetStringField(TEXT("type"), TEXT("turnError"));
	Record->SetStringField(TEXT("message"), Message);
	Record->SetNumberField(TEXT("code"), Code);
	AppendRecord(SessionId, AgentName, Record);
}

void FNeoStackSessionMirror::HandleAgentStateChanged(const FString& SessionId, const FString& AgentName, EACPClientState State, const FString& Message)
{
	if (State != EACPClientState::Error && State != EACPClientState::Disconnected)
	{
		return;
	}
	const FMirroredSession* Mirrored = Sessions.Find(SessionId);
	if (!Mirrored || !Mirrored->bTurnActive)
	{
		return; // HandleAgentError may already have closed the turn — one terminal record per turn.
	}
	HandleAgentError(SessionId, AgentName, /*Code*/ -1,
		Message.IsEmpty() ? FString(TEXT("The agent process stopped before the turn finished.")) : Message);
}

void FNeoStackSessionMirror::AppendForcedTurnEnd(const FString& SessionId, const FString& AgentName, bool bReconciled)
{
	TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("kind"), TEXT("turnEnd"));
	Record->SetStringField(TEXT("type"), TEXT("turnEnd"));
	Record->SetStringField(TEXT("stopReason"), TEXT("cancelled"));
	Record->SetBoolField(TEXT("forced"), true);
	if (bReconciled)
	{
		Record->SetBoolField(TEXT("reconciled"), true);
	}
	AppendRecord(SessionId, AgentName, Record);
	FMirroredSession* State = Sessions.Find(SessionId);
	if (!State)
	{
		return;
	}
	// Best effort to get the record out NOW — the 400ms flush ticker will not
	// fire again during editor shutdown.
	Flush(SessionId);
	if (State->Journal.IsValid())
	{
		State->Journal->FlushToDisk();
	}
}

bool FNeoStackSessionMirror::JournalHasUnclosedTurn(const FString& SessionId)
{
	TArray<TSharedPtr<FJsonValue>> Records;
	if (!FNeoStackSessionJournal::ReadRecords(SessionId, Records))
	{
		return false;
	}
	bool bOpen = false;
	for (const TSharedPtr<FJsonValue>& Value : Records)
	{
		const TSharedPtr<FJsonObject>* Record = nullptr;
		FString Kind;
		if (!Value.IsValid() || !Value->TryGetObject(Record) ||
			!(*Record)->TryGetStringField(TEXT("kind"), Kind))
		{
			continue;
		}
		if (Kind == TEXT("prompt"))
		{
			bOpen = true;
		}
		else if (Kind == TEXT("turnEnd") || Kind == TEXT("turnError"))
		{
			bOpen = false;
		}
	}
	return bOpen;
}

void FNeoStackSessionMirror::FlushJournals()
{
	for (auto& Pair : Sessions)
	{
		if (Pair.Value.bJournalDeletePending)
		{
			TryQueueJournalDeletion(Pair.Key, Pair.Value);
			continue;
		}
		if (Pair.Value.Journal.IsValid())
		{
			Pair.Value.Journal->FlushToDisk();
		}
	}
	if (FPlatformTime::Seconds() >= NextJournalPruneAtSeconds)
	{
		NextJournalPruneAtSeconds = FPlatformTime::Seconds() + 5.0 * 60.0;
		PruneClosedJournals();
	}
}

void FNeoStackSessionMirror::PruneClosedJournals()
{
	TSet<FString> ActiveSessionIds;
	for (const auto& Pair : Sessions)
	{
		if (!Pair.Value.bReleased)
		{
			ActiveSessionIds.Add(Pair.Key);
		}
	}
	Async(EAsyncExecution::ThreadPool, [ActiveSessionIds = MoveTemp(ActiveSessionIds)]()
	{
		const int32 Removed = FNeoStackSessionJournal::PruneClosedSessions(ActiveSessionIds);
		if (Removed > 0)
		{
			UE_LOG(LogNeoStackAI, Log,
				TEXT("[mirror] pruned %d closed journals to enforce the 500 MB cap"), Removed);
		}
	});
}

FString FNeoStackSessionMirror::ProductAgentIdFor(const FString& AgentName)
{
	// Known cloud product ids for the stock agents; anything else (custom/registry
	// agents) passes through as a lowercase slug.
	auto Slug = [](const FString& In)
	{
		FString Out;
		Out.Reserve(In.Len());
		for (const TCHAR C : In)
		{
			if (FChar::IsAlnum(C))
			{
				Out.AppendChar(FChar::ToLower(C));
			}
		}
		return Out;
	};
	const FString Compact = Slug(AgentName);
	// Both Claude display names map to ONE product id: the public ACP
	// registry says "Claude Agent", older configs say "Claude Code", and the
	// shared provider vocabulary (which drafts, assignments, and option
	// manifests all key on) is "claude-code".
	if (Compact == TEXT("claudecode") || Compact == TEXT("claudeagent"))
	{
		return TEXT("claude-code");
	}
	if (Compact == TEXT("codex") || Compact == TEXT("codexcli"))
	{
		return TEXT("codex");
	}
	if (Compact == TEXT("gemini") || Compact == TEXT("geminicli"))
	{
		return TEXT("gemini-cli");
	}
	if (Compact == TEXT("copilot") || Compact == TEXT("githubcopilot"))
	{
		return TEXT("copilot");
	}

	FString Out;
	Out.Reserve(AgentName.Len());
	bool bPendingDash = false;
	for (const TCHAR C : AgentName)
	{
		if (FChar::IsAlnum(C))
		{
			if (bPendingDash && !Out.IsEmpty())
			{
				Out.AppendChar(TEXT('-'));
			}
			bPendingDash = false;
			Out.AppendChar(FChar::ToLower(C));
		}
		else
		{
			bPendingDash = true;
		}
	}
	return Out;
}
