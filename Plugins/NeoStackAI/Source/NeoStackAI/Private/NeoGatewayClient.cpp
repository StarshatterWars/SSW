// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoGatewayClient.h"
#include "Gateway/WorkspaceLinkDispatch.h"
#include "Gateway/WorkspaceRequestOwner.h"
#include "NativeChat/NativeChatJson.h"

#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpModule.h"
#include "IWebSocket.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "NeoStackDeviceLink.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "WebSocketsModule.h"

namespace NeoGatewayClientPrivate
{
	constexpr double BackoffMinSeconds = 1.0;
	constexpr double BackoffMaxSeconds = 30.0;
	// Keepalive contract shared with every other client (gateway-protocol):
	// both sides ping over the socket; silence past the stale window means
	// the flow is dead even though the OS never said so.
	constexpr double KeepalivePingIntervalSeconds = 25.0;
	constexpr double KeepaliveStaleSeconds = 60.0;
	const TCHAR* KeepalivePingFrame = TEXT("{\"t\":\"ping\"}");
	constexpr int32 GatewayProtocolVersion = 2;

	FString SerializeCondensed(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	TSharedPtr<FJsonObject> ParseObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Parsed;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		if (!FJsonSerializer::Deserialize(Reader, Parsed))
		{
			return nullptr;
		}
		return Parsed;
	}

	void ReadGatewayFailure(
		const FHttpResponsePtr& Response,
		FString& OutError,
		FString& OutCode)
	{
		OutError = Response.IsValid()
			? FString::Printf(TEXT("HTTP %d"), Response->GetResponseCode())
			: TEXT("network unreachable");
		OutCode.Empty();
		if (!Response.IsValid())
		{
			return;
		}
		if (const TSharedPtr<FJsonObject> Parsed = ParseObject(Response->GetContentAsString()))
		{
			FString BodyError;
			if (Parsed->TryGetStringField(TEXT("error"), BodyError) && !BodyError.IsEmpty())
			{
				OutError = BodyError;
			}
			Parsed->TryGetStringField(TEXT("code"), OutCode);
		}
	}

	void ReadWorkspaceFailureBounded(const FHttpResponsePtr& Response, FString& Error, FString& Code)
	{
		Error = Response ? FString::Printf(TEXT("HTTP %d"), Response->GetResponseCode()) : TEXT("network unreachable");
		Code.Reset();
		if (Response && Response->GetContent().Num() <= 64 * 1024)
			NeoStackWorkspaceLink::ReadFailurePayload(Response->GetContentAsString(), Error, Code);
	}

	FString ActiveOrg()
	{
		return FNeoStackAIModule::GetAuthManager().GetActiveOrgId();
	}

	// `x-neostack-org` for REST; sockets get the same value as `&org=`.
	void SetOrgHeader(const TSharedRef<IHttpRequest, ESPMode::ThreadSafe>& Request)
	{
		Request->SetHeader(TEXT("x-neostack-protocol"),
			FString::FromInt(GatewayProtocolVersion));
		const FString Org = ActiveOrg();
		if (!Org.IsEmpty())
		{
			Request->SetHeader(TEXT("x-neostack-org"), Org);
		}
	}

	FString OrgQuery()
	{
		const FString Org = ActiveOrg();
		return Org.IsEmpty()
			? FString()
			: FString::Printf(TEXT("&org=%s"), *FGenericPlatformHttp::UrlEncode(Org));
	}

	FString WsUrlFromHttp(const FString& HttpUrl)
	{
		FString Url = HttpUrl;
		if (Url.StartsWith(TEXT("https://")))
		{
			Url = TEXT("wss://") + Url.RightChop(8);
		}
		else if (Url.StartsWith(TEXT("http://")))
		{
			Url = TEXT("ws://") + Url.RightChop(7);
		}
		return Url;
	}

	// UE's LWS manager iterates its socket array in GameThreadTick and fires
	// every socket callback from INSIDE that loop — so creating or destroying
	// a websocket within OnMessage/OnClosed/OnConnectionError mutates the
	// array mid-iteration and trips the engine ensure "Array has changed
	// during ranged-for iteration!". All socket creation/teardown routes
	// through here so it lands on the NEXT tick, outside the manager's loop.
	void DeferOneTick(TFunction<void()> Work)
	{
		FTSTicker::GetCoreTicker().AddTicker(
			TEXT("NeoGatewayDeferredSocketWork"), 0.0f,
			[Work = MoveTemp(Work)](float) -> bool
			{
				Work();
				return false;
			});
	}
}

FNeoGatewayClient& FNeoGatewayClient::Get()
{
	static FNeoGatewayClient Instance;
	return Instance;
}

FString FNeoGatewayClient::GatewayUrl()
{
	return FNeoStackAuthConfig::Resolve().GatewayBaseUrl;
}

void FNeoGatewayClient::Initialize()
{
	using namespace NeoGatewayClientPrivate;
	check(IsInGameThread());
	if (bInitialized)
	{
		return;
	}
	bInitialized = true;

	FModuleManager::Get().LoadModuleChecked<FWebSocketsModule>("WebSockets");

	AuthChangedHandle = FNeoStackAIModule::GetAuthManager().OnStateChanged.AddLambda([this]()
	{
		OnAuthChanged();
	});
	KeepaliveTicker = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NeoGatewayKeepalive"), static_cast<float>(KeepalivePingIntervalSeconds),
		[this](float) -> bool
		{
			TickKeepalive();
			return !bShutdown;
		});
	OnAuthChanged();
}

void FNeoGatewayClient::TickKeepalive()
{
	using namespace NeoGatewayClientPrivate;
	if (bShutdown)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (DeviceSocket.IsValid() && DeviceSocket->IsConnected())
	{
		if (Now - DeviceLastInboundSeconds > KeepaliveStaleSeconds)
		{
			UE_LOG(LogNeoStackAI, Log,
				TEXT("[gateway] device socket went silent (no frame for %.0fs); redialing"),
				KeepaliveStaleSeconds);
			// Close() fires OnClosed, which owns the reconnect.
			DeviceSocket->Close();
		}
		else
		{
			DeviceSocket->Send(KeepalivePingFrame);
		}
	}
	for (auto& Pair : Sessions)
	{
		FSessionSocket& State = Pair.Value;
		if (!State.Socket.IsValid() || !State.Socket->IsConnected()
			|| State.bClosedByUs || State.bTerminal)
		{
			continue;
		}
		if (Now - State.LastInboundSeconds > KeepaliveStaleSeconds)
		{
			UE_LOG(LogNeoStackAI, Log,
				TEXT("[gateway] session %s socket went silent; redialing"), *Pair.Key);
			State.Socket->Close();
		}
		else
		{
			State.Socket->Send(KeepalivePingFrame);
		}
	}
}

void FNeoGatewayClient::Shutdown()
{
	if (bShutdown)
	{
		return;
	}
	bShutdown = true;
	if (WorkspaceRequests) WorkspaceRequests->Shutdown();
	if (!bInitialized) return;

	FNeoStackAIModule::GetAuthManager().OnStateChanged.Remove(AuthChangedHandle);
	if (KeepaliveTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(KeepaliveTicker);
		KeepaliveTicker.Reset();
	}
	TeardownDeviceSocket();

	for (auto& Pair : Sessions)
	{
		Pair.Value.bClosedByUs = true;
		if (Pair.Value.ReconnectTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Pair.Value.ReconnectTicker);
		}
		if (Pair.Value.Socket.IsValid())
		{
			Pair.Value.Socket->Close();
		}
	}
	Sessions.Empty();
}

void FNeoGatewayClient::OnAuthChanged()
{
	using namespace NeoGatewayClientPrivate;
	if (bShutdown)
	{
		return;
	}
	const bool bSignedIn =
		FNeoStackAIModule::GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn;
	const FString Org = bSignedIn ? ActiveOrg() : FString();

	// An org switch invalidates every admitted socket (they were admitted
	// under the old org). Session sockets close TERMINALLY: their chats
	// belong to the old org, and reconnecting under the new one would only
	// be refused at the handshake forever. The mirror releases them — the
	// local copies keep working as forks.
	if (bSignedIn && !LastActiveOrgId.IsEmpty() && Org != LastActiveOrgId)
	{
		TeardownDeviceSocket();
		TArray<FString> OpenChats;
		Sessions.GetKeys(OpenChats);
		for (const FString& ChatId : OpenChats)
		{
			if (FSessionSocket* State = Sessions.Find(ChatId))
			{
				State->bTerminal = true;
				if (State->ReconnectTicker.IsValid())
				{
					FTSTicker::GetCoreTicker().RemoveTicker(State->ReconnectTicker);
				}
				if (State->Socket.IsValid())
				{
					State->Socket->Close();
				}
			}
			OnSessionClosed.Broadcast(ChatId, /*bTerminal*/ true, TEXT("ORG_CHANGED"), TEXT("organization changed"));
			Sessions.Remove(ChatId);
		}
	}
	LastActiveOrgId = Org;

	if (bSignedIn)
	{
		ConnectDeviceSocket();
	}
	else
	{
		TeardownDeviceSocket();
	}
}

// ── Device channel ──────────────────────────────────────────────────────

bool FNeoGatewayClient::IsDeviceSocketConnected() const
{
	return bDeviceConnected && DeviceSocket.IsValid() && DeviceSocket->IsConnected();
}

FString FNeoGatewayClient::GetDeviceSocketStatus() const
{
	if (IsDeviceSocketConnected())
	{
		return TEXT("connected");
	}
	return FNeoStackAIModule::GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn
		? TEXT("reconnecting")
		: TEXT("off");
}

void FNeoGatewayClient::ConnectDeviceSocket()
{
	using namespace NeoGatewayClientPrivate;
	if (bShutdown || (DeviceSocket.IsValid() && DeviceSocket->IsConnected()))
	{
		return;
	}

	// Clerk tokens are short-lived — fetch a fresh one per (re)connect. Only
	// the handshake is authenticated; an established socket is not re-checked.
	FNeoStackAIModule::GetAuthManager().GetBearer([this](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown || !bOk)
		{
			if (!bOk)
			{
				LastAnnounceError = FString::Printf(TEXT("Device socket authentication failed: %s"), *TokenOrError);
				UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] device socket: no bearer (%s)"), *TokenOrError);
				OnRemoteStatusChanged.Broadcast();
				ScheduleDeviceReconnect();
			}
			return;
		}

		DeferOneTick([this, Token = TokenOrError]()
		{
		if (bShutdown || (DeviceSocket.IsValid() && DeviceSocket->IsConnected()))
		{
			return;
		}
		const FString DeviceId = FNeoStackDeviceLink::Get().GetDeviceId();
		const FString ConnectionId = FNeoStackDeviceLink::Get().GetConnectionId();
		const FString Url = FString::Printf(
			TEXT("%s/parties/device/%s?protocolVersion=%d&connectionId=%s&token=%s%s"),
			*WsUrlFromHttp(GatewayUrl()),
			*FGenericPlatformHttp::UrlEncode(DeviceId),
			GatewayProtocolVersion,
			*FGenericPlatformHttp::UrlEncode(ConnectionId),
			*FGenericPlatformHttp::UrlEncode(Token),
			*OrgQuery());

		DeviceSocket = FWebSocketsModule::Get().CreateWebSocket(Url, TEXT(""), TMap<FString, FString>());
		DeviceSocket->OnConnected().AddLambda([this]()
		{
			bDeviceConnected = true;
			DeviceLastInboundSeconds = FPlatformTime::Seconds();
			DeviceBackoffSeconds = BackoffMinSeconds;
			UE_LOG(LogNeoStackAI, Log, TEXT("[gateway] device socket connected"));
			FlushPendingRejects();
			OnRemoteStatusChanged.Broadcast();
		});
		DeviceSocket->OnConnectionError().AddLambda([this](const FString& Error)
		{
			bDeviceConnected = false;
			LastAnnounceError = FString::Printf(TEXT("Device socket failed: %s"), *Error);
			UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] device socket error: %s"), *Error);
			OnRemoteStatusChanged.Broadcast();
			ScheduleDeviceReconnect();
		});
		DeviceSocket->OnClosed().AddLambda([this](int32, const FString&, bool)
		{
			bDeviceConnected = false;
			OnRemoteStatusChanged.Broadcast();
			// Reconnect forever with backoff: a device that silently goes
			// dark reads as "machine off" in every picker.
			ScheduleDeviceReconnect();
		});
		DeviceSocket->OnMessage().AddLambda([this](const FString& Message)
		{
			DeviceLastInboundSeconds = FPlatformTime::Seconds();
			HandleDeviceMessage(Message);
		});
		DeviceSocket->Connect();
		});
	});
}

void FNeoGatewayClient::TeardownDeviceSocket()
{
	if (DeviceReconnectTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(DeviceReconnectTicker);
		DeviceReconnectTicker.Reset();
	}
	const bool bWasConnected = bDeviceConnected;
	bDeviceConnected = false;
	if (DeviceSocket.IsValid())
	{
		DeviceSocket->Close();
		DeviceSocket.Reset();
	}
	if (bWasConnected)
	{
		OnRemoteStatusChanged.Broadcast();
	}
}

void FNeoGatewayClient::ScheduleDeviceReconnect()
{
	using namespace NeoGatewayClientPrivate;
	if (bShutdown || DeviceReconnectTicker.IsValid())
	{
		return;
	}
	DeviceReconnectTicker = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NeoGatewayDeviceReconnect"), static_cast<float>(DeviceBackoffSeconds),
		[this](float) -> bool
		{
			DeviceReconnectTicker.Reset();
			DeviceBackoffSeconds = FMath::Min(DeviceBackoffSeconds * 2.0, BackoffMaxSeconds);
			if (FNeoStackAIModule::GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn)
			{
				ConnectDeviceSocket();
			}
			return false;
		});
}

void FNeoGatewayClient::HandleDeviceMessage(const FString& Message)
{
	using namespace NeoGatewayClientPrivate;
	const TSharedPtr<FJsonObject> Frame = ParseObject(Message);
	if (!Frame.IsValid())
	{
		return;
	}
	FString Type;
	Frame->TryGetStringField(TEXT("t"), Type);
	if (Type == TEXT("reject-ack"))
	{
		FString ChatId;
		if (Frame->TryGetStringField(TEXT("chatId"), ChatId) && !ChatId.IsEmpty())
		{
			PendingRejects.RemoveAll(
				[&ChatId](const FPendingReject& Reject) { return Reject.ChatId == ChatId; });
			UE_LOG(LogNeoStackAI, Log, TEXT("[gateway] remote-session rejection acknowledged for %s"), *ChatId);
			OnRemoteStatusChanged.Broadcast();
		}
		return;
	}
	if (Type == TEXT("reject-error"))
	{
		FString ChatId;
		FString Error;
		Frame->TryGetStringField(TEXT("chatId"), ChatId);
		Frame->TryGetStringField(TEXT("message"), Error);
		const bool bRetryable = Error.Contains(TEXT("retrying is safe"));
		if (!bRetryable && !ChatId.IsEmpty())
		{
			// Older gateways used reject-error for terminal/idempotent outcomes.
			// They are complete from this device's perspective and must not loop.
			PendingRejects.RemoveAll(
				[&ChatId](const FPendingReject& Reject) { return Reject.ChatId == ChatId; });
		}
		UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] remote-session rejection for %s was not acknowledged: %s"),
			*ChatId, *Error);
		OnRemoteStatusChanged.Broadcast();
		return;
	}
	if (Type != TEXT("assignments"))
	{
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Ids = nullptr;
	if (!Frame->TryGetArrayField(TEXT("chatIds"), Ids))
	{
		return;
	}
	TArray<FString> ChatIds;
	for (const TSharedPtr<FJsonValue>& Value : *Ids)
	{
		FString ChatId;
		if (Value->TryGetString(ChatId) && !ChatId.IsEmpty())
		{
			ChatIds.Add(ChatId);
		}
	}
	if (ChatIds.IsEmpty())
	{
		return;
	}
	// The richer entries carry the assigner's agent choice; recorded BEFORE
	// the broadcast so pickup can read it synchronously.
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (Frame->TryGetArrayField(TEXT("assignments"), Entries))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Entries)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			FString ChatId;
			FString AgentId;
			FString LocalWorkspaceId;
			if (Value->TryGetObject(Entry) && (*Entry)->TryGetStringField(TEXT("chatId"), ChatId))
			{
				if ((*Entry)->TryGetStringField(TEXT("agentId"), AgentId) && !AgentId.IsEmpty())
				{
					AssignmentAgentIds.Add(ChatId, AgentId);
				}
				if ((*Entry)->TryGetStringField(TEXT("localWorkspaceId"), LocalWorkspaceId) &&
					!LocalWorkspaceId.IsEmpty())
				{
					AssignmentLocalWorkspaceIds.Add(ChatId, LocalWorkspaceId);
				}
			}
		}
	}
	OnAssignments.Broadcast(ChatIds);
}

FString FNeoGatewayClient::GetAssignedAgentId(const FString& ChatId) const
{
	const FString* AgentId = AssignmentAgentIds.Find(ChatId);
	return AgentId ? *AgentId : FString();
}

void FNeoGatewayClient::AnnounceDevice(const FString& Name, const TArray<FString>& AgentIds,
	const TMap<FString, FString>& AgentOptionsByAgentId)
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer(
		[this, Name, AgentIds, AgentOptionsByAgentId](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown)
		{
			return;
		}
		if (!bOk)
		{
			LastAnnounceError = FString::Printf(TEXT("Device announce authentication failed: %s"), *TokenOrError);
			UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] %s"), *LastAnnounceError);
			OnRemoteStatusChanged.Broadcast();
			return;
		}
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("deviceId"), FNeoStackDeviceLink::Get().GetDeviceId());
		Body->SetStringField(TEXT("name"), Name);
		Body->SetStringField(TEXT("kind"), TEXT("plugin"));
		TArray<TSharedPtr<FJsonValue>> Agents;
		for (const FString& AgentId : AgentIds)
		{
			Agents.Add(MakeShared<FJsonValueString>(AgentId));
		}
		Body->SetArrayField(TEXT("agentIds"), Agents);
		if (!AgentOptionsByAgentId.IsEmpty())
		{
			// {agentId: [SessionConfigOption…]} — the values are the same
			// JSON the session-state publish carries, so every consumer
			// parses one shape.
			const TSharedRef<FJsonObject> Options = MakeShared<FJsonObject>();
			for (const auto& Pair : AgentOptionsByAgentId)
			{
				TArray<TSharedPtr<FJsonValue>> Parsed;
				const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Pair.Value);
				if (FJsonSerializer::Deserialize(Reader, Parsed))
				{
					Options->SetArrayField(Pair.Key, Parsed);
				}
			}
			Body->SetObjectField(TEXT("agentOptions"), Options);
		}

		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(GatewayUrl() + TEXT("/api/devices"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		SetOrgHeader(Request);
		Request->SetContentAsString(SerializeCondensed(Body));
		Request->OnProcessRequestComplete().BindLambda(
			[this](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
			{
				if (!bConnected || !Response.IsValid() || Response->GetResponseCode() >= 300)
				{
					LastAnnounceError = FString::Printf(TEXT("Device announce failed (HTTP %d)"),
						Response.IsValid() ? Response->GetResponseCode() : -1);
					UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] %s"), *LastAnnounceError);
				}
				else
				{
					LastAnnounceError.Reset();
				}
				OnRemoteStatusChanged.Broadcast();
			});
		Request->ProcessRequest();
	});
}

void FNeoGatewayClient::RejectAssignment(const FString& ChatId, const FString& Message)
{
	UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] declined remote session %s: %s"), *ChatId, *Message);
	// A websocket Send only queues bytes locally. Keep the rejection until the
	// DeviceDO confirms its terminal authority write with reject-ack, so a
	// disconnect before processing causes a resend instead of a lost refusal.
	FPendingReject* Existing = PendingRejects.FindByPredicate(
		[&ChatId](const FPendingReject& Reject) { return Reject.ChatId == ChatId; });
	if (Existing)
	{
		Existing->Message = Message;
	}
	else
	{
		if (PendingRejects.Num() >= 64)
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] pending reject queue full; dropping oldest entry"));
			PendingRejects.RemoveAt(0);
		}
		PendingRejects.Add({ChatId, Message});
	}
	if (!IsDeviceSocketConnected())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] queued reject for %s until device reconnect"), *ChatId);
		OnRemoteStatusChanged.Broadcast();
		return;
	}
	SendReject(ChatId, Message);
}

FString FNeoGatewayClient::BuildReliabilityEventJson(
	const FString& ChatId,
	const FString& Event,
	const FString& Code,
	const FString& Message)
{
	using namespace NeoGatewayClientPrivate;
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("surface"), TEXT("plugin"));
	Body->SetStringField(TEXT("chatId"), ChatId.Left(200));
	Body->SetStringField(TEXT("event"), Event.Left(100));
	Body->SetStringField(TEXT("code"), Code.Left(100));
	Body->SetStringField(TEXT("message"), Message.Left(500));
	return SerializeCondensed(Body);
}

void FNeoGatewayClient::ReportReliabilityFailure(
	const FString& ChatId,
	const FString& Event,
	const FString& Code,
	const FString& Message)
{
	using namespace NeoGatewayClientPrivate;
	if (ChatId.IsEmpty() || Event.IsEmpty() || Code.IsEmpty())
	{
		return;
	}
	const FString Body = BuildReliabilityEventJson(ChatId, Event, Code, Message);
	FNeoStackAIModule::GetAuthManager().GetBearer([this, Body](bool bOk, const FString& TokenOrError)
	{
		if (!bOk || bShutdown)
		{
			return;
		}
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(GatewayUrl() + TEXT("/api/telemetry/remote"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		SetOrgHeader(Request);
		Request->SetContentAsString(Body);
		Request->ProcessRequest();
	});
}

FString FNeoGatewayClient::GetAssignedLocalWorkspaceId(const FString& ChatId) const
{
	const FString* LocalWorkspaceId = AssignmentLocalWorkspaceIds.Find(ChatId);
	return LocalWorkspaceId ? *LocalWorkspaceId : FString();
}

void FNeoGatewayClient::SendReject(const FString& ChatId, const FString& Message)
{
	using namespace NeoGatewayClientPrivate;
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("reject"));
	Frame->SetStringField(TEXT("chatId"), ChatId);
	Frame->SetStringField(TEXT("message"), Message);
	DeviceSocket->Send(SerializeCondensed(Frame));
}

void FNeoGatewayClient::FlushPendingRejects()
{
	if (!IsDeviceSocketConnected() || PendingRejects.IsEmpty())
	{
		return;
	}
	for (const FPendingReject& Reject : PendingRejects)
	{
		SendReject(Reject.ChatId, Reject.Message);
	}
	UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] resent %d queued remote-session rejects; awaiting ack"),
		PendingRejects.Num());
}

// ── Session channel ─────────────────────────────────────────────────────

void FNeoGatewayClient::OpenSession(const FString& ChatId, int64 SinceSeq)
{
	check(IsInGameThread());
	FSessionSocket& State = Sessions.FindOrAdd(ChatId);
	State.SinceSeq = SinceSeq;
	State.bClosedByUs = false;
	if (State.bTerminal)
	{
		// SUPERSEDED/FORBIDDEN stays terminal until an explicit re-open with a
		// fresh claim; the caller must CloseSession first to reset.
		return;
	}
	if (State.Socket.IsValid() && State.Socket->IsConnected())
	{
		return;
	}
	ConnectSessionSocket(ChatId);
}

void FNeoGatewayClient::CloseSession(const FString& ChatId)
{
	FSessionSocket* State = Sessions.Find(ChatId);
	if (!State)
	{
		return;
	}
	State->bClosedByUs = true;
	if (State->ReconnectTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(State->ReconnectTicker);
	}
	if (State->Socket.IsValid())
	{
		State->Socket->Close();
	}
	Sessions.Remove(ChatId);
}

bool FNeoGatewayClient::IsSessionConnected(const FString& ChatId) const
{
	const FSessionSocket* State = Sessions.Find(ChatId);
	return State && State->bHelloReceived && State->Socket.IsValid() && State->Socket->IsConnected();
}

void FNeoGatewayClient::ConnectSessionSocket(const FString& ChatId)
{
	using namespace NeoGatewayClientPrivate;
	FSessionSocket* Attempt = Sessions.Find(ChatId);
	if (bShutdown || !Attempt || Attempt->bClosedByUs || Attempt->bTerminal)
	{
		return;
	}
	const uint64 Generation = ++NextSessionConnectionGeneration;
	Attempt->ConnectionGeneration = Generation;
	FNeoStackAIModule::GetAuthManager().GetBearer([this, ChatId, Generation](bool bOk, const FString& TokenOrError)
	{
		const FSessionSocket* Current = Sessions.Find(ChatId);
		if (!Current || Current->ConnectionGeneration != Generation)
		{
			return;
		}
		if (bShutdown || !bOk)
		{
			if (!bOk)
			{
				ScheduleSessionReconnect(ChatId);
			}
			return;
		}
		DeferOneTick([this, ChatId, Generation, Token = TokenOrError]()
		{
		FSessionSocket* State = Sessions.Find(ChatId);
		if (bShutdown || !State || State->ConnectionGeneration != Generation
			|| State->bClosedByUs || State->bTerminal
			|| (State->Socket.IsValid() && State->Socket->IsConnected()))
		{
			return;
		}

		// deviceId is not optional: the SessionDO admits an executor only when
		// the connecting device IS the session's assigned executor device.
		// Without it the attach is FORBIDDEN, the socket goes terminal, and
		// queued commands (the user's prompts) are never delivered.
		const FString Url = FString::Printf(
			TEXT("%s/parties/session/%s?protocolVersion=%d&role=executor&since=%lld&deviceId=%s&token=%s%s"),
			*WsUrlFromHttp(GatewayUrl()),
			*FGenericPlatformHttp::UrlEncode(ChatId),
			GatewayProtocolVersion,
			State->SinceSeq,
			*FGenericPlatformHttp::UrlEncode(FNeoStackDeviceLink::Get().GetDeviceId()),
			*FGenericPlatformHttp::UrlEncode(Token),
			*OrgQuery());

		const TSharedPtr<IWebSocket> Socket =
			FWebSocketsModule::Get().CreateWebSocket(Url, TEXT(""), TMap<FString, FString>());
		State->Socket = Socket;
		State->bHelloReceived = false;
		State->LastInboundSeconds = FPlatformTime::Seconds();

		Socket->OnConnectionError().AddLambda([this, ChatId, Generation, Socket](const FString& Error)
		{
			const FSessionSocket* CurrentSocket = Sessions.Find(ChatId);
			if (!CurrentSocket || CurrentSocket->ConnectionGeneration != Generation || CurrentSocket->Socket != Socket)
			{
				return;
			}
			UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] session %s socket error: %s"), *ChatId, *Error);
			ScheduleSessionReconnect(ChatId);
		});
		Socket->OnClosed().AddLambda([this, ChatId, Generation, Socket](int32, const FString& Reason, bool)
		{
			FSessionSocket* Closed = Sessions.Find(ChatId);
			if (!Closed || Closed->ConnectionGeneration != Generation || Closed->Socket != Socket
				|| Closed->bClosedByUs || Closed->bTerminal)
			{
				return;
			}
			Closed->bHelloReceived = false;
			OnSessionClosed.Broadcast(ChatId, /*bTerminal*/ false, FString(), Reason);
			ScheduleSessionReconnect(ChatId);
		});
		Socket->OnMessage().AddLambda([this, ChatId, Generation, Socket](const FString& Message)
		{
			FSessionSocket* CurrentSocket = Sessions.Find(ChatId);
			if (!CurrentSocket || CurrentSocket->ConnectionGeneration != Generation || CurrentSocket->Socket != Socket)
			{
				return;
			}
			CurrentSocket->LastInboundSeconds = FPlatformTime::Seconds();
			HandleSessionMessage(ChatId, Message);
		});
		Socket->Connect();
		});
	});
}

void FNeoGatewayClient::ScheduleSessionReconnect(const FString& ChatId)
{
	using namespace NeoGatewayClientPrivate;
	FSessionSocket* State = Sessions.Find(ChatId);
	if (bShutdown || !State || State->bClosedByUs || State->bTerminal || State->ReconnectTicker.IsValid())
	{
		return;
	}
	const double Delay = State->ReconnectBackoffSeconds;
	State->ReconnectBackoffSeconds = FMath::Min(Delay * 2.0, BackoffMaxSeconds);
	State->ReconnectTicker = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NeoGatewaySessionReconnect"), static_cast<float>(Delay),
		[this, ChatId](float) -> bool
		{
			if (FSessionSocket* Retry = Sessions.Find(ChatId))
			{
				Retry->ReconnectTicker.Reset();
				if (!Retry->bClosedByUs && !Retry->bTerminal)
				{
					ConnectSessionSocket(ChatId);
				}
			}
			return false;
		});
}

void FNeoGatewayClient::HandleSessionMessage(const FString& ChatId, const FString& Message)
{
	using namespace NeoGatewayClientPrivate;
	FSessionSocket* State = Sessions.Find(ChatId);
	if (!State)
	{
		return;
	}
	const TSharedPtr<FJsonObject> Frame = ParseObject(Message);
	if (!Frame.IsValid())
	{
		return;
	}
	FString Type;
	Frame->TryGetStringField(TEXT("t"), Type);

	if (Type == TEXT("hello"))
	{
		double LastSeq = -1.0;
		Frame->TryGetNumberField(TEXT("lastSeq"), LastSeq);
		State->bHelloReceived = true;
		State->ReconnectBackoffSeconds = BackoffMinSeconds;
		OnSessionOpened.Broadcast(ChatId, static_cast<int64>(LastSeq));
		return;
	}
	if (Type == TEXT("commands"))
	{
		const TArray<TSharedPtr<FJsonValue>>* Commands = nullptr;
		if (Frame->TryGetArrayField(TEXT("commands"), Commands))
		{
			OnSessionCommands.Broadcast(ChatId, *Commands);
		}
		return;
	}
	if (Type == TEXT("append-ack"))
	{
		FString AppendId;
		double AcceptedThroughSeq = -1.0;
		if (Frame->TryGetStringField(TEXT("appendId"), AppendId) &&
			Frame->TryGetNumberField(TEXT("acceptedThroughSeq"), AcceptedThroughSeq))
		{
			OnAppendAck.Broadcast(ChatId, AppendId, static_cast<int64>(AcceptedThroughSeq));
		}
		return;
	}
	if (Type == TEXT("error"))
	{
		FString Code;
		FString ErrorMessage;
		FString AppendId;
		Frame->TryGetStringField(TEXT("code"), Code);
		Frame->TryGetStringField(TEXT("message"), ErrorMessage);
		Frame->TryGetStringField(TEXT("appendId"), AppendId);
		const bool bAppendFailure =
			Code == TEXT("BAD_RECORDS") ||
			Code == TEXT("JOURNAL_GAP") ||
			Code == TEXT("JOURNAL_CONFLICT") ||
			Code == TEXT("RECORD_TOO_LARGE") ||
			Code == TEXT("BATCH_TOO_LARGE") ||
			Code == TEXT("APPEND_ID_CONFLICT");
		if (bAppendFailure && !AppendId.IsEmpty())
		{
			OnAppendFailed.Broadcast(ChatId, AppendId, Code, ErrorMessage);
			return;
		}
		// Terminal refusals: reconnecting would fight the new executor for
		// the seq sequence (SUPERSEDED) or just be refused again (FORBIDDEN).
		if (Code == TEXT("SUPERSEDED") || Code == TEXT("FORBIDDEN") || Code == TEXT("SESSION_DELETED"))
		{
			ReportReliabilityFailure(ChatId, TEXT("session_connection_terminal"), Code,
				ErrorMessage.IsEmpty() ? Code : ErrorMessage);
			State->bTerminal = true;
			if (State->Socket.IsValid())
			{
				State->Socket->Close();
			}
			OnSessionClosed.Broadcast(ChatId, /*bTerminal*/ true, Code,
				ErrorMessage.IsEmpty() ? Code : ErrorMessage);
		}
		else
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] session %s: %s %s"), *ChatId, *Code, *ErrorMessage);
		}
	}
	// replay/records/presence/state are viewer concerns — the executor owns
	// the journal and its own state; ignore them here.
}

bool FNeoGatewayClient::SendOnSession(const FString& ChatId, const TSharedRef<FJsonObject>& Frame)
{
	using namespace NeoGatewayClientPrivate;
	FSessionSocket* State = Sessions.Find(ChatId);
	if (!State || !State->bHelloReceived || !State->Socket.IsValid() || !State->Socket->IsConnected())
	{
		return false;
	}
	State->Socket->Send(SerializeCondensed(Frame));
	return true;
}

bool FNeoGatewayClient::SendAppend(
	const FString& ChatId,
	const TArray<TSharedPtr<FJsonValue>>& Records,
	FString& OutAppendId)
{
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("append"));
	const FString AppendId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	Frame->SetStringField(TEXT("appendId"), AppendId);
	Frame->SetArrayField(TEXT("records"), Records);
	if (!SendOnSession(ChatId, Frame))
	{
		return false;
	}
	OutAppendId = AppendId;
	return true;
}

bool FNeoGatewayClient::SendAck(const FString& ChatId, const TArray<int64>& Seqs)
{
	TArray<TSharedPtr<FJsonValue>> SeqValues;
	for (const int64 Seq : Seqs)
	{
		SeqValues.Add(MakeShared<FJsonValueNumber>(static_cast<double>(Seq)));
	}
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("ack"));
	Frame->SetArrayField(TEXT("seqs"), SeqValues);
	return SendOnSession(ChatId, Frame);
}

bool FNeoGatewayClient::SendState(const FString& ChatId, const TSharedRef<FJsonObject>& State)
{
	const TSharedRef<FJsonObject> Frame = MakeShared<FJsonObject>();
	Frame->SetStringField(TEXT("t"), TEXT("state"));
	Frame->SetObjectField(TEXT("state"), State);
	return SendOnSession(ChatId, Frame);
}

void FNeoGatewayClient::FetchReplay(
	const FString& ChatId,
	int32 MaxRecords,
	int32 MaxBytes,
	TFunction<void(bool, const TArray<TSharedPtr<FJsonValue>>&, int64)> Done)
{
	const TSharedRef<FReplayRequestState> Replay = MakeShared<FReplayRequestState>();
	Replay->MaxRecords = MaxRecords;
	Replay->MaxBytes = MaxBytes;
	Replay->Done = MoveTemp(Done);
	FetchReplayPage(ChatId, -1, Replay);
}

void FNeoGatewayClient::FetchReplayPage(
	const FString& ChatId,
	int64 Since,
	const TSharedRef<FReplayRequestState>& Replay)
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer([this, ChatId, Since, Replay](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown || Replay->bDone)
		{
			return;
		}
		if (!bOk)
		{
			Replay->bDone = true;
			Replay->Done(false, Replay->Rows, Replay->LastSeq);
			return;
		}

		// Assignments arrive on the device socket's OnMessage — i.e. inside
		// the LWS manager's tick — and adoption starts here, so the replay
		// socket MUST NOT be created in this stack (see DeferOneTick).
		DeferOneTick([this, ChatId, Since, Replay, Token = TokenOrError]()
		{
		if (bShutdown || Replay->bDone)
		{
			return;
		}
		const FString Url = FString::Printf(
			TEXT("%s/parties/session/%s?protocolVersion=%d&role=viewer&since=%lld&token=%s%s"),
			*WsUrlFromHttp(GatewayUrl()),
			*FGenericPlatformHttp::UrlEncode(ChatId),
			GatewayProtocolVersion,
			Since,
			*FGenericPlatformHttp::UrlEncode(Token),
			*OrgQuery());

		// Page-local completion state: each bounded frame owns one short-lived
		// socket. The request-level state accumulates rows across pages.
		struct FReplayPageState
		{
			TSharedPtr<IWebSocket> Socket;
			bool bDone = false;
			FTSTicker::FDelegateHandle Timeout;
		};
		const TSharedRef<FReplayPageState> Page = MakeShared<FReplayPageState>();
		const TSharedRef<TFunction<void(bool, bool, int64)>> Finish =
			MakeShared<TFunction<void(bool, bool, int64)>>();
		*Finish = [this, ChatId, Since, Replay, Page](bool bSucceeded, bool bHasMore, int64 NextSince)
		{
			if (Page->bDone || Replay->bDone)
			{
				return;
			}
			Page->bDone = true;
			if (Page->Timeout.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(Page->Timeout);
			}
			// Finish fires from a socket callback; closing there
			// would mutate the LWS manager's array mid-tick. The captured
			// shared ptr keeps the socket alive until the deferred close.
			if (Page->Socket.IsValid())
			{
				const TSharedPtr<IWebSocket> Socket = Page->Socket;
				Page->Socket.Reset();
				DeferOneTick([Socket]()
				{
					if (Socket.IsValid())
					{
						Socket->Close();
					}
				});
			}
			if (!bSucceeded)
			{
				Replay->bDone = true;
				Replay->Done(false, Replay->Rows, Replay->LastSeq);
				return;
			}
			if (bHasMore)
			{
				// Never pretend a capped prefix is a complete transcript. Doing
				// so would set ServerSeq past records absent from the local journal.
				if (NextSince <= Since || Replay->Rows.Num() >= Replay->MaxRecords || Replay->Bytes >= Replay->MaxBytes)
				{
					Replay->bDone = true;
					Replay->Done(false, Replay->Rows, Replay->LastSeq);
					return;
				}
				DeferOneTick([this, ChatId, NextSince, Replay]()
				{
					FetchReplayPage(ChatId, NextSince, Replay);
				});
				return;
			}
			Replay->bDone = true;
			Replay->Done(true, Replay->Rows, Replay->LastSeq);
		};

		const TSharedPtr<IWebSocket> Socket =
			FWebSocketsModule::Get().CreateWebSocket(Url, TEXT(""), TMap<FString, FString>());
		Page->Socket = Socket;

		// Bound the whole wait so a silent socket cannot hang adoption.
		Page->Timeout = FTSTicker::GetCoreTicker().AddTicker(
			TEXT("NeoGatewayReplayTimeout"), 30.0f,
			[Finish](float) -> bool
			{
				(*Finish)(false, false, -1);
				return false;
			});

		Socket->OnConnectionError().AddLambda([Finish](const FString&)
		{
			(*Finish)(false, false, -1);
		});
		Socket->OnClosed().AddLambda([Finish](int32, const FString&, bool)
		{
			(*Finish)(false, false, -1);
		});
		Socket->OnMessage().AddLambda([Replay, Finish](const FString& Message)
		{
			const TSharedPtr<FJsonObject> Frame = ParseObject(Message);
			if (!Frame.IsValid())
			{
				return;
			}
			FString Type;
			Frame->TryGetStringField(TEXT("t"), Type);
			if (Type == TEXT("hello"))
			{
				double LastSeq = -1.0;
				Frame->TryGetNumberField(TEXT("lastSeq"), LastSeq);
				Replay->LastSeq = FMath::Max(Replay->LastSeq, static_cast<int64>(LastSeq));
				return;
			}
			if (Type == TEXT("replay"))
			{
				const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
				if (Frame->TryGetArrayField(TEXT("records"), Rows))
				{
					for (const TSharedPtr<FJsonValue>& Row : *Rows)
					{
						if (Replay->Rows.Num() >= Replay->MaxRecords || Replay->Bytes >= Replay->MaxBytes)
						{
							break;
						}
						const TSharedPtr<FJsonObject>* RowObject = nullptr;
						if (Row.IsValid() && Row->TryGetObject(RowObject))
						{
							FString RowJson;
							const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
								TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&RowJson);
							FJsonSerializer::Serialize(RowObject->ToSharedRef(), Writer);
							Replay->Bytes += RowJson.Len();
							Replay->Rows.Add(Row);
						}
					}
				}
				bool bHasMore = false;
				double NextSince = -1.0;
				Frame->TryGetBoolField(TEXT("hasMore"), bHasMore);
				Frame->TryGetNumberField(TEXT("nextSince"), NextSince);
				(*Finish)(true, bHasMore, static_cast<int64>(NextSince));
				return;
			}
			if (Type == TEXT("error"))
			{
				(*Finish)(false, false, -1);
			}
		});
		Socket->Connect();
		});
	});
}

void FNeoGatewayClient::CreateSession(
	const FString& ChatId,
	const FString& AgentId,
	const FString& ProviderSessionId,
	TFunction<void(bool, const FString&, const FString&)> Done)
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer([this, ChatId, AgentId, ProviderSessionId, Done](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown)
		{
			return;
		}
		if (!bOk)
		{
			Done(false, TokenOrError, FString());
			return;
		}
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("chatId"), ChatId);
		Body->SetStringField(TEXT("deviceId"), FNeoStackDeviceLink::Get().GetDeviceId());
		Body->SetStringField(TEXT("runtime"), TEXT("local"));
		// This editor IS the target device, so it is online by construction.
		// The gateway's fail-closed offline check reads a presence lease that
		// can lag the announce by a cache window.
		Body->SetBoolField(TEXT("allowOffline"), true);
		if (!AgentId.IsEmpty())
		{
			Body->SetStringField(TEXT("agentId"), AgentId);
		}
		if (!ProviderSessionId.IsEmpty())
		{
			Body->SetStringField(TEXT("providerSessionId"), ProviderSessionId);
		}
		// The workspace identity lets the session resolve its project through
		// the workspace link — including links made later (retro-filing).
		Body->SetStringField(TEXT("localWorkspaceId"), LocalWorkspaceId());

		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(GatewayUrl() + TEXT("/api/sessions"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		SetOrgHeader(Request);
		Request->SetContentAsString(SerializeCondensed(Body));
		Request->OnProcessRequestComplete().BindLambda(
			[Done](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
			{
				if (!bConnected || !Response.IsValid())
				{
					Done(false, TEXT("network unreachable"), FString());
					return;
				}
				if (Response->GetResponseCode() >= 300)
				{
					FString Error = FString::Printf(TEXT("HTTP %d"), Response->GetResponseCode());
					FString Code;
					if (const TSharedPtr<FJsonObject> Parsed = ParseObject(Response->GetContentAsString()))
					{
						FString BodyError;
						if (Parsed->TryGetStringField(TEXT("error"), BodyError) && !BodyError.IsEmpty())
						{
							Error = BodyError;
						}
						// Kept separate from the message: the caller needs to
						// know WHICH refusal this is, and the copy is free to
						// be reworded without breaking that.
						Parsed->TryGetStringField(TEXT("code"), Code);
					}
					Done(false, Error, Code);
					return;
				}
				Done(true, FString(), FString());
			});
		Request->ProcessRequest();
	});
}

void FNeoGatewayClient::CancelSession(
	const FString& ChatId,
	TFunction<void(bool, const FString&, const FString&)> Done)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("surface"), TEXT("plugin"));
	PostSessionControl(ChatId, TEXT("cancel"), Body, MoveTemp(Done));
}

void FNeoGatewayClient::ReassignSessionHere(
	const FString& ChatId,
	TFunction<void(bool, const FString&, const FString&)> Done)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("deviceId"), FNeoStackDeviceLink::Get().GetDeviceId());
	PostSessionControl(ChatId, TEXT("reassign"), Body, MoveTemp(Done));
}

void FNeoGatewayClient::PostSessionControl(
	const FString& ChatId,
	const FString& Action,
	const TSharedRef<FJsonObject>& Body,
	TFunction<void(bool, const FString&, const FString&)> Done)
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer(
		[this, ChatId, Action, Body, Done = MoveTemp(Done)](bool bOk, const FString& TokenOrError) mutable
		{
			if (bShutdown) return;
			if (!bOk)
			{
				Done(false, TokenOrError, FString());
				return;
			}
			const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(GatewayUrl() + FString::Printf(TEXT("/api/sessions/%s/%s"), *FGenericPlatformHttp::UrlEncode(ChatId), *Action));
			Request->SetVerb(TEXT("POST"));
			Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
			Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
			SetOrgHeader(Request);
			Request->SetContentAsString(SerializeCondensed(Body));
			Request->OnProcessRequestComplete().BindLambda(
				[Done = MoveTemp(Done)](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected) mutable
				{
					if (!bConnected || !Response.IsValid())
					{
						Done(false, TEXT("network unreachable"), FString());
						return;
					}
					FString Error;
					FString Code;
					if (Response->GetResponseCode() >= 300)
					{
						Error = FString::Printf(TEXT("HTTP %d"), Response->GetResponseCode());
						if (const TSharedPtr<FJsonObject> Parsed = ParseObject(Response->GetContentAsString()))
						{
							Parsed->TryGetStringField(TEXT("error"), Error);
							Parsed->TryGetStringField(TEXT("code"), Code);
						}
						Done(false, Error, Code);
						return;
					}
					Done(true, FString(), FString());
				});
			Request->ProcessRequest();
		});
}

// ── Orgs + workspace registration ───────────────────────────────────────

void FNeoGatewayClient::FetchOrganizations(TFunction<void(
	bool,
	const TArray<TSharedPtr<FJsonValue>>&,
	const FString&,
	const FString&)> Done)
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer([this, Done](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown)
		{
			return;
		}
		if (!bOk)
		{
			Done(false, {}, TokenOrError, TEXT("AUTH_UNAVAILABLE"));
			return;
		}
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		// No org header on purpose: this call must work with a stale token
		// org — it is how a client bootstraps its picker.
		Request->SetURL(GatewayUrl() + TEXT("/api/orgs"));
		Request->SetVerb(TEXT("GET"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		Request->OnProcessRequestComplete().BindLambda(
			[Done](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
			{
				if (!bConnected || !Response.IsValid() || Response->GetResponseCode() >= 300)
				{
					FString Error;
					FString Code;
					ReadGatewayFailure(Response, Error, Code);
					Done(false, {}, Error, Code);
					return;
				}
				const TSharedPtr<FJsonObject> Body = ParseObject(Response->GetContentAsString());
				const TArray<TSharedPtr<FJsonValue>>* Orgs = nullptr;
				if (Body.IsValid() && Body->TryGetArrayField(TEXT("orgs"), Orgs))
				{
					Done(true, *Orgs, FString(), FString());
				}
				else
				{
					Done(false, {}, TEXT("Gateway returned a malformed organizations response"),
						TEXT("MALFORMED_RESPONSE"));
				}
			});
		// See VerifyFabOrder: a failed start already completes the delegate.
		Request->ProcessRequest();
	});
}

void FNeoGatewayClient::VerifyFabOrder(const FString& OrderId, TFunction<void(
	bool,
	TSharedPtr<FJsonObject>,
	const FString&,
	const FString&)> Done)
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer([this, OrderId, Done](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown)
		{
			Done(false, nullptr, TEXT("Licence requests are unavailable during shutdown."), TEXT("SHUTDOWN"));
			return;
		}
		if (!bOk)
		{
			Done(false, nullptr, TokenOrError, TEXT("AUTH_UNAVAILABLE"));
			return;
		}
		const auto Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("orderId"), OrderId);
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		// No org header on purpose: licences are user-scoped and a brand new
		// account has no organization yet.
		Request->SetURL(GatewayUrl() + TEXT("/api/lifetime/verify-order"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		Request->SetContentAsString(SerializeCondensed(Body));
		Request->OnProcessRequestComplete().BindLambda(
			[Done](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
			{
				if (!bConnected || !Response.IsValid() || Response->GetResponseCode() >= 300)
				{
					FString Error;
					FString Code;
					ReadGatewayFailure(Response, Error, Code);
					Done(false, nullptr, Error, Code);
					return;
				}
				const TSharedPtr<FJsonObject> Parsed = ParseObject(Response->GetContentAsString());
				if (Parsed.IsValid())
				{
					Done(true, Parsed, FString(), FString());
				}
				else
				{
					Done(false, nullptr, TEXT("Gateway returned a malformed verification response"),
						TEXT("MALFORMED_RESPONSE"));
				}
			});
		// A request that fails to start still completes through the delegate:
		// FHttpRequestCommon::PreProcess calls FinishRequestNotInHttpManager,
		// which fires OnProcessRequestComplete(bConnected=false) synchronously
		// on the game thread. Adding a fallback here would report twice.
		Request->ProcessRequest();
	});
}

FString FNeoGatewayClient::LocalWorkspaceId()
{
	// Hash of the normalized .uproject path: stable across editor sessions,
	// distinct per checkout — the shared workspace identity rule.
	const FString ProjectPath =
		FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()).ToLower();
	return FMD5::HashAnsiString(*ProjectPath);
}

void FNeoGatewayClient::FetchWorkspaceCatalog(TFunction<void(
	bool,
	TSharedPtr<FJsonObject>,
	const FString&,
	const FString&)> Done)
{
	using namespace NeoGatewayClientPrivate;
	check(IsInGameThread());
	if (bShutdown) { Done(false, nullptr, TEXT("Project requests are unavailable during shutdown."), TEXT("SHUTDOWN")); return; }
	if (!WorkspaceRequests) WorkspaceRequests = MakeShared<NeoStackWorkspaceLink::FRequestOwner>();
	const auto Owner = WorkspaceRequests.ToSharedRef();
	const auto State = Owner->Begin([Done](const NeoStackWorkspaceLink::FRequestResult& Result)
	{
		if (!Result.Error.IsEmpty()) { Done(false, nullptr, Result.Error, Result.Code); return; }
		const auto& Response = Result.Response;
		if (!Result.bConnected || !Response || Response->GetResponseCode() < 200 || Response->GetResponseCode() >= 300)
		{
			FString Error, Code; ReadWorkspaceFailureBounded(Response, Error, Code);
			Done(false, nullptr, Error, Code); return;
		}
		// The transport still owns response buffering. Bound string conversion,
		// DOM construction and recursive DOM destruction before parsing.
		constexpr int32 MaxCatalogBytes = 4 * 1024 * 1024;
		if (Response->GetContent().Num() > MaxCatalogBytes)
		{ Done(false, nullptr, TEXT("The project catalog is too large to display."), TEXT("RESPONSE_LIMIT")); return; }
		const FString Json = Response->GetContentAsString();
		if (!NeoStackNativeChat::IsNativeJsonArgumentSafe(Json, MaxCatalogBytes))
		{ Done(false, nullptr, TEXT("The project catalog exceeds supported nesting or size."), TEXT("RESPONSE_LIMIT")); return; }
		const auto Body = ParseObject(Json);
		if (!Body) { Done(false, nullptr, TEXT("Gateway returned a malformed projects response"), TEXT("MALFORMED_RESPONSE")); return; }
		Done(true, Body, FString(), FString());
	});
	if (!State) { Done(false, nullptr, TEXT("Too many project requests are still finishing. Wait a moment, then reload."), TEXT("REQUEST_LIMIT")); return; }
	const TWeakPtr<NeoStackWorkspaceLink::FRequestOwner::FRequest> Weak = State;
	const TWeakPtr<NeoStackWorkspaceLink::FRequestOwner> WeakOwner = Owner;
	Owner->AwaitBearer(State.ToSharedRef(),
		[](NeoStackWorkspaceLink::FCompletion Callback) { FNeoStackAIModule::GetAuthManager().GetBearer(MoveTemp(Callback)); },
		[WeakOwner, Weak](bool bOk, const FString& TokenOrError)
	{
		const auto LiveOwner = WeakOwner.Pin(); const auto Live = Weak.Pin();
		if (!LiveOwner || !Live || !Live->IsActive()) return;
		if (!bOk) { LiveOwner->Finish(Live.ToSharedRef(), {nullptr, false, TokenOrError, TEXT("AUTH_UNAVAILABLE")}); return; }
		const auto Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(GatewayUrl() + TEXT("/api/workspaces"));
		Request->SetVerb(TEXT("GET"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		SetOrgHeader(Request);
		if (!LiveOwner->Attach(Live.ToSharedRef(), Request)) return;
		Request->OnProcessRequestComplete().BindLambda([WeakOwner, Weak](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			const auto CompletedOwner = WeakOwner.Pin(); const auto Completed = Weak.Pin();
			if (CompletedOwner && Completed) CompletedOwner->Finish(Completed.ToSharedRef(), {MoveTemp(Response), bConnected, {}, {}});
		});
		if (!Request->ProcessRequest()) LiveOwner->Finish(Live.ToSharedRef(), {nullptr, false, TEXT("The project request could not start. Reload to retry."), TEXT("REQUEST_NOT_STARTED")});
	});
}

void FNeoGatewayClient::LinkWorkspace(const FString& ProjectId, TFunction<void(bool, const FString&)> Done,
	TFunction<bool()> IsStillEligible)
{
	using namespace NeoGatewayClientPrivate;
	check(IsInGameThread());
	if (bShutdown) { Done(false, TEXT("Project requests are unavailable during shutdown.")); return; }
	if (!WorkspaceRequests) WorkspaceRequests = MakeShared<NeoStackWorkspaceLink::FRequestOwner>();
	const auto Owner = WorkspaceRequests.ToSharedRef();
	const auto State = Owner->Begin([Done](const NeoStackWorkspaceLink::FRequestResult& Result)
	{
		if (!Result.Error.IsEmpty()) { Done(false, Result.Error); return; }
		if (!Result.bConnected || !Result.Response) { Done(false, TEXT("network unreachable")); return; }
		const int32 Code = Result.Response->GetResponseCode();
		if (Code < 200 || Code >= 300)
		{
			FString Error, RecoveryCode; ReadWorkspaceFailureBounded(Result.Response, Error, RecoveryCode);
			Done(false, Error); return;
		}
		Done(true, FString());
	});
	if (!State) { Done(false, TEXT("Too many project requests are still finishing. Wait a moment, then reload.")); return; }
	const TWeakPtr<NeoStackWorkspaceLink::FRequestOwner::FRequest> Weak = State;
	const TWeakPtr<NeoStackWorkspaceLink::FRequestOwner> WeakOwner = Owner;
	NeoStackWorkspaceLink::AwaitBearer(
		[Owner, State](NeoStackWorkspaceLink::FCompletion Callback)
		{
			Owner->AwaitBearer(State.ToSharedRef(),
				[](NeoStackWorkspaceLink::FCompletion OnBearer) { FNeoStackAIModule::GetAuthManager().GetBearer(MoveTemp(OnBearer)); }, MoveTemp(Callback));
		},
		[]
		{
			const auto& Auth = FNeoStackAIModule::GetAuthManager();
			return NeoStackWorkspaceLink::FAccountIdentity{Auth.GetState().User.Id, Auth.GetActiveOrgId(),
				Auth.GetState().Status == ENeoStackAuthStatus::SignedIn};
		}, MoveTemp(IsStillEligible), [WeakOwner, Weak, ProjectId](const FString& TokenOrError)
	{
		const auto LiveOwner = WeakOwner.Pin(); const auto Live = Weak.Pin();
		if (!LiveOwner || !Live || !Live->IsActive()) return;
		const auto Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("deviceId"), FNeoStackDeviceLink::Get().GetDeviceId());
		Body->SetStringField(TEXT("localWorkspaceId"), LocalWorkspaceId());
		// Explicit null unlinks; an omitted field is invalid in the gateway contract.
		if (ProjectId.IsEmpty()) Body->SetField(TEXT("projectId"), MakeShared<FJsonValueNull>());
		else Body->SetStringField(TEXT("projectId"), ProjectId);
		const auto Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(GatewayUrl() + TEXT("/api/workspaces/link"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		SetOrgHeader(Request);
		Request->SetContentAsString(SerializeCondensed(Body));
		if (!LiveOwner->Attach(Live.ToSharedRef(), Request)) return;
		Request->OnProcessRequestComplete().BindLambda([WeakOwner, Weak](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			const auto CompletedOwner = WeakOwner.Pin(); const auto Completed = Weak.Pin();
			if (CompletedOwner && Completed) CompletedOwner->Finish(Completed.ToSharedRef(), {MoveTemp(Response), bConnected, {}, {}});
		});
		if (!Request->ProcessRequest()) LiveOwner->Finish(Live.ToSharedRef(), {nullptr, false, TEXT("The link request could not start. Reload projects before retrying."), TEXT("REQUEST_NOT_STARTED")});
	}, [WeakOwner, Weak](bool, const FString& Error)
	{
		const auto LiveOwner = WeakOwner.Pin(); const auto Live = Weak.Pin();
		if (LiveOwner && Live) LiveOwner->Finish(Live.ToSharedRef(), {nullptr, false, Error, TEXT("AUTH_UNAVAILABLE")});
	});
}

void FNeoGatewayClient::RegisterWorkspace()
{
	using namespace NeoGatewayClientPrivate;
	FNeoStackAIModule::GetAuthManager().GetBearer([this](bool bOk, const FString& TokenOrError)
	{
		if (bShutdown)
		{
			return;
		}
		if (!bOk)
		{
			bWorkspaceRegistered = false;
			LastAnnounceError = FString::Printf(TEXT("Workspace registration authentication failed: %s"), *TokenOrError);
			UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] %s"), *LastAnnounceError);
			OnRemoteStatusChanged.Broadcast();
			return;
		}
		const TSharedRef<FJsonObject> Source = MakeShared<FJsonObject>();
		const FString GitDir = FPaths::Combine(FPaths::ProjectDir(), TEXT(".git"));
		Source->SetStringField(TEXT("kind"),
			(FPaths::DirectoryExists(GitDir) || FPaths::FileExists(GitDir)) ? TEXT("git") : TEXT("folder"));

		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("deviceId"), FNeoStackDeviceLink::Get().GetDeviceId());
		Body->SetStringField(TEXT("localWorkspaceId"), LocalWorkspaceId());
		Body->SetStringField(TEXT("name"), FApp::GetProjectName());
		Body->SetObjectField(TEXT("source"), Source);
		// Device ids are per project; older installs used a single per-install
		// id. Name it so the gateway can move this workspace's chats off the
		// dead device onto this one; idempotent, so it rides every announce.
		const TArray<FString> LegacyDeviceIds = FNeoStackDeviceLink::Get().GetLegacyDeviceIds();
		if (!LegacyDeviceIds.IsEmpty())
		{
			TArray<TSharedPtr<FJsonValue>> Previous;
			for (const FString& LegacyDeviceId : LegacyDeviceIds)
			{
				Previous.Add(MakeShared<FJsonValueString>(LegacyDeviceId));
			}
			Body->SetArrayField(TEXT("previousDeviceIds"), Previous);
		}

		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(GatewayUrl() + TEXT("/api/workspaces"));
		Request->SetVerb(TEXT("POST"));
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *TokenOrError));
		SetOrgHeader(Request);
		Request->SetContentAsString(SerializeCondensed(Body));
		Request->OnProcessRequestComplete().BindLambda(
			[this](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
			{
				bWorkspaceRegistered = bConnected && Response.IsValid() && Response->GetResponseCode() < 300;
				if (!bWorkspaceRegistered)
				{
					// Best-effort: sessions still work, they just file under
					// "No project" until the next announce retries.
					LastAnnounceError = FString::Printf(TEXT("Workspace registration failed (HTTP %d)"),
						Response.IsValid() ? Response->GetResponseCode() : -1);
					UE_LOG(LogNeoStackAI, Warning, TEXT("[gateway] %s"), *LastAnnounceError);
				}
				OnRemoteStatusChanged.Broadcast();
			});
		Request->ProcessRequest();
	});
}
