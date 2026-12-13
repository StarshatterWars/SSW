// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FNeoStackSessionJournal;
enum class EACPClientState : uint8;
struct FNeoRemoteReliabilityTestAccess;

// Owned, bounded display projection of the mirror's cached per-chat facts.
// A mirror value of "ok" means neither released nor upload-stalled; it is not
// a socket, delivery-watermark, registration, or authentication observation.
struct FNeoStackRemoteSessionStatus
{
	FString LocalId, ChatId, Mirror, LastError, Origin;
	bool bRemoteControlled = false, bErrorTruncated = false, bChatIdTruncated = false;
};

// Cloud mirror for ACP chat sessions — web/mobile render + steer plugin
// sessions (the plugin conforms to the shared cloud schema).
//
// Consumes the per-session ndjson journal as a write-ahead log: batched
// (~400ms) record uploads push records above the server's seq watermark, so
// crashes and offline stretches replay from where the server left off. The
// reverse channel feeds prompt/cancel/set_config/permission_response into the
// same service entry points the in-editor UI uses.
//
// Transport is FNeoGatewayClient: uploads are `append` frames on the session
// WebSocket (executor role), the reverse channel its `commands` frames with
// explicit `ack`, config publishing a `state` frame (the session object
// derives status/title from the journal itself — never publish those).
// Assigned chats with server history are ADOPTED: a one-shot viewer replay
// seeds the local journal and the executor attaches above the watermark. The
// adopted agent process starts fresh — the transcript continues, the model's
// working memory does not.
//
// Wire shape note: upload records are {seq, ts, kind, payload} where payload
// is the journal record minus its envelope keys — `{...payload, kind}` on the
// consumer side reconstructs the exact journal record for the shared reducer.
//
// Game thread only. Active only while auth is SignedIn. Only ACP session
// clients are mirrored (chat-gateway sessions are skipped).
class NEOSTACKAI_API FNeoStackSessionMirror
{
public:
	static FNeoStackSessionMirror& Get();

	// Bind auth/agent delegates and start the poll ticker. Idempotent.
	// Game thread; call after FAgentService::Initialize.
	void Initialize();
	void Shutdown();

	/** Assignment inbox from the gateway device socket. Chat ids only —
	 *  history/agent identity comes from the chat's own replay during pickup,
	 *  and ownership binds only after executor attach. */
	void HandleAssignedSessions(const TArray<FString>& ChatIds);
	/** Local display name → stable product id used by remote capability manifests. */
	static FString ProductAgentIdFor(const FString& AgentName);
	DECLARE_MULTICAST_DELEGATE(FOnRemoteStatusChanged);
	FOnRemoteStatusChanged OnRemoteStatusChanged;
	/** Remote-status payload rows. Kept JSON-shaped so the bridge stays a thin
	 *  projection and does not duplicate mirror-state policy. */
	TArray<TSharedPtr<FJsonValue>> BuildRemoteSessionStatus() const;
	/** Exact local-id lookup. No journal, socket, account probe, or session scan.
	 *  IDs above 256 characters are refused; retained display strings are capped. */
	bool GetRemoteSessionStatus(const FString& LocalSessionId, FNeoStackRemoteSessionStatus& Out) const;
	/** Release one adopted chat and reject any outstanding device assignment. */
	bool StopRemoteControl(const FString& SessionId);

private:
	friend struct FNeoRemoteReliabilityTestAccess;
	friend struct FNativeRemoteStatusMirrorFixture;
	FNeoStackSessionMirror() = default;

	struct FMirroredSession
	{
		FString AgentName;
		TSharedPtr<FNeoStackSessionJournal> Journal;
		/** Server session id, set once registered/claimed. */
		FString ServerSessionId;
		/** Retained after a terminal unbind so released state remains visible. */
		FString ReleasedServerSessionId;
		bool bRegistering = false;
		bool bRegistered = false;
		/** Stop mirroring this session; the local copy stays fully usable.
		 *  Two causes, both terminal for this session: owned by another
		 *  device (NOT_OWNER), so we are a fork from here on; or the account
		 *  has no cloud sync (NOT_ENTITLED), which is the free tier working
		 *  as designed rather than a failure. */
		bool bReleased = false;
		/** Authoritative remote tombstone received, but durable journal deletion
		 * intent has not yet been recorded. Retried by the flush ticker. */
		bool bJournalDeletePending = false;
		/** Highest seq the server has acknowledged. */
		int64 ServerSeq = -1;
		/** Records waiting for the next flush (seq order). */
		TArray<TSharedPtr<FJsonValue>> Pending;
		bool bFlushInFlight = false;
		/** Idempotency key for the batch retained in Pending until durable ack. */
		FString InFlightAppendId;
		/** First sequence in the current batch and the number of times that
		 * exact batch has been sent without a durable acknowledgement. */
		int64 InFlightFirstSeq = -1;
		int64 LastAttemptedFirstSeq = -1;
		int32 SameBatchAttempts = 0;
		bool bGapRecoveryAttempted = false;
		/** Fences asynchronous journal backfills across reconnects. */
		int64 BackfillGeneration = 0;
		bool bUploadStalled = false;
		FString LastUploadErrorCode;
		FString LastUploadErrorMessage;
		int64 LastUploadErrorSeq = -1;
		FString ReleaseReason;
		/** Forces a reconnect if an append acknowledgement is lost while the
		 *  socket remains half-open. */
		FTSTicker::FDelegateHandle AppendAckTimeoutTicker;
		bool bFlushArmed = false;
		/** Highest command seq already dispatched — the guard against
		 *  re-feeding between a dispatch and its ack landing. */
		int64 LastCommandSeq = -1;
		/** A prompt is in flight (prompt journaled, no turnEnd/turnError yet). */
		bool bTurnActive = false;
		/** Server-stamped source of the latest adopted remote prompt. */
		FString RemoteOrigin;
		bool bRemoteControlled = false;
		bool bRemoteTurnInFlight = false;
		/** Commands received but not yet successfully dispatched, in seq
		 *  order. Retained so a transient failure (agent still starting)
		 *  retries on a timer and on readiness signals instead of wedging
		 *  until the next socket reconnect. */
		TArray<TSharedPtr<FJsonValue>> CommandQueue;
		/** A one-shot retry ticker for the queue is armed. */
		bool bCommandRetryArmed = false;
		/** Latest turn-derived status (prompt→active, turnEnd/Error→idle). */
		FString TurnStatus;
		FString LastPushedConfigOptions;
	};

	// ── Journal intake + upload (NeoStackSessionMirror.cpp) ─────────────
	void HandleAuthChanged();
	bool ShouldMirror(const FString& SessionId, const FString& AgentName) const;
	FMirroredSession* EnsureSession(const FString& SessionId, const FString& AgentName);
	/** Open (or create with its meta record) the session's ndjson journal. */
	bool EnsureJournalOpen(const FString& SessionId, FMirroredSession& State);
	/** Journal one record (seq/ts injected) and queue it for upload. */
	void AppendRecord(const FString& SessionId, const FString& AgentName, const TSharedRef<FJsonObject>& Record);
	void HandlePromptSent(const FString& SessionId, const FString& AgentName, const FString& PromptText);
	void HandleRawUpdate(const FString& SessionId, const FString& AgentName, const TSharedRef<FJsonObject>& Update);
	void HandleRawPermissionRequest(const FString& SessionId, const FString& AgentName, const FString& RequestId, const TSharedRef<FJsonObject>& Params);
	static TSharedRef<FJsonObject> BuildPromptRecord(const FString& PromptText);
	static TSharedRef<FJsonObject> BuildUpdateRecord(const TSharedRef<FJsonObject>& Update);
	static TSharedRef<FJsonObject> BuildPermissionRequestRecord(
		const FString& RequestId, const TSharedRef<FJsonObject>& Params);
	void HandlePermissionResolved(const FString& SessionId, const FString& AgentName, const FString& RequestId, const FString& OptionId);
	void HandlePromptComplete(const FString& SessionId, const FString& AgentName, const FString& StopReason);
	void HandleAgentError(const FString& SessionId, const FString& AgentName, int32 Code, const FString& Message);
	/** Turn reconciliation: an agent process dying/erroring mid-turn must
	 *  close the turn in the journal, or every surface shows the session
	 *  active (and its stop button live) forever. */
	void HandleAgentStateChanged(const FString& SessionId, const FString& AgentName, EACPClientState State, const FString& Message);
	/** Journal a forced turnEnd (cancelled) for a turn that cannot finish
	 *  normally — shutdown sweep, dead runtime, stale reopened journal. */
	void AppendForcedTurnEnd(const FString& SessionId, const FString& AgentName, bool bReconciled);
	/** True when the journal's last turn is still open (prompt with no
	 *  turnEnd/turnError after it) — the crashed-mid-turn signature. */
	static bool JournalHasUnclosedTurn(const FString& SessionId);
	void HandleConfigOptionsAvailable(const FString& SessionId, const FString& AgentName, const FString& ConfigOptionsJson);
	void RegisterSession(const FString& SessionId);
	/** Queue journal records above the watermark after (re)registration. */
	void BackfillFromJournal(const FString& SessionId);
	void ScheduleFlush(const FString& SessionId);
	void Flush(const FString& SessionId);
	void CancelAppendAckTimeout(FMirroredSession& State);
	/** Periodic disk-sync sweep for journals whose recent appends were
	 *  page-cache-only (streamed "update" records skip the per-record sync). */
	void FlushJournals();
	void PruneClosedJournals();
	void PushStateIfChanged(const FString& SessionId);
	void ReleaseSession(FMirroredSession& State);
	static TSharedPtr<FJsonValue> ToUploadRecord(const TSharedRef<FJsonObject>& JournalRecord);
	// ── Remote channel: commands + pickup (NeoStackSessionMirrorRemote.cpp) ──
	/** Gateway session-socket delegates (bound once in Initialize). */
	void HandleGatewaySessionOpened(const FString& ChatId, int64 ServerLastSeq);
	void HandleGatewaySessionCommands(const FString& ChatId, const TArray<TSharedPtr<FJsonValue>>& Commands);
	void HandleGatewayAppendAck(const FString& ChatId, const FString& AppendId, int64 AcceptedThroughSeq);
	void HandleGatewayAppendFailed(const FString& ChatId, const FString& AppendId, const FString& Code, const FString& Message);
	void HandleGatewaySessionClosed(const FString& ChatId, bool bTerminal, const FString& Code, const FString& Reason);
	bool TryQueueJournalDeletion(const FString& SessionId, FMirroredSession& State);
	/** Local session id whose ServerSessionId is this chat, or empty. */
	FString SessionIdForChat(const FString& ChatId) const;

	/** One command's dispatch verdict. The QUEUE policy hangs off this:
	 *  Dispatched acks and advances; Retry keeps the command and re-arms a
	 *  timer (the agent process is still starting); Failed acks anyway — a
	 *  command that can never succeed must not wedge everything behind it —
	 *  after surfacing the failure (journaled turnError for prompts). */
	enum class ECommandDispatchOutcome : uint8
	{
		Dispatched,
		Retry,
		Failed,
	};

	/** Enqueue newly delivered commands (dedupe by seq) and drain. */
	void DispatchCommands(const FString& SessionId, const TArray<TSharedPtr<FJsonValue>>& Commands);
	/** Drain the session's retained queue front-to-back until empty or a
	 *  Retry verdict. Called on delivery, readiness signals, and the retry
	 *  ticker. */
	void DrainCommandQueue(const FString& SessionId);
	ECommandDispatchOutcome DispatchCommand(const FString& SessionId, int64 CommandSeq, const FString& Kind, const FString& Origin, const TSharedPtr<FJsonObject>& Payload);
	/** Explicit ack frame — the contract; unacked commands resend forever. */
	void AckCommands(const FString& SessionId, const TArray<int64>& Seqs);
	/** Fresh assigned chat (no server history): start the default agent. */
	void PickupFresh(const FString& ChatId);
	/** Assigned chat WITH history: seed the journal from the replay, start
	 *  the journaled agent, attach as executor above the watermark. */
	void AdoptAssigned(const FString& ChatId, const TArray<TSharedPtr<FJsonValue>>& Rows, int64 ServerLastSeq);
	/** Fail an assigned session VISIBLY (web spinner would hang forever). */
	void RejectAssigned(const FString& ServerId, const FString& Message);
	/** cloud product id → local agent display name (empty = not installed). */
	static FString ResolveLocalAgentName(const FString& AgentId);

	FString DeviceId;
	FString ConnectionId;
	bool bInitialized = false;
	bool bActive = false;
	bool bShutdown = false;

	TMap<FString, FMirroredSession> Sessions;
	/** Server session ids being picked up or rejected (overlap guard). */
	TSet<FString> PickupsInFlight;
	struct FRecentRejection
	{
		FString ChatId;
		FString Error;
	};
	TArray<FRecentRejection> RecentRejections;

	FDelegateHandle AuthChangedHandle;
	FDelegateHandle AssignmentsHandle;
	FDelegateHandle SessionOpenedHandle;
	FDelegateHandle SessionCommandsHandle;
	FDelegateHandle AppendAckHandle;
	FDelegateHandle AppendFailedHandle;
	FDelegateHandle SessionClosedHandle;
	FDelegateHandle PromptSentHandle;
	FDelegateHandle RawUpdateHandle;
	FDelegateHandle RawPermissionRequestHandle;
	FDelegateHandle PermissionResolvedHandle;
	FDelegateHandle PromptCompleteHandle;
	FDelegateHandle AgentErrorHandle;
	FDelegateHandle AgentStateChangedHandle;
	FDelegateHandle ConfigOptionsAvailableHandle;
	FTSTicker::FDelegateHandle PollTicker;
	double NextJournalPruneAtSeconds = 0.0;
};
