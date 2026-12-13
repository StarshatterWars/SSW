// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class IWebSocket;
namespace NeoStackWorkspaceLink { class FRequestOwner; }
struct FNeoRemoteReliabilityTestAccess;

// WebSocket + REST client for the sync gateway — the transport under
// FNeoStackDeviceLink (presence, assignment inbox) and FNeoStackSessionMirror
// (executor session sockets: journal upload, command inbox, state publish).
//
// Wire contract:
//   WS /parties/device/<deviceId>?connectionId=<connId>&token=<jwt>
//     in:  {t:'assignments', chatIds:[...]} | {t:'reject-ack'|'reject-error', chatId}
//     out: {t:'reject', chatId, message}
//   WS /parties/session/<chatId>?role=executor&since=<seq>&token=<jwt>
//     in:  hello/replay/records/commands/presence/state/error
//     out: {t:'append', records} | {t:'ack', seqs} | {t:'state', state}
//   POST /api/devices  {deviceId, name, kind, agentIds}   (announce)
//   POST /api/sessions {chatId, deviceId, runtime}        (create/adopt)
//
// The token rides the query string (WS handshakes cannot set headers) and is
// fetched fresh from the auth manager per (re)connect. The ACTIVE ORG rides
// every call too — `x-neostack-org` on REST, `&org=` on sockets — because the
// token pins whichever org was active at sign-in; an org switch tears the
// sockets down and terminally closes old-org sessions.
// SUPERSEDED / FORBIDDEN
// are terminal for a session socket — reconnecting would fight the new
// executor for the seq sequence. The device socket reconnects forever with
// backoff: a device that silently goes dark reads as "machine off" in every
// picker.
//
// Game thread only (all delegates broadcast there, matching the rest of the
// module).
class NEOSTACKAI_API FNeoGatewayClient
{
public:
	static FNeoGatewayClient& Get();

	/** Bind auth-state transitions; the device socket comes up on SignedIn.
	 *  Idempotent. Game thread. */
	void Initialize();
	void Shutdown();

	/** Production gateway by default in every build. Explicit development
	 *  overrides are resolved together with auth once per process. */
	static FString GatewayUrl();

	// ── Device channel ──────────────────────────────────────────────────
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnAssignments, const TArray<FString>& /*ChatIds*/);
	/** Assigned chat ids. The DeviceDO keeps the offer until executor attach
	 *  binds ownership or the client explicitly rejects it. */
	FOnAssignments OnAssignments;
	DECLARE_MULTICAST_DELEGATE(FOnRemoteStatusChanged);
	/** Socket/presence state changed; listeners forward a fresh
	 *  GetNeoStackRemoteStatus snapshot. */
	FOnRemoteStatusChanged OnRemoteStatusChanged;

	bool IsDeviceSocketConnected() const;
	FString GetDeviceSocketStatus() const;
	bool IsWorkspaceRegistered() const { return bWorkspaceRegistered; }
	const FString& GetLastAnnounceError() const { return LastAnnounceError; }

	/** POST /api/devices — name/kind/agent manifest. AgentOptionsByAgentId
	 *  maps product agent id → its last-known ACP config options (the JSON
	 *  array the session state publishes), so other machines' new-chat
	 *  composers can advertise THIS machine's models. Call after sign-in and
	 *  whenever the manifest changes; the gateway upserts. */
	void AnnounceDevice(const FString& Name, const TArray<FString>& AgentIds,
		const TMap<FString, FString>& AgentOptionsByAgentId = {});

	/** The initiating surface's agent choice for an assigned chat ("run
	 *  claude-code on my editor"), from the assignment frame. Empty = the
	 *  assigner named no agent (older client / web default flow). */
	FString GetAssignedAgentId(const FString& ChatId) const;
	/** Exact checkout selected by the initiating surface. Empty only for an
	 *  older assignment frame that cannot provide a project gate. */
	FString GetAssignedLocalWorkspaceId(const FString& ChatId) const;

	/** Visible assignment refusal: the catalog row flips to error with this
	 *  message, un-hanging the initiating surface's spinner. */
	void RejectAssignment(const FString& ChatId, const FString& Message);
	/** Best-effort terminal-failure diagnostic. Never blocks or changes the
	 * local failure shown to the user. */
	void ReportReliabilityFailure(const FString& ChatId, const FString& Event,
		const FString& Code, const FString& Message);
	/** Canonical request body used by ReportReliabilityFailure and automation
	 * contract tests. */
	static FString BuildReliabilityEventJson(const FString& ChatId, const FString& Event,
		const FString& Code, const FString& Message);

	// ── Session channel (executor role) ─────────────────────────────────
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionOpened, const FString& /*ChatId*/, int64 /*ServerLastSeq*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSessionCommands, const FString& /*ChatId*/, const TArray<TSharedPtr<FJsonValue>>& /*Commands*/);
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnAppendAck, const FString& /*ChatId*/, const FString& /*AppendId*/, int64 /*AcceptedThroughSeq*/);
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnAppendFailed, const FString& /*ChatId*/, const FString& /*AppendId*/, const FString& /*Code*/, const FString& /*Message*/);
	DECLARE_MULTICAST_DELEGATE_FourParams(FOnSessionClosed, const FString& /*ChatId*/, bool /*bTerminal*/, const FString& /*Code*/, const FString& /*Reason*/);
	/** hello landed — ServerLastSeq is the upload watermark. */
	FOnSessionOpened OnSessionOpened;
	/** Pending commands (redelivered until acked — dedupe by seq). */
	FOnSessionCommands OnSessionCommands;
	/** A journal batch is durable; callers may now discard rows through the watermark. */
	FOnAppendAck OnAppendAck;
	/** The gateway rejected the sole in-flight append batch. */
	FOnAppendFailed OnAppendFailed;
	/** bTerminal = SUPERSEDED/FORBIDDEN; the socket will NOT reconnect. */
	FOnSessionClosed OnSessionClosed;

	/** Open (or reopen) the executor socket for a chat. SinceSeq is the local
	 *  journal watermark; the server replays nothing below it. */
	void OpenSession(const FString& ChatId, int64 SinceSeq);
	void CloseSession(const FString& ChatId);
	bool IsSessionConnected(const FString& ChatId) const;

	/** All senders: false when the socket is not connected — the caller keeps
	 *  its queue and retries after the next OnSessionOpened. */
	bool SendAppend(const FString& ChatId, const TArray<TSharedPtr<FJsonValue>>& Records, FString& OutAppendId);
	bool SendAck(const FString& ChatId, const TArray<int64>& Seqs);
	/** Executor-published state (configOptions/goal/errorMessage), shallow-
	 *  merged by key server-side. Never publish status/title — the session
	 *  object derives them from the journal. */
	bool SendState(const FString& ChatId, const TSharedRef<FJsonObject>& State);

	/** POST /api/sessions — create/adopt a chat and assign it to this device.
	 *  Completion lands on the game thread. */
	/** `Code` is the gateway's machine-readable `code` field (e.g.
	 *  NOT_ENTITLED), empty when the body carried none. Callers branch on it
	 *  rather than on `Error`, which is end-user copy and free to change. */
	void CreateSession(
		const FString& ChatId,
		const FString& AgentId,
		const FString& ProviderSessionId,
		TFunction<void(bool bOk, const FString& Error, const FString& Code)> Done);
	void CancelSession(const FString& ChatId,
		TFunction<void(bool bOk, const FString& Error, const FString& Code)> Done);
	void ReassignSessionHere(const FString& ChatId,
		TFunction<void(bool bOk, const FString& Error, const FString& Code)> Done);

	/** GET /api/orgs — the org picker's data. Works even when the token
	 *  carries a stale org. Rows: {id, slug, name, role}. Game thread. */
	void FetchOrganizations(TFunction<void(
		bool bOk,
		const TArray<TSharedPtr<FJsonValue>>& Orgs,
		const FString& Error,
		const FString& Code)> Done);

	/** POST /api/lifetime/verify-order — verify a Fab receipt's order id and
	 *  write the lifetime licence. User-scoped (no org header). callback(bOk,
	 *  body, error, code) where code is the gateway's stable refusal code
	 *  (ORDER_NOT_FOUND, ORDER_ALREADY_CLAIMED, VERIFICATION_LOCKED, …).
	 *  Game thread. */
	void VerifyFabOrder(const FString& OrderId, TFunction<void(
		bool bOk,
		TSharedPtr<FJsonObject> Body,
		const FString& Error,
		const FString& Code)> Done);

	/** POST /api/workspaces — register the open UE project in the active org
	 *  so its sessions file under a real project once linked. Safe to
	 *  re-send; the gateway upserts and an org switch moves the row. */
	void RegisterWorkspace();

	/** Stable identity of the open UE project (hash of the .uproject path) —
	 *  what lets past sessions retro-file when the workspace gets linked. */
	static FString LocalWorkspaceId();

	/** GET /api/workspaces — the active org's workspace rows + linkable
	 *  projects. callback(bOk, body) with the raw catalog object
	 *  ({workspaces: [...], projects: [{id, slug, name}]}). Game thread. */
	void FetchWorkspaceCatalog(TFunction<void(
		bool bOk,
		TSharedPtr<FJsonObject> Body,
		const FString& Error,
		const FString& Code)> Done);

	/** POST /api/workspaces/link — link the open UE project's workspace to a
	 *  web project (empty ProjectId = unlink). Names play no role: the link is
	 *  by ids, so a folder named anything can link to any project in the
	 *  active org. Past sessions retro-file server-side. Optional eligibility
	 *  guards recheck user/org and the caller's state before delayed dispatch. */
	void LinkWorkspace(const FString& ProjectId, TFunction<void(bool bOk, const FString& Error)> Done,
		TFunction<bool()> IsStillEligible = {});

	/** One-shot viewer replay for ADOPTION: connect as viewer with since=-1,
	 *  drain the replay frame, close. Byte-capped so a huge journal cannot
	 *  balloon adoption memory. Done gets
	 *  the wire rows ({seq,ts,kind,payload}) and the server's lastSeq; bOk is
	 *  false on refusal/timeout. Game thread. */
	void FetchReplay(
		const FString& ChatId,
		int32 MaxRecords,
		int32 MaxBytes,
		TFunction<void(bool bOk, const TArray<TSharedPtr<FJsonValue>>& Rows, int64 LastSeq)> Done);

private:
	friend struct FNeoRemoteReliabilityTestAccess;
	FNeoGatewayClient() = default;

	struct FReplayRequestState
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		int64 LastSeq = -1;
		int32 Bytes = 0;
		int32 MaxRecords = 0;
		int32 MaxBytes = 0;
		bool bDone = false;
		TFunction<void(bool, const TArray<TSharedPtr<FJsonValue>>&, int64)> Done;
	};

	/** Fetch one bounded replay frame, reconnecting at nextSince until the
	 *  complete journal has arrived. A cap hit fails adoption rather than
	 *  advancing to a watermark whose intervening records were not stored. */
	void FetchReplayPage(
		const FString& ChatId,
		int64 Since,
		const TSharedRef<FReplayRequestState>& Replay);

	/** chatId → the assigner's agent choice, from assignment frames. */
	TMap<FString, FString> AssignmentAgentIds;
	/** chatId → target checkout identity, from assignment frames. */
	TMap<FString, FString> AssignmentLocalWorkspaceIds;

	struct FSessionSocket
	{
		TSharedPtr<IWebSocket> Socket;
		/** Unique across replacements, so obsolete async callbacks are inert. */
		uint64 ConnectionGeneration = 0;
		int64 SinceSeq = -1;
		bool bHelloReceived = false;
		/** SUPERSEDED/FORBIDDEN — never reconnect. */
		bool bTerminal = false;
		/** Explicit CloseSession — reconnect only on OpenSession. */
		bool bClosedByUs = false;
		double ReconnectBackoffSeconds = 1.0;
		FTSTicker::FDelegateHandle ReconnectTicker;
		/** Newest inbound frame (FPlatformTime::Seconds); the keepalive
		 *  closes a socket that has been silent past the stale window. */
		double LastInboundSeconds = 0.0;
	};

	void OnAuthChanged();
	/** Application-level keepalive shared with the other clients: ping every
	 *  25s, close-and-redial any socket with no inbound frame for 60s. UE's
	 *  websockets fire OnClosed only when a FIN/RST arrives — a NAT-dropped
	 *  flow never sends one. */
	void TickKeepalive();
	void ConnectDeviceSocket();
	void TeardownDeviceSocket();
	void ScheduleDeviceReconnect();
	void HandleDeviceMessage(const FString& Message);
	void SendReject(const FString& ChatId, const FString& Message);
	void FlushPendingRejects();

	void ConnectSessionSocket(const FString& ChatId);
	void ScheduleSessionReconnect(const FString& ChatId);
	void HandleSessionMessage(const FString& ChatId, const FString& Message);
	bool SendOnSession(const FString& ChatId, const TSharedRef<FJsonObject>& Frame);
	void PostSessionControl(const FString& ChatId, const FString& Action,
		const TSharedRef<FJsonObject>& Body,
		TFunction<void(bool, const FString&, const FString&)> Done);

	bool bInitialized = false;
	bool bShutdown = false;
	TSharedPtr<NeoStackWorkspaceLink::FRequestOwner> WorkspaceRequests;

	FDelegateHandle AuthChangedHandle;

	/** Org the sockets were admitted under — a change forces reconnects. */
	FString LastActiveOrgId;

	TSharedPtr<IWebSocket> DeviceSocket;
	bool bDeviceConnected = false;
	bool bWorkspaceRegistered = false;
	FString LastAnnounceError;
	struct FPendingReject
	{
		FString ChatId;
		FString Message;
	};
	TArray<FPendingReject> PendingRejects;
	double DeviceLastInboundSeconds = 0.0;
	FTSTicker::FDelegateHandle KeepaliveTicker;
	double DeviceBackoffSeconds = 1.0;
	FTSTicker::FDelegateHandle DeviceReconnectTicker;

	TMap<FString, FSessionSocket> Sessions;
	uint64 NextSessionConnectionGeneration = 0;
};
