// Copyright 2025 Betide Studio. All Rights Reserved.

#include "MCPServer.h"
#include "Tools/GuidedCheckTool.h"
#include "MCPProtocol.h"
#include "MCPToolTimeoutScheduler.h"
#include "NeoStackAIModule.h"
#include "ACPSettings.h"
#include "UserPreferencesSubsystem.h"
#include "Tools/NeoStackToolRegistry.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Async/Async.h"
#include "Misc/Paths.h"
#include "Misc/Guid.h"

namespace
{
	constexpr const TCHAR* MCP_DEFAULT_PROTOCOL_VERSION = UE::NeoStack::MCP::DefaultLegacyProtocolVersion;
	constexpr int64 MCP_TASK_TTL_MSEC = 60 * 60 * 1000;
	constexpr int32 MCP_TASK_POLL_INTERVAL_MSEC = 1000;
	constexpr double MCP_STREAMABLE_SESSION_TTL_SECONDS = 3.73 * 60.0 * 60.0; // Session TTL
	constexpr int32 MCP_MAX_REQUEST_BODY_BYTES = 4254 * 1024; // Request body cap
	constexpr int32 MCP_MAX_STREAMABLE_EVENTS_PER_SESSION = 256;
	constexpr int32 MCP_MAX_TOOL_USE_RECORDS = 256;
	constexpr int32 MCP_MAX_TOOL_USE_CLIENT_CHARS = 128;
	constexpr int32 MCP_MAX_TOOL_USE_NAME_CHARS = 256;
	constexpr int32 MCP_MAX_TOOL_USE_PROJECT_CHARS = 4096;
	constexpr int32 MCP_STREAMABLE_RETRY_MSEC = 1000;

	bool IsBoundedToolUseText(const FString& Text, int32 Limit)
	{
		if (Text.IsEmpty() || Text.Len() > Limit) return false;
		for (TCHAR C : Text) if (C < 0x20 || C == 0x7f) return false;
		return true;
	}

	void CancelQueuedThenActiveTools(const TArray<FNeoStackToolHandle>& Handles)
	{
		if (Handles.IsEmpty()) return;
		auto& Registry = FNeoStackToolRegistry::Get();
		for (const auto& Handle : Handles)
			if (Registry.IsHandleQueued(Handle)) Registry.CancelExecute(Handle);
		for (const auto& Handle : Handles)
			if (Registry.IsHandleInFlight(Handle)) Registry.CancelExecute(Handle);
	}

	bool TryGetHeaderValue(const FHttpServerRequest& Request, const TCHAR* HeaderName, FString& OutValue)
	{
		for (const auto& Header : Request.Headers)
		{
			if (Header.Key.Equals(HeaderName, ESearchCase::IgnoreCase) && Header.Value.Num() > 0)
			{
				OutValue = Header.Value[0];
				return true;
			}
		}

		OutValue.Empty();
		return false;
	}

	bool RequestHeaderContainsToken(const FHttpServerRequest& Request, const TCHAR* HeaderName, const TCHAR* Token)
	{
		FString HeaderValue;
		if (!TryGetHeaderValue(Request, HeaderName, HeaderValue))
		{
			return false;
		}

		return HeaderValue.Contains(Token, ESearchCase::IgnoreCase, ESearchDir::FromStart);
	}

	bool RequestAcceptsJsonResponse(const FHttpServerRequest& Request)
	{
		FString AcceptHeader;
		if (!TryGetHeaderValue(Request, TEXT("Accept"), AcceptHeader))
		{
			return true;
		}

		return AcceptHeader.Contains(TEXT("*/*"), ESearchCase::IgnoreCase)
			|| AcceptHeader.Contains(TEXT("application/*"), ESearchCase::IgnoreCase)
			|| AcceptHeader.Contains(TEXT("application/json"), ESearchCase::IgnoreCase);
	}

	bool RequestAcceptsSSE(const FHttpServerRequest& Request, bool bTreatMissingAsCompatible = true)
	{
		FString AcceptHeader;
		if (!TryGetHeaderValue(Request, TEXT("Accept"), AcceptHeader))
		{
			return bTreatMissingAsCompatible;
		}

		return AcceptHeader.Contains(TEXT("*/*"), ESearchCase::IgnoreCase)
			|| AcceptHeader.Contains(TEXT("text/*"), ESearchCase::IgnoreCase)
			|| AcceptHeader.Contains(TEXT("text/event-stream"), ESearchCase::IgnoreCase);
	}

	TUniquePtr<FHttpServerResponse> CreateJsonHttpResponse(const TSharedPtr<FJsonObject>& JsonObject, int32 StatusCode = 200)
	{
		FString ResponseStr;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ResponseStr);
		FJsonSerializer::Serialize(JsonObject.ToSharedRef(), Writer);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(ResponseStr, TEXT("application/json"));
		Response->Code = static_cast<EHttpServerResponseCodes>(StatusCode);
		return Response;
	}

	FString SerializeJsonObject(const TSharedPtr<FJsonObject>& JsonObject)
	{
		FString Json;
		TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
		FJsonSerializer::Serialize(JsonObject.ToSharedRef(), Writer);
		return Json;
	}

	FString BuildSSEEventPayload(const FString& EventId, const FString& PayloadJson, bool bIsPriming)
	{
		FString SSEBlock;
		if (!bIsPriming)
		{
			SSEBlock += TEXT("event: message\n");
		}

		SSEBlock += FString::Printf(TEXT("id: %s\n"), *EventId);
		if (bIsPriming)
		{
			SSEBlock += FString::Printf(TEXT("retry: %d\n"), MCP_STREAMABLE_RETRY_MSEC);
		}
		TArray<FString> PayloadLines;
		PayloadJson.ParseIntoArrayLines(PayloadLines, false);
		if (PayloadLines.Num() == 0)
		{
			SSEBlock += TEXT("data:\n");
		}
		else
		{
			for (const FString& PayloadLine : PayloadLines)
			{
				SSEBlock += FString::Printf(TEXT("data: %s\n"), *PayloadLine);
			}
		}
		SSEBlock += TEXT("\n");
		return SSEBlock;
	}

	TUniquePtr<FHttpServerResponse> CreateSseHttpResponse(const TSharedPtr<FJsonObject>& JsonObject, int32 StatusCode = 200)
	{
		const FString PayloadJson = SerializeJsonObject(JsonObject);
		const FString EventId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString SsePayload = BuildSSEEventPayload(EventId, PayloadJson, false);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(SsePayload, TEXT("text/event-stream"));
		Response->Code = static_cast<EHttpServerResponseCodes>(StatusCode);
		Response->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
		Response->Headers.Add(TEXT("Connection"), { TEXT("keep-alive") });
		return Response;
	}

	TUniquePtr<FHttpServerResponse> CreateStreamableHttpResponse(const TSharedPtr<FJsonObject>& JsonObject, bool bUseSseResponse, int32 StatusCode = 200)
	{
		return bUseSseResponse
			? CreateSseHttpResponse(JsonObject, StatusCode)
			: CreateJsonHttpResponse(JsonObject, StatusCode);
	}

	bool ParseJsonRequestBody(const FHttpServerRequest& Request, FString& OutBodyText, TSharedPtr<FJsonObject>& OutRequest)
	{
		OutBodyText.Empty();
		OutRequest.Reset();

		if (Request.Body.IsEmpty())
		{
			return false;
		}

		// Reject oversized payloads before allocating parser memory
		if (Request.Body.Num() > MCP_MAX_REQUEST_BODY_BYTES)
		{
			return false;
		}

		TArray<uint8> BodyBytes = Request.Body;
		while (BodyBytes.Num() > 0 && BodyBytes.Last() == 0)
		{
			BodyBytes.Pop(EAllowShrinking::No);
		}
		BodyBytes.Add(0); // Ensure null-terminated UTF-8 buffer

		OutBodyText = FString(UTF8_TO_TCHAR(reinterpret_cast<const char*>(BodyBytes.GetData())));
		OutBodyText.TrimStartAndEndInline();

		if (OutBodyText.IsEmpty())
		{
			return false;
		}

		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(OutBodyText);
		return FJsonSerializer::Deserialize(Reader, OutRequest) && OutRequest.IsValid();
	}

	TSharedPtr<FJsonObject> BuildToolResult(const FToolResult& ToolResult)
	{
		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> ContentArray;

		TSharedPtr<FJsonObject> ContentObj = MakeShared<FJsonObject>();
		ContentObj->SetStringField(TEXT("type"), TEXT("text"));
		ContentObj->SetStringField(TEXT("text"), ToolResult.Output);
		ContentArray.Add(MakeShared<FJsonValueObject>(ContentObj));

		for (const FToolResultImage& Image : ToolResult.Images)
		{
			TSharedPtr<FJsonObject> ImageObj = MakeShared<FJsonObject>();
			ImageObj->SetStringField(TEXT("type"), TEXT("image"));
			ImageObj->SetStringField(TEXT("data"), Image.Base64Data);
			ImageObj->SetStringField(TEXT("mimeType"), Image.MimeType);
			ContentArray.Add(MakeShared<FJsonValueObject>(ImageObj));
		}

		Result->SetArrayField(TEXT("content"), ContentArray);
		if (!ToolResult.bSuccess)
		{
			Result->SetBoolField(TEXT("isError"), true);
		}
		return Result;
	}
}

// Only the server owns pending HTTP response state. Registry and timeout
// callbacks hold weak references; stopping the server drops HTTP captures on GT
// even if an underlying tool cannot stop its own background operation.
struct FMCPServer::FToolResponseState
{
	FMCPServer* Server = nullptr;
	FGuid RequestId = FGuid::NewGuid();
	FMCPToolResponseTicket Ticket;
	FNeoStackToolHandle ToolHandle;
	FHttpResultCallback OnComplete;
	TSharedPtr<FJsonValue> Id;
	FString ToolName;
	double StartTime = 0;
	int32 TimeoutSeconds = 0;
	bool bUseSseResponse = false, bModern = false, bCancelWhenHandleArrives = false, bGuided = false;

	bool IsActive() const { return Server && !Server->bToolRequestsStopped; }
	void SetToolHandle(const FNeoStackToolHandle& Handle)
	{
		check(IsInGameThread());
		ToolHandle = Handle;
		// Execute may call back or pump Slate before returning its handle.
		if (bCancelWhenHandleArrives && Handle.IsValid()) FNeoStackToolRegistry::Get().CancelExecute(Handle);
	}
	void Reply(const TSharedPtr<FJsonObject>& JsonResponse)
	{
		check(IsInGameThread());
		if (!IsActive()) return;
		Server->ToolResponses.Remove(RequestId);
		Server->ToolUseRequests.Remove(RequestId);
		Server = nullptr;
		auto Callback = MoveTemp(OnComplete);
		if (Callback) Callback(CreateStreamableHttpResponse(JsonResponse, bUseSseResponse));
	}
	void Complete(const FToolResult& ToolResult)
	{
		check(IsInGameThread());
		if (!IsActive() || !Ticket.TryComplete()) return;
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [ASYNC-DONE] Tool '%s' completed in %.2fs (success: %s)"),
			*ToolName, FPlatformTime::Seconds() - StartTime, ToolResult.bSuccess ? TEXT("true") : TEXT("false"));
		TSharedPtr<const NeoStackGuidedCheck::FProof> Proof;
		if (bGuided)
		{
			const auto Service = Server->GuidedChecks;
			Proof = Service ? Service->Complete(RequestId, ToolResult) : nullptr;
			if (!IsActive()) return;
			if (!Proof)
			{
				auto Failed = BuildToolResult(FToolResult::Fail(TEXT("The check did not produce current verification. Copy a new check from NeoStack to retry.")));
				Reply(Server->CreateResponse(Id, Failed)); return;
			}
		}
		if (ToolResult.Images.Num() > 0)
		{
			FMCPToolResult MCPResult;
			MCPResult.bSuccess = ToolResult.bSuccess; MCPResult.Content = ToolResult.Output;
			MCPResult.ErrorMessage = ToolResult.bSuccess ? FString() : ToolResult.Output;
			for (const FToolResultImage& Img : ToolResult.Images)
			{
				FMCPToolResultImage MCPImage;
				MCPImage.Base64Data = Img.Base64Data; MCPImage.MimeType = Img.MimeType;
				MCPImage.Width = Img.Width; MCPImage.Height = Img.Height; MCPResult.Images.Add(MoveTemp(MCPImage));
			}
			Server->OnToolExecuted.Broadcast(ToolName, ToolResult.bSuccess, MCPResult);
			// A listener may stop the server. Stop owns the pending record until
			// Reply, so it can retire the response even after TryComplete wins.
			if (!IsActive()) return;
		}
		if (ToolResult.bSuccess)
		{
			Server->PublishSuccessfulToolUse(RequestId, Proof);
			if (!IsActive()) return; // an observer may stop its server
		}
		auto Result = Proof && ToolResult.GuidedEvidence
			? NeoStackGuidedCheck::BuildToolResponse(*ToolResult.GuidedEvidence, *Proof) : BuildToolResult(ToolResult);
		if (bModern) UE::NeoStack::MCP::AddModernResultFields(Result, Server->ServerInfo.Name, Server->ServerInfo.Version);
		auto JsonResponse = MakeShared<FJsonObject>();
		JsonResponse->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		JsonResponse->SetField(TEXT("id"), Id.IsValid() ? Id : MakeShared<FJsonValueNull>());
		JsonResponse->SetObjectField(TEXT("result"), Result);
		Reply(JsonResponse);
	}
	void Timeout()
	{
		check(IsInGameThread());
		if (!IsActive()) return;
		bCancelWhenHandleArrives = true;
		if (bGuided && Server->GuidedChecks) Server->GuidedChecks->Fail(RequestId, TEXT("The check timed out. Copy a new check to retry."));
		if (!IsActive()) return;
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [TIMEOUT] Tool '%s' timed out after %d seconds"), *ToolName, TimeoutSeconds);
		if (ToolHandle.IsValid()) FNeoStackToolRegistry::Get().CancelExecute(ToolHandle);
		if (!IsActive()) return; // cancellation may stop the server reentrantly
		auto Result = MakeShared<FJsonObject>();
		auto Content = MakeShared<FJsonObject>();
		Content->SetStringField(TEXT("type"), TEXT("text"));
		Content->SetStringField(TEXT("text"), FString::Printf(
			TEXT("Tool '%s' timed out after %d seconds. The operation may still be running in the background. "
				"Adjust the timeout in Agent Chat > Settings > Agents > Execution settings."), *ToolName, TimeoutSeconds));
		Result->SetArrayField(TEXT("content"), {MakeShared<FJsonValueObject>(Content)});
		Result->SetBoolField(TEXT("isError"), true);
		if (bModern) UE::NeoStack::MCP::AddModernResultFields(Result, Server->ServerInfo.Name, Server->ServerInfo.Version);
		auto JsonResponse = MakeShared<FJsonObject>();
		JsonResponse->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		JsonResponse->SetField(TEXT("id"), Id.IsValid() ? Id : MakeShared<FJsonValueNull>());
		JsonResponse->SetObjectField(TEXT("result"), Result);
		Reply(JsonResponse);
	}
};

struct FMCPServer::FTaskStore
{
	struct FTask
	{
		FMCPServer* Server = nullptr;
		bool bStopped = false;
		FString TaskId;
		FGuid UseRequestId;
		FString Status = TEXT("working");
		FString StatusMessage;
		FDateTime CreatedAt;
		FDateTime LastUpdatedAt;
		int64 TtlMs = MCP_TASK_TTL_MSEC;
		int32 PollIntervalMs = MCP_TASK_POLL_INTERVAL_MSEC;
		FNeoStackToolHandle ToolHandle;
		TSharedPtr<FJsonObject> Result;
	};

	FCriticalSection Lock;
	TMap<FString, TSharedPtr<FTask>> Tasks;
};

FMCPServer& FMCPServer::Get()
{
	static FMCPServer Instance;
	return Instance;
}

FMCPServer::FMCPServer()
	: ToolTimeouts(MakeUnique<FMCPToolTimeoutScheduler>())
	, TaskStore(MakeUnique<FTaskStore>())
{
	ServerInfo.Name = TEXT("unreal-editor");
	ServerInfo.Version = TEXT("1.0.0-r4254");
}

TSharedPtr<NeoStackGuidedCheck::FService> FMCPServer::GetGuidedChecks()
{
	check(IsInGameThread());
	if (!bIsRunning || bToolRequestsStopped) return nullptr;
	if (GuidedChecks && GuidedAuthorityGeneration == ToolUseGeneration) return GuidedChecks;
	const auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI"));
	const auto Identity = Module ? BuildConnectionStatusResult(Module->GetProjectDiscoveryInstanceId(),
		FPaths::ProjectDir(), FNeoStackAIModule::GetCurrentPluginVersion()) : nullptr;
	FGuid Editor;
	if (!Identity || !FGuid::ParseExact(Identity->GetStringField(TEXT("instanceId")), EGuidFormats::DigitsWithHyphens, Editor)) return nullptr;
	if (!GuidedChecks) GuidedChecks = MakeShared<NeoStackGuidedCheck::FService>();
	GuidedChecks->Start(ToolUseGeneration, Editor, Identity->GetStringField(TEXT("projectPath")), Identity->GetStringField(TEXT("pluginVersion")),
		[this](const NeoStackGuidedCheck::FConnection& Connection) { return IsGuidedSessionCurrent(Connection); });
	GuidedAuthorityGeneration = ToolUseGeneration;
	return GuidedChecks;
}
bool FMCPServer::IsGuidedSessionCurrent(const NeoStackGuidedCheck::FConnection& Connection) const
{
	check(IsInGameThread());
	if (bToolRequestsStopped) return false;
	FScopeLock Lock(&StreamableSessionLock);
	const auto* Context = StreamableToolUseContexts.Find(Connection.SessionId);
	return StreamableSessions.Contains(Connection.SessionId) && Context && Context->bBridgeContextReported && Context->bGuidedCheckNegotiated
		&& Context->SessionId.Equals(Connection.SessionId, ESearchCase::CaseSensitive)
		&& Context->BridgeConnectionNonce == Connection.ConnectionNonce && Context->ReportedFamily == Connection.Family
		&& Context->ReportedClientName.Equals(Connection.ClientName, ESearchCase::CaseSensitive)
		&& Context->ReportedClientVersion.Equals(Connection.ClientVersion, ESearchCase::CaseSensitive);
}

FMCPServer::~FMCPServer()
{
	Stop();
}

bool FMCPServer::Start(int32 Port)
{
	if (bIsRunning)
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: Already running on port %d"), ServerPort);
		return true;
	}

	// Get the HTTP server module
	FHttpServerModule& HttpServerModule = FHttpServerModule::Get();

	// Enable listeners BEFORE calling GetHttpRouter so that bFailOnBindFailure actually works.
	// The engine only attempts socket binding inside GetHttpRouter when bHttpListenersEnabled is true.
	// Without this, GetHttpRouter always returns a valid router regardless of port availability.
	HttpServerModule.StartAllListeners();

	// Try the requested port first, then scan up to 10 alternatives if it's in use
	// (common on Mac when a previous editor crashed and the port is in TIME_WAIT state,
	// or when running multiple editor instances)
	constexpr int32 MaxPortAttempts = 10;
	HttpRouter = nullptr;

	for (int32 Attempt = 0; Attempt < MaxPortAttempts; ++Attempt)
	{
		int32 TryPort = Port + Attempt;
		HttpRouter = HttpServerModule.GetHttpRouter(TryPort, /*bFailOnBindFailure=*/ true);
		if (HttpRouter.IsValid())
		{
			if (Attempt > 0)
			{
				UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: Port %d was unavailable, using port %d instead"), Port, TryPort);
			}
			ServerPort = TryPort;
			break;
		}
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: Port %d is unavailable, trying next..."), TryPort);
	}

	if (!HttpRouter.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("MCPServer: Failed to bind any port in range %d-%d. All ports may be in use."), Port, Port + MaxPortAttempts - 1);
		return false;
	}

	// Bind the SSE endpoint (GET /sse) for establishing SSE connections
	SSERouteHandle = HttpRouter->BindRoute(
		FHttpPath(TEXT("/sse")),
		EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateRaw(this, &FMCPServer::HandleSSERequest)
	);

	if (!SSERouteHandle.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("MCPServer: Failed to bind /sse route"));
		return false;
	}

	// Bind the message endpoint (POST /message) for receiving JSON-RPC messages
	MessageRouteHandle = HttpRouter->BindRoute(
		FHttpPath(TEXT("/message")),
		EHttpServerRequestVerbs::VERB_POST,
		FHttpRequestHandler::CreateRaw(this, &FMCPServer::HandleMessageRequest)
	);

	if (!MessageRouteHandle.IsValid())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("MCPServer: Failed to bind /message route"));
		HttpRouter->UnbindRoute(SSERouteHandle);
		return false;
	}

	// Streamable HTTP transport (MCP spec 2025-03-26) - POST /mcp
	// This is the primary endpoint for modern MCP clients like Gemini CLI
	LegacyRouteHandle = HttpRouter->BindRoute(
		FHttpPath(TEXT("/mcp")),
		EHttpServerRequestVerbs::VERB_POST,
		FHttpRequestHandler::CreateRaw(this, &FMCPServer::HandleStreamableHTTPRequest)
	);

	// Streamable HTTP GET endpoint - for server-to-client notifications (optional)
	StreamableHTTPGetHandle = HttpRouter->BindRoute(
		FHttpPath(TEXT("/mcp")),
		EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateRaw(this, &FMCPServer::HandleStreamableHTTPGet)
	);

	// CORS preflight handler for browser-based clients
	OptionsRouteHandle = HttpRouter->BindRoute(
		FHttpPath(TEXT("/mcp")),
		EHttpServerRequestVerbs::VERB_OPTIONS,
		FHttpRequestHandler::CreateRaw(this, &FMCPServer::HandleOptionsRequest)
	);

	// Streamable HTTP session deletion endpoint
	DeleteRouteHandle = HttpRouter->BindRoute(
		FHttpPath(TEXT("/mcp")),
		EHttpServerRequestVerbs::VERB_DELETE,
		FHttpRequestHandler::CreateRaw(this, &FMCPServer::HandleStreamableHTTPDelete)
	);

	// Start listening
	HttpServerModule.StartAllListeners();

	// Per-editor-session bearer token. Delivered to trusted local peers only
	// (our ACP child agents' MCP configs, and the desktop app over the
	// authenticated IDE bridge). Regenerated every Start() — restarting the
	// editor invalidates anything a previous session handed out.
	AuthToken = FGuid::NewGuid().ToString(EGuidFormats::Digits)
		+ FGuid::NewGuid().ToString(EGuidFormats::Digits);

	// The engine's HTTP server binds loopback by default ("localhost" code
	// default in HttpServerConfig.h). If a project ini overrides it to a
	// non-loopback address, the bearer token becomes the only network guard —
	// call that out loudly, and stop trusting tokenless local requests.
	{
		bBoundLoopback = true;
		FString BindAddress;
		if (GConfig->GetString(TEXT("HTTPServer.Listeners"), TEXT("DefaultBindAddress"), BindAddress, GEngineIni)
			&& !BindAddress.Equals(TEXT("localhost"), ESearchCase::IgnoreCase)
			&& BindAddress != TEXT("127.0.0.1"))
		{
			bBoundLoopback = false;
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("MCPServer: [HTTPServer.Listeners] DefaultBindAddress=%s is not loopback — the MCP server is reachable from the network. Bearer auth is enforced on every request."),
				*BindAddress);
		}
	}

	bIsRunning = true;
	bToolRequestsStopped = false;
	ToolUseGeneration = FGuid::NewGuid(); ToolUseSequence = 0;

	// Register default tools
	RegisterDefaultTools();

	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: Started on port %d"), ServerPort);
	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer:   Modern stateless HTTP (2026-07-28): POST /mcp"));
	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer:   Session HTTP (2025-03-26 through 2025-11-25): POST/GET/DELETE /mcp"));
	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer:   Legacy HTTP+SSE (2024-11-05): GET /sse, POST /message"));

	return true;
}

void FMCPServer::Stop()
{
	check(IsInGameThread());
	bToolRequestsStopped = true;
	if (GuidedChecks) GuidedChecks->Shutdown();
	GuidedAuthorityGeneration.Invalidate();
	ToolUseRequests.Empty();
	{ FScopeLock Lock(&StreamableSessionLock); StreamableToolUseContexts.Empty(); }
	// Invalidate every response gate before cancellation can synchronously
	// complete a tool or reenter Stop. No registry callback owns an HTTP capture.
	ToolTimeouts->Shutdown();
	auto Abandoned = MoveTemp(ToolResponses);
	ToolResponses.Reset();
	TArray<FNeoStackToolHandle> Handles;
	for (auto& Pair : Abandoned)
	{
		Handles.Add(Pair.Value->ToolHandle);
		Pair.Value->Server = nullptr;
		Pair.Value->bCancelWhenHandleArrives = true;
		Pair.Value->OnComplete = FHttpResultCallback();
	}
	{
		FScopeLock Lock(&TaskStore->Lock);
		for (auto& Pair : TaskStore->Tasks)
		{
			Handles.Add(Pair.Value->ToolHandle);
			Pair.Value->bStopped = true; Pair.Value->Server = nullptr;
		}
		TaskStore->Tasks.Empty();
	}
	// Cancel this server's queued work first. Cancelling an active tool releases
	// the registry queue; stopped MCP requests must not start in that handoff.
	CancelQueuedThenActiveTools(Handles);
	if (!bIsRunning)
	{
		return;
	}

	if (HttpRouter.IsValid())
	{
		if (SSERouteHandle.IsValid())
		{
			HttpRouter->UnbindRoute(SSERouteHandle);
		}
		if (MessageRouteHandle.IsValid())
		{
			HttpRouter->UnbindRoute(MessageRouteHandle);
		}
		if (LegacyRouteHandle.IsValid())
		{
			HttpRouter->UnbindRoute(LegacyRouteHandle);
		}
		if (StreamableHTTPGetHandle.IsValid())
		{
			HttpRouter->UnbindRoute(StreamableHTTPGetHandle);
		}
		if (OptionsRouteHandle.IsValid())
		{
			HttpRouter->UnbindRoute(OptionsRouteHandle);
		}
		if (DeleteRouteHandle.IsValid())
		{
			HttpRouter->UnbindRoute(DeleteRouteHandle);
		}
	}

	HttpRouter.Reset();
	RegisteredTools.Empty();
	ActiveSessions.Empty();
	{
		FScopeLock Lock(&StreamableSessionLock);
		StreamableSessions.Empty();
		StreamableSessionProtocols.Empty();
		StreamableSessionEvents.Empty();
		StreamableEventCounter = 0;
	}
	{
		FScopeLock Lock(&TaskStore->Lock);
		TaskStore->Tasks.Empty();
	}

	bIsRunning = false;
	bClientDiscoveredTools = false;

	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: Stopped"));
}

void FMCPServer::RegisterTool(const FMCPToolDefinition& Tool)
{
	if (Tool.Name.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: Cannot register tool with empty name"));
		return;
	}

	RegisteredTools.Add(Tool.Name, Tool);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Registered tool: %s"), *Tool.Name);

	if (bIsRunning)
	{
		TSharedPtr<FJsonObject> Notification = MakeShared<FJsonObject>();
		Notification->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		Notification->SetStringField(TEXT("method"), TEXT("notifications/tools/list_changed"));
		QueueStreamableNotificationForAllSessions(Notification);
	}
}

void FMCPServer::UnregisterTool(const FString& ToolName)
{
	if (RegisteredTools.Remove(ToolName) > 0)
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Unregistered tool: %s"), *ToolName);

		if (bIsRunning)
		{
			TSharedPtr<FJsonObject> Notification = MakeShared<FJsonObject>();
			Notification->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
			Notification->SetStringField(TEXT("method"), TEXT("notifications/tools/list_changed"));
			QueueStreamableNotificationForAllSessions(Notification);
		}
	}
}

FString FMCPServer::GenerateSessionId()
{
	return FGuid::NewGuid().ToString(EGuidFormats::Digits);
}

FString FMCPServer::GetProtocolVersionFromHeader(const FHttpServerRequest& Request)
{
	for (const auto& Header : Request.Headers)
	{
		if (Header.Key.Equals(TEXT("MCP-Protocol-Version"), ESearchCase::IgnoreCase)
			|| Header.Key.Equals(TEXT("Mcp-Protocol-Version"), ESearchCase::IgnoreCase))
		{
			if (Header.Value.Num() > 0)
			{
				return Header.Value[0];
			}
		}
	}

	return FString();
}

bool FMCPServer::IsSupportedProtocolVersion(const FString& Version) const
{
	return UE::NeoStack::MCP::IsLegacyProtocolVersion(Version)
		|| Version == UE::NeoStack::MCP::ModernProtocolVersion;
}

FString FMCPServer::ResolveProtocolVersion(const FString& RequestedVersion) const
{
	if (RequestedVersion.IsEmpty())
	{
		return MCP_DEFAULT_PROTOCOL_VERSION;
	}

	// initialize belongs to the legacy, session-oriented era. Modern clients use
	// server/discover and must never be silently routed through this negotiation.
	if (!UE::NeoStack::MCP::IsLegacyProtocolVersion(RequestedVersion))
	{
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("MCPServer: Unsupported protocol version '%s', falling back to %s"),
			*RequestedVersion,
			MCP_DEFAULT_PROTOCOL_VERSION);
		return MCP_DEFAULT_PROTOCOL_VERSION;
	}

	return RequestedVersion;
}

void FMCPServer::PruneExpiredStreamableSessions()
{
	const double Now = FPlatformTime::Seconds();
	TArray<FString> ExpiredSessionIds;

	{
		FScopeLock Lock(&StreamableSessionLock);

		for (const TPair<FString, double>& Pair : StreamableSessions)
		{
			if ((Now - Pair.Value) > MCP_STREAMABLE_SESSION_TTL_SECONDS)
			{
				ExpiredSessionIds.Add(Pair.Key);
			}
		}

		for (const FString& SessionId : ExpiredSessionIds)
		{
			StreamableSessions.Remove(SessionId);
			StreamableSessionProtocols.Remove(SessionId);
			StreamableToolUseContexts.Remove(SessionId);
			StreamableSessionEvents.Remove(SessionId);
		}
	}

	if (ExpiredSessionIds.Num() > 0)
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Pruned %d expired streamable sessions"), ExpiredSessionIds.Num());
	}
}

FString FMCPServer::GenerateStreamableEventId()
{
	return FString::Printf(TEXT("evt-%lld"), ++StreamableEventCounter);
}

FString FMCPServer::QueueStreamableEventLocked(const FString& SessionId, const FString& PayloadJson)
{
	TArray<FQueuedStreamableEvent>& Events = StreamableSessionEvents.FindOrAdd(SessionId);
	FQueuedStreamableEvent& Event = Events.AddDefaulted_GetRef();
	Event.EventId = GenerateStreamableEventId();
	Event.PayloadJson = PayloadJson;
	Event.CreatedAt = FPlatformTime::Seconds();
	Event.bIsPriming = false;

	if (Events.Num() > MCP_MAX_STREAMABLE_EVENTS_PER_SESSION)
	{
		const int32 OverflowCount = Events.Num() - MCP_MAX_STREAMABLE_EVENTS_PER_SESSION;
		Events.RemoveAt(0, OverflowCount, EAllowShrinking::No);
	}

	return Event.EventId;
}

void FMCPServer::QueueStreamableNotificationForAllSessions(const TSharedPtr<FJsonObject>& Notification)
{
	if (!Notification.IsValid())
	{
		return;
	}

	const FString PayloadJson = SerializeJsonObject(Notification);

	FScopeLock Lock(&StreamableSessionLock);
	if (StreamableSessions.IsEmpty())
	{
		return;
	}

	for (const TPair<FString, double>& SessionPair : StreamableSessions)
	{
		QueueStreamableEventLocked(SessionPair.Key, PayloadJson);
	}
}

void FMCPServer::RegisterDefaultTools()
{
	// Bridge NeoStack tools to MCP
	FNeoStackToolRegistry& ToolRegistry = FNeoStackToolRegistry::Get();
	TArray<FString> ToolNames = ToolRegistry.GetToolNames();

	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: Registering %d NeoStack tools"), ToolNames.Num());

	for (const FString& Name : ToolNames)
	{
		FNeoStackToolBase* Tool = ToolRegistry.GetTool(Name);
		if (!Tool)
		{
			continue;
		}

		FMCPToolDefinition MCPTool;
		MCPTool.Name = Tool->GetName();
		MCPTool.Description = Tool->GetDescription();
		MCPTool.bIsReadOnly = Tool->IsReadOnly();
		MCPTool.bRequiresConfirmation = Tool->RequiresConfirmation();

		TSharedPtr<FJsonObject> ToolSchema = Tool->GetInputSchema();
		if (!ToolSchema.IsValid())
		{
			ToolSchema = MakeShared<FJsonObject>();
			ToolSchema->SetStringField(TEXT("type"), TEXT("object"));
			ToolSchema->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
		}
		MCPTool.InputSchema = ToolSchema;

		RegisterTool(MCPTool);
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Bridged NeoStack tool: %s"), *Name);
	}
}

bool FMCPServer::HandleSSERequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	if (RejectIfUnauthorized(Request, OnComplete)) return true;

	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: SSE connection request received"));

	// Generate a session ID for this connection
	FString SessionId = GenerateSessionId();
	ActiveSessions.Add(SessionId);

	// Build the SSE response with the endpoint event
	// Format: "event: endpoint\ndata: <endpoint-url>\n\n"
	FString EndpointUrl = FString::Printf(TEXT("/message?sessionId=%s"), *SessionId);
	FString SSEResponse = FString::Printf(TEXT("event: endpoint\ndata: %s\n\n"), *EndpointUrl);

	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: Created SSE session %s, endpoint: %s"), *SessionId, *EndpointUrl);

	// Create SSE response with proper content type
	TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
	Response->Code = EHttpServerResponseCodes::Ok;
	Response->Headers.Add(TEXT("Content-Type"), { TEXT("text/event-stream") });
	Response->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
	Response->Headers.Add(TEXT("Connection"), { TEXT("keep-alive") });
	AddCommonHeaders(*Response, SessionId);

	// Convert response body to UTF8
	FTCHARToUTF8 Converter(*SSEResponse);
	Response->Body.Append((const uint8*)Converter.Get(), Converter.Length());

	OnComplete(MoveTemp(Response));
	return true;
}

bool FMCPServer::HandleMessageRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	if (RejectIfUnauthorized(Request, OnComplete)) return true;

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-1] HandleMessageRequest entered, body size: %d bytes"), Request.Body.Num());

	// Extract session ID from query string (optional validation)
	FString SessionId;
	for (const auto& QueryParam : Request.QueryParams)
	{
		if (QueryParam.Key == TEXT("sessionId"))
		{
			SessionId = QueryParam.Value;
			break;
		}
	}

	if (!SessionId.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-2] Session ID: %s"), *SessionId);
	}

	FString RequestBody;
	TSharedPtr<FJsonObject> JsonRequest;
	const bool bParsed = ParseJsonRequestBody(Request, RequestBody, JsonRequest);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-2] Body: %d bytes -> %d chars"), Request.Body.Num(), RequestBody.Len());
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-3] Request body (%d chars): %s"), RequestBody.Len(), *RequestBody);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-4] Parse result: %s"), bParsed ? TEXT("valid") : TEXT("invalid"));

	if (!bParsed || !JsonRequest.IsValid())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [MSG-7] JSON parse FAILED"));
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [MSG-7a] Body size: %d bytes, String length: %d chars"), Request.Body.Num(), RequestBody.Len());
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [MSG-7b] First 500 chars: %.500s"), *RequestBody);
		if (RequestBody.Len() > 500)
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [MSG-7c] Last 200 chars: %s"), *RequestBody.Right(200));
		}

		// Log raw bytes to detect encoding/corruption issues
		if (Request.Body.Num() > 0)
		{
			FString FirstBytes, LastBytes;
			int32 BytesToLog = FMath::Min(50, Request.Body.Num());
			for (int32 i = 0; i < BytesToLog; i++)
			{
				FirstBytes += FString::Printf(TEXT("%02X "), Request.Body[i]);
			}
			UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [MSG-7d] First %d raw bytes (hex): %s"), BytesToLog, *FirstBytes);

			int32 StartIdx = FMath::Max(0, Request.Body.Num() - 30);
			for (int32 i = StartIdx; i < Request.Body.Num(); i++)
			{
				LastBytes += FString::Printf(TEXT("%02X "), Request.Body[i]);
			}
			UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [MSG-7e] Last %d raw bytes (hex): %s"), Request.Body.Num() - StartIdx, *LastBytes);
		}

		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32700, TEXT("Parse error"));
		FString ResponseStr;
		TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ResponseStr);
		FJsonSerializer::Serialize(ErrorResponse.ToSharedRef(), Writer);

		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(ResponseStr, TEXT("application/json"));
		AddCommonHeaders(*Response, SessionId);
		OnComplete(MoveTemp(Response));
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-8] Error response sent"));
		return true;
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-7] JSON parsed, extracting method..."));

	// Check for tools/call - use async handler with timeout
	FString Method;
	JsonRequest->TryGetStringField(TEXT("method"), Method);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-8] Method: '%s'"), *Method);

	if (Method == TEXT("tools/call"))
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-9] Routing to HandleToolsCallAsync"));
		TSharedPtr<FJsonValue> Id = JsonRequest->TryGetField(TEXT("id"));
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-10] Id field present: %s"), Id.IsValid() ? TEXT("yes") : TEXT("no"));

		TSharedPtr<FJsonObject> Params;
		if (JsonRequest->HasField(TEXT("params")))
		{
			Params = JsonRequest->GetObjectField(TEXT("params"));
			UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-11] Params extracted"));
		}
		else
		{
			Params = MakeShared<FJsonObject>();
			UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-11] No params"));
		}

		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-12] Calling HandleToolsCallAsync..."));
		auto WrappedOnComplete = [this, OnComplete, SessionId](TUniquePtr<FHttpServerResponse> Response)
		{
			AddCommonHeaders(*Response, SessionId);
			OnComplete(MoveTemp(Response));
		};
		FMCPToolUseContext UseContext; UseContext.Transport = EMCPToolUseTransport::LegacySSE;
		bool bResult = HandleToolsCallAsync(Id, Params, WrappedOnComplete, false, false, MoveTemp(UseContext));
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-13] HandleToolsCallAsync returned: %s"), bResult ? TEXT("true") : TEXT("false"));
		return bResult;
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-9] Routing to ProcessJsonRpcRequest"));

	// Process other JSON-RPC requests synchronously
	TSharedPtr<FJsonObject> JsonResponse = ProcessJsonRpcRequest(JsonRequest);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-10] ProcessJsonRpcRequest returned, valid: %s"), JsonResponse.IsValid() ? TEXT("true") : TEXT("false"));

	// For notifications (nullptr response), send empty 202 Accepted
	if (!JsonResponse.IsValid())
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-11] Notification, sending 202"));
		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FString(), TEXT("application/json"));
		Response->Code = EHttpServerResponseCodes::Accepted;
		AddCommonHeaders(*Response);
		OnComplete(MoveTemp(Response));
		return true;
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-11] Serializing response..."));

	// Serialize response
	FString ResponseStr;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ResponseStr);
	FJsonSerializer::Serialize(JsonResponse.ToSharedRef(), Writer);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-12] Sending response: %s"), *ResponseStr);

	TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(ResponseStr, TEXT("application/json"));
	AddCommonHeaders(*Response);
	OnComplete(MoveTemp(Response));

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [MSG-13] HandleMessageRequest complete"));
	return true;
}

bool FMCPServer::HandleRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	// Legacy handler - redirect to Streamable HTTP handler which handles both protocols
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Legacy HandleRequest redirecting to StreamableHTTP handler"));
	return HandleStreamableHTTPRequest(Request, OnComplete);
}

TSharedPtr<FJsonObject> FMCPServer::ProcessJsonRpcRequest(const TSharedPtr<FJsonObject>& Request)
{
	// Validate JSON-RPC structure
	FString JsonRpcVersion;
	if (!Request->TryGetStringField(TEXT("jsonrpc"), JsonRpcVersion) || JsonRpcVersion != TEXT("2.0"))
	{
		return CreateErrorResponse(nullptr, -32600, TEXT("Invalid Request: missing or invalid jsonrpc version"));
	}

	// Check if this is a notification (no id field) - notifications don't get responses
	bool bIsNotification = !Request->HasField(TEXT("id"));
	TSharedPtr<FJsonValue> Id = Request->TryGetField(TEXT("id"));

	FString Method;
	if (!Request->TryGetStringField(TEXT("method"), Method))
	{
		return CreateErrorResponse(Id, -32600, TEXT("Invalid Request: missing method"));
	}

	TSharedPtr<FJsonObject> Params;
	if (Request->HasField(TEXT("params")))
	{
		Params = Request->GetObjectField(TEXT("params"));
	}
	else
	{
		Params = MakeShared<FJsonObject>();
	}

	// Dispatch to handler
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Processing method: %s"), *Method);

	if (Method == TEXT("initialize"))
	{
		return HandleInitialize(Id, Params);
	}
	else if (Method == TEXT("tools/list"))
	{
		return HandleToolsList(Id, Params);
	}
	else if (Method == TEXT("ping"))
	{
		return CreateResponse(Id, MakeShared<FJsonObject>());
	}
	else if (Method == TEXT("neostack/status"))
	{
		return bIsNotification ? nullptr : HandleConnectionStatus(Id);
	}
	// ACP methods that Claude Code may send to MCP servers - handle as no-ops
	else if (Method == TEXT("setSessionMode"))
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: setSessionMode called (no-op) - modeId: %s"),
			Params.IsValid() ? *Params->GetStringField(TEXT("modeId")) : TEXT("unknown"));
		return CreateResponse(Id, MakeShared<FJsonObject>());
	}
	else if (Method == TEXT("unstable/setSessionModel"))
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: unstable/setSessionModel called (no-op) - modelId: %s"),
			Params.IsValid() ? *Params->GetStringField(TEXT("modelId")) : TEXT("unknown"));
		return CreateResponse(Id, MakeShared<FJsonObject>());
	}
	else if (Method == TEXT("notifications/initialized") || Method.StartsWith(TEXT("notifications/")))
	{
		// Client notification - no response should be sent for notifications
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Received notification: %s"), *Method);
		return nullptr;  // nullptr indicates no response needed
	}
	else
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: Unknown method: %s"), *Method);
		return CreateErrorResponse(Id, -32601, FString::Printf(TEXT("Method not found: %s"), *Method));
	}
}

TSharedPtr<FJsonObject> FMCPServer::HandleInitialize(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	// Protocol version - match what the client sends or use latest
	FString ClientProtocolVersion;
	if (Params.IsValid() && Params->TryGetStringField(TEXT("protocolVersion"), ClientProtocolVersion))
	{
		const FString NegotiatedProtocolVersion = ResolveProtocolVersion(ClientProtocolVersion);
		Result->SetStringField(TEXT("protocolVersion"), NegotiatedProtocolVersion);
		UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: Initialize - negotiated protocol version: %s"), *NegotiatedProtocolVersion);
	}
	else
	{
		Result->SetStringField(TEXT("protocolVersion"), MCP_DEFAULT_PROTOCOL_VERSION);
		UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: Initialize - using default protocol version: %s"), MCP_DEFAULT_PROTOCOL_VERSION);
	}

	// Server info
	TSharedPtr<FJsonObject> ServerInfoObj = MakeShared<FJsonObject>();
	ServerInfoObj->SetStringField(TEXT("name"), ServerInfo.Name);
	ServerInfoObj->SetStringField(TEXT("version"), ServerInfo.Version);
	ServerInfoObj->SetNumberField(TEXT("_rev"), 4254); // Build revision
	Result->SetObjectField(TEXT("serverInfo"), ServerInfoObj);

	// Capabilities
	TSharedPtr<FJsonObject> CapabilitiesObj = MakeShared<FJsonObject>();
	if (Capabilities.bSupportsTools)
	{
		TSharedPtr<FJsonObject> ToolsObj = MakeShared<FJsonObject>();
		CapabilitiesObj->SetObjectField(TEXT("tools"), ToolsObj);
	}
	if (GetGuidedChecks() && UE::NeoStack::IsOwnedGuidedCheckTool(FNeoStackToolRegistry::Get().GetTool(UE::NeoStack::GuidedCheckToolName)))
	{
		auto Experimental = MakeShared<FJsonObject>(), Context = MakeShared<FJsonObject>(), Guided = MakeShared<FJsonObject>();
		Context->SetNumberField(TEXT("schemaVersion"), 1); Guided->SetNumberField(TEXT("schemaVersion"), 1);
		Guided->SetStringField(TEXT("serverGeneration"), ToolUseGeneration.ToString(EGuidFormats::DigitsWithHyphens));
		Experimental->SetObjectField(TEXT("com.neostack/client-context"), Context);
		Experimental->SetObjectField(TEXT("com.neostack/guided-check"), Guided);
		CapabilitiesObj->SetObjectField(TEXT("experimental"), Experimental);
	}
	Result->SetObjectField(TEXT("capabilities"), CapabilitiesObj);

	return CreateResponse(Id, Result);
}

TSharedPtr<FJsonObject> FMCPServer::HandleToolsList(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	// Refresh the Lua tool description so it includes bindings from extension modules
	// that loaded after the MCP server started (e.g. NSAI_Python deferred loading)
	FNeoStackToolRegistry& ToolRegistry = FNeoStackToolRegistry::Get();
	for (auto& Pair : RegisteredTools)
	{
		if (FNeoStackToolBase* Tool = ToolRegistry.GetTool(Pair.Key))
		{
			Pair.Value.Description = Tool->GetDescription();
		}
	}

	TArray<TSharedPtr<FJsonValue>> ToolsArray;
	TArray<FString> ToolNames;
	RegisteredTools.GetKeys(ToolNames);
	ToolNames.Sort();
	for (const FString& ToolName : ToolNames)
	{
		TSharedPtr<FJsonObject> ToolObj = CreateToolSchema(RegisteredTools.FindChecked(ToolName));
		ToolsArray.Add(MakeShared<FJsonValueObject>(ToolObj));
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: - Tool: %s"), *ToolName);
	}

	UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: tools/list returning %d tools"), ToolsArray.Num());
	Result->SetArrayField(TEXT("tools"), ToolsArray);

	// Notify listeners that an MCP client has discovered tools (e.g., chat UI unblocks input)
	bClientDiscoveredTools = true;
	AsyncTask(ENamedThreads::GameThread, [this]()
	{
		OnClientToolsDiscovered.Broadcast();
	});

	return CreateResponse(Id, Result);
}

TSharedPtr<FJsonObject> FMCPServer::HandleServerDiscover(TSharedPtr<FJsonValue> Id)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();

	TArray<TSharedPtr<FJsonValue>> SupportedVersions;
	SupportedVersions.Add(MakeShared<FJsonValueString>(UE::NeoStack::MCP::ModernProtocolVersion));
	Result->SetArrayField(TEXT("supportedVersions"), SupportedVersions);

	TSharedPtr<FJsonObject> CapabilitiesObj = MakeShared<FJsonObject>();
	if (Capabilities.bSupportsTools)
	{
		// listChanged is deliberately absent: modern change events require
		// subscriptions/listen, which this buffered HTTP transport cannot stream.
		CapabilitiesObj->SetObjectField(TEXT("tools"), MakeShared<FJsonObject>());
	}

	TSharedPtr<FJsonObject> Extensions = MakeShared<FJsonObject>();
	Extensions->SetObjectField(UE::NeoStack::MCP::TasksExtensionId, MakeShared<FJsonObject>());
	CapabilitiesObj->SetObjectField(TEXT("extensions"), Extensions);
	Result->SetObjectField(TEXT("capabilities"), CapabilitiesObj);

	UE::NeoStack::MCP::AddModernResultFields(Result, ServerInfo.Name, ServerInfo.Version, true, 0);
	return CreateResponse(Id, Result);
}

TSharedPtr<FJsonObject> FMCPServer::HandleModernToolsList(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params)
{
	TSharedPtr<FJsonObject> Response = HandleToolsList(Id, Params);
	if (Response.IsValid() && Response->HasTypedField<EJson::Object>(TEXT("result")))
	{
		UE::NeoStack::MCP::AddModernResultFields(
			Response->GetObjectField(TEXT("result")),
			ServerInfo.Name,
			ServerInfo.Version,
			true,
			0);
	}
	return Response;
}

bool FMCPServer::HandleToolsCallAsync(
	TSharedPtr<FJsonValue> Id,
	TSharedPtr<FJsonObject> Params,
	const FHttpResultCallback& OnComplete,
	bool bUseSseResponse,
	bool bModern,
	FMCPToolUseContext UseContext)
{
	check(IsInGameThread());
	if (bToolRequestsStopped)
	{
		OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32000, TEXT("The MCP server is stopping. Reconnect before retrying.")), bUseSseResponse));
		return true;
	}
	FString ToolName;
	if (!Params.IsValid() || !Params->TryGetStringField(TEXT("name"), ToolName))
	{
		OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32602, TEXT("Invalid params: missing 'name'")), bUseSseResponse));
		return true;
	}
	if (!FNeoStackToolRegistry::Get().HasTool(ToolName))
	{
		OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32602, FString::Printf(TEXT("Unknown tool: %s"), *ToolName)), bUseSseResponse));
		return true;
	}
	const TSharedPtr<FJsonObject>* SuppliedArguments = nullptr;
	TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
	if (Params->HasField(TEXT("arguments")))
	{
		if (!Params->TryGetObjectField(TEXT("arguments"), SuppliedArguments) || !SuppliedArguments || !SuppliedArguments->IsValid())
		{
			OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32602, TEXT("Invalid params: 'arguments' must be an object")), bUseSseResponse));
			return true;
		}
		Arguments = *SuppliedArguments;
	}
	if (!ToolTimeouts->Start())
	{
		OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32000, TEXT("The tool timeout service could not start. Retry the request.")), bUseSseResponse));
		return true;
	}
	const UUserPreferencesSubsystem* Preferences = UUserPreferencesSubsystem::Get();
	const auto Request = MakeShared<FToolResponseState>();
	Request->Server = this; Request->Id = Id; Request->ToolName = ToolName;
	Request->StartTime = FPlatformTime::Seconds();
	Request->TimeoutSeconds = FMath::Max(0, Preferences ? Preferences->ToolExecutionTimeoutSeconds : 60);
	Request->OnComplete = OnComplete; Request->bUseSseResponse = bUseSseResponse; Request->bModern = bModern;
	ToolResponses.Add(Request->RequestId, Request);
	const TWeakPtr<FToolResponseState> WeakRequest = Request;
	// The worker only marks expiry. Both callbacks pin the server-owned state on
	// GT; Stop can release HTTP captures even if a tool keeps a late completion.
	double DeadlineSeconds = Request->TimeoutSeconds;
#if WITH_DEV_AUTOMATION_TESTS
	if (ToolTimeoutSecondsForTest.IsSet()) DeadlineSeconds = ToolTimeoutSecondsForTest.GetValue();
#endif
	Request->Ticket = ToolTimeouts->Register(DeadlineSeconds, [WeakRequest]
	{
		if (auto Pinned = WeakRequest.Pin()) Pinned->Timeout();
	});
	if (!Request->Ticket.IsValid())
	{
		Request->Reply(CreateErrorResponse(Id, -32000, TEXT("Too many tool requests are awaiting results. Retry shortly.")));
		return true;
	}
	// The name lookup is case-insensitive in the registry. An alias or replacement
	// must never bypass the fixed tool's exact admission and proof ownership.
	const bool GuidedName = ToolName.Equals(UE::NeoStack::GuidedCheckToolName, ESearchCase::IgnoreCase);
	if (GuidedName)
	{
		FString Error;
		Request->bGuided = true;
		if (!ToolName.Equals(UE::NeoStack::GuidedCheckToolName, ESearchCase::CaseSensitive) || bModern
			|| !UE::NeoStack::IsOwnedGuidedCheckTool(FNeoStackToolRegistry::Get().GetTool(ToolName)) || !GetGuidedChecks())
			Error = TEXT("Use the updated NeoStack connection in your app, then copy a new check.");
		else if (GuidedChecks->Reserve(Request->RequestId, Arguments, UseContext, Error)) Error.Reset();
		if (!Error.IsEmpty())
		{
			if (Request->Ticket.TryComplete()) Request->Reply(CreateErrorResponse(Id, -32602, Error));
			return true;
		}
		if (!Request->IsActive()) return true;
		// The Running observer may reenter registry registration. The actual
		// dispatched instance must still be the core tool after that callback.
		if (!UE::NeoStack::IsOwnedGuidedCheckTool(FNeoStackToolRegistry::Get().GetTool(ToolName)))
		{
			GuidedChecks->Fail(Request->RequestId, TEXT("The editor check tool changed. Reopen setup and try again."));
			if (Request->IsActive() && Request->Ticket.TryComplete()) Request->Reply(CreateErrorResponse(Id, -32602, TEXT("The editor check tool changed. Copy a new check to retry.")));
			return true;
		}
	}
	BeginToolUse(Request->RequestId, ToolName, MoveTemp(UseContext), false);
	Request->SetToolHandle(FNeoStackToolRegistry::Get().Execute(ToolName, Arguments,
		[WeakRequest](const FToolResult& Result)
		{
			if (auto Pinned = WeakRequest.Pin()) Pinned->Complete(Result);
		}));
	return true;
}
bool FMCPServer::HandleModernToolsCallAsTask(
	TSharedPtr<FJsonValue> Id,
	TSharedPtr<FJsonObject> Params,
	const FHttpResultCallback& OnComplete,
	bool bUseSseResponse)
{
	check(IsInGameThread());
	if (bToolRequestsStopped)
	{
		OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32000, TEXT("The MCP server is stopping. Reconnect before retrying.")), bUseSseResponse));
		return true;
	}
	FString ToolName;
	if (!Params.IsValid() || !Params->TryGetStringField(TEXT("name"), ToolName))
	{
		OnComplete(CreateStreamableHttpResponse(
			CreateErrorResponse(Id, -32602, TEXT("Invalid params: missing 'name'")),
			bUseSseResponse,
			400));
		return true;
	}

	if (ToolName.Equals(UE::NeoStack::GuidedCheckToolName, ESearchCase::IgnoreCase))
	{
		OnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32602,
			TEXT("Guided checks require the app's session connection and do not run as background tasks.")), bUseSseResponse)); return true;
	}

	if (!FNeoStackToolRegistry::Get().HasTool(ToolName))
	{
		OnComplete(CreateStreamableHttpResponse(
			CreateErrorResponse(Id, -32602, FString::Printf(TEXT("Unknown tool: %s"), *ToolName)),
			bUseSseResponse,
			400));
		return true;
	}

	const FString TaskId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FDateTime Now = FDateTime::UtcNow();
	TSharedPtr<FTaskStore::FTask> Task = MakeShared<FTaskStore::FTask>();
	Task->Server = this;
	Task->TaskId = TaskId;
	Task->UseRequestId = FGuid::NewGuid();
	Task->CreatedAt = Now;
	Task->LastUpdatedAt = Now;

	{
		FScopeLock Lock(&TaskStore->Lock);
		TaskStore->Tasks.Add(TaskId, Task);
	}

	TSharedPtr<FJsonObject> Arguments = Params->HasTypedField<EJson::Object>(TEXT("arguments"))
		? Params->GetObjectField(TEXT("arguments"))
		: MakeShared<FJsonObject>();

	FMCPToolUseContext UseContext; UseContext.Transport = EMCPToolUseTransport::StatelessHTTP;
	BeginToolUse(Task->UseRequestId, ToolName, MoveTemp(UseContext), true);
	FNeoStackToolExecuteOptions ExecuteOptions;
	ExecuteOptions.OriginatingSessionId = TaskId;
	const TWeakPtr<FTaskStore::FTask> WeakTask = Task;
	const FNeoStackToolHandle ToolHandle = FNeoStackToolRegistry::Get().Execute(
		ToolName,
		Arguments,
		[WeakTask, TaskId, ToolName](const FToolResult& ToolResult)
		{
			check(IsInGameThread());
			const auto Pinned = WeakTask.Pin();
			if (!Pinned || Pinned->bStopped || !Pinned->Server) return;
			FMCPServer* Server = Pinned->Server;
			{
				FScopeLock Lock(&Server->TaskStore->Lock);
				TSharedPtr<FTaskStore::FTask>* Found = Server->TaskStore->Tasks.Find(TaskId);
				if (!Found || Found->Get() != Pinned.Get() || ((*Found)->Status != TEXT("working") && (*Found)->Status != TEXT("input_required")))
				{
					return;
				}

				(*Found)->Status = TEXT("completed");
				(*Found)->StatusMessage = ToolResult.bSuccess
					? TEXT("Tool completed")
					: TEXT("Tool completed with an MCP tool error result");
				(*Found)->LastUpdatedAt = FDateTime::UtcNow();
				(*Found)->Result = BuildToolResult(ToolResult);
				UE::NeoStack::MCP::AddModernResultFields(
					(*Found)->Result,
					Server->ServerInfo.Name,
					Server->ServerInfo.Version);
			}

			if (ToolResult.Images.Num() > 0)
			{
				FMCPToolResult MCPResult;
				MCPResult.bSuccess = ToolResult.bSuccess;
				MCPResult.Content = ToolResult.Output;
				MCPResult.ErrorMessage = ToolResult.bSuccess ? FString() : ToolResult.Output;
				for (const FToolResultImage& Img : ToolResult.Images)
				{
					FMCPToolResultImage MCPImage;
					MCPImage.Base64Data = Img.Base64Data;
					MCPImage.MimeType = Img.MimeType;
					MCPImage.Width = Img.Width;
					MCPImage.Height = Img.Height;
					MCPResult.Images.Add(MCPImage);
				}
				Server->OnToolExecuted.Broadcast(ToolName, ToolResult.bSuccess, MCPResult);
			}
			// Image listeners can stop/expire this task. Never hold TaskStore's lock across observers.
			if (Pinned->bStopped || Pinned->Server != Server || Server->bToolRequestsStopped) return;
			if (ToolResult.bSuccess && (FDateTime::UtcNow() - Pinned->CreatedAt).GetTotalMilliseconds() <= Pinned->TtlMs)
				Server->PublishSuccessfulToolUse(Pinned->UseRequestId);
			else Server->ToolUseRequests.Remove(Pinned->UseRequestId);
		},
		ExecuteOptions);
	if (Task->bStopped)
	{
		// Stop or expiry can run while Execute is still on the stack. Its newly
		// returned handle was not available to that pass and is cancelled here.
		FNeoStackToolRegistry::Get().CancelExecute(ToolHandle);
		return true;
	}

	TSharedPtr<FJsonObject> ImmediateResult;
	{
		FScopeLock Lock(&TaskStore->Lock);
		if (TSharedPtr<FTaskStore::FTask>* Found = TaskStore->Tasks.Find(TaskId))
		{
			if ((*Found)->Status == TEXT("completed") && (*Found)->Result.IsValid())
			{
				ImmediateResult = (*Found)->Result;
				TaskStore->Tasks.Remove(TaskId);
			}
			else
			{
				(*Found)->ToolHandle = ToolHandle;
			}
		}
	}

	if (ImmediateResult.IsValid())
	{
		OnComplete(CreateStreamableHttpResponse(CreateResponse(Id, ImmediateResult), bUseSseResponse));
		return true;
	}

	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("resultType"), TEXT("task"));
	Result->SetStringField(TEXT("taskId"), TaskId);
	Result->SetStringField(TEXT("status"), TEXT("working"));
	Result->SetStringField(TEXT("statusMessage"), TEXT("Tool execution started"));
	Result->SetStringField(TEXT("createdAt"), Now.ToIso8601());
	Result->SetStringField(TEXT("lastUpdatedAt"), Now.ToIso8601());
	Result->SetNumberField(TEXT("ttlMs"), static_cast<double>(MCP_TASK_TTL_MSEC));
	Result->SetNumberField(TEXT("pollIntervalMs"), MCP_TASK_POLL_INTERVAL_MSEC);

	TSharedPtr<FJsonObject> Meta = MakeShared<FJsonObject>();
	Meta->SetObjectField(
		UE::NeoStack::MCP::ServerInfoMetaKey,
		UE::NeoStack::MCP::MakeServerInfo(ServerInfo.Name, ServerInfo.Version));
	Result->SetObjectField(TEXT("_meta"), Meta);

	OnComplete(CreateStreamableHttpResponse(CreateResponse(Id, Result), bUseSseResponse));
	return true;
}

int32 FMCPServer::PruneExpiredTasks(const FDateTime& Now)
{
	check(IsInGameThread());
	TArray<FNeoStackToolHandle> Handles;
	int32 Removed = 0;
	{
		FScopeLock Lock(&TaskStore->Lock);
		for (auto It = TaskStore->Tasks.CreateIterator(); It; ++It)
		{
			const auto& Task = It.Value();
			if ((Now - Task->CreatedAt).GetTotalMilliseconds() <= Task->TtlMs) continue;
			Handles.Add(Task->ToolHandle);
			// Sever ownership before callbacks can run. A task still on the
			// Execute stack also uses this marker to cancel its eventual handle.
			Task->bStopped = true;
			Task->Server = nullptr;
			ToolUseRequests.Remove(Task->UseRequestId);
			It.RemoveCurrent();
			++Removed;
		}
	}
	// Cancellation can complete tools and advance the shared registry queue.
	// Expired queued work must be removed first, outside the task-store lock.
	CancelQueuedThenActiveTools(Handles);
	return Removed;
}

TSharedPtr<FJsonObject> FMCPServer::HandleModernTaskMethod(
	const FString& Method,
	TSharedPtr<FJsonValue> Id,
	TSharedPtr<FJsonObject> Params)
{
	FString TaskId;
	if (!Params.IsValid() || !Params->TryGetStringField(TEXT("taskId"), TaskId) || TaskId.IsEmpty())
	{
		return CreateErrorResponse(Id, -32602, TEXT("Invalid params: missing 'taskId'"));
	}

	FNeoStackToolHandle HandleToCancel;
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	const FDateTime Now = FDateTime::UtcNow();
	PruneExpiredTasks(Now);
	{
		FScopeLock Lock(&TaskStore->Lock);
		TSharedPtr<FTaskStore::FTask>* Found = TaskStore->Tasks.Find(TaskId);
		if (!Found)
		{
			return CreateErrorResponse(Id, -32602, FString::Printf(TEXT("Unknown or expired task: %s"), *TaskId));
		}

		TSharedPtr<FTaskStore::FTask> Task = *Found;
		if (Method == TEXT("tasks/update") && !Params->HasTypedField<EJson::Object>(TEXT("inputResponses")))
		{
			return CreateErrorResponse(Id, -32602, TEXT("Invalid params: missing 'inputResponses'"));
		}
		if (Method == TEXT("tasks/cancel"))
		{
			if (Task->Status == TEXT("working") || Task->Status == TEXT("input_required"))
			{
				ToolUseRequests.Remove(Task->UseRequestId);
				Task->Status = TEXT("cancelled");
				Task->StatusMessage = TEXT("Cancellation requested");
				Task->LastUpdatedAt = Now;
				HandleToCancel = Task->ToolHandle;
			}
		}
		else if (Method == TEXT("tasks/get"))
		{
			Result->SetStringField(TEXT("taskId"), Task->TaskId);
			Result->SetStringField(TEXT("status"), Task->Status);
			if (!Task->StatusMessage.IsEmpty())
			{
				Result->SetStringField(TEXT("statusMessage"), Task->StatusMessage);
			}
			Result->SetStringField(TEXT("createdAt"), Task->CreatedAt.ToIso8601());
			Result->SetStringField(TEXT("lastUpdatedAt"), Task->LastUpdatedAt.ToIso8601());
			Result->SetNumberField(TEXT("ttlMs"), static_cast<double>(Task->TtlMs));
			Result->SetNumberField(TEXT("pollIntervalMs"), Task->PollIntervalMs);
			if (Task->Status == TEXT("completed") && Task->Result.IsValid())
			{
				Result->SetObjectField(TEXT("result"), Task->Result);
			}
		}
		// tasks/update is a valid no-op until a NeoStack tool can request input.
	}

	if (HandleToCancel.IsValid())
	{
		FNeoStackToolRegistry::Get().CancelExecute(HandleToCancel);
	}

	UE::NeoStack::MCP::AddModernResultFields(Result, ServerInfo.Name, ServerInfo.Version);
	return CreateResponse(Id, Result);
}

FMCPToolUseContext FMCPServer::MakeStreamableToolUseContext(const FString& SessionId, const TSharedPtr<FJsonObject>& InitializeParams)
{
	FMCPToolUseContext Context; Context.Transport = EMCPToolUseTransport::StreamableHTTP;
	FGuid ParsedSession;
	if (!FGuid::ParseExact(SessionId, EGuidFormats::Digits, ParsedSession) || !ParsedSession.IsValid()) return Context;
	Context.SessionId = SessionId;
	const TSharedPtr<FJsonObject>* Client = nullptr;
	if (!InitializeParams || !InitializeParams->TryGetObjectField(TEXT("clientInfo"), Client) || !Client || !Client->IsValid()) return Context;
	const auto Name = (*Client)->TryGetField(TEXT("name")), Version = (*Client)->TryGetField(TEXT("version"));
	if (!Name || Name->Type != EJson::String || !Version || Version->Type != EJson::String) return Context;
	// Bound source storage before the JSON API copies either string, then validate exact lengths.
	// Never truncate identity into another valid name.
	constexpr SIZE_T MaxClientValueBytes = MCP_MAX_TOOL_USE_CLIENT_CHARS * sizeof(TCHAR) + 1024;
	if (Name->GetMemoryFootprint() > MaxClientValueBytes || Version->GetMemoryFootprint() > MaxClientValueBytes) return Context;
	const FString& ClientName = Name->AsString(); const FString& ClientVersion = Version->AsString();
	if (!IsBoundedToolUseText(ClientName, MCP_MAX_TOOL_USE_CLIENT_CHARS) || !IsBoundedToolUseText(ClientVersion, MCP_MAX_TOOL_USE_CLIENT_CHARS)) return Context;
	Context.ClientName = ClientName; Context.ClientVersion = ClientVersion; Context.bClientInfoReported = true;
	NeoStackGuidedCheck::ReadBridgeContext(InitializeParams, Context);
	return Context;
}

FMCPToolUseContext FMCPServer::CaptureStreamableToolUseContext(const FString& SessionId) const
{
	FScopeLock Lock(&StreamableSessionLock);
	const auto* Context = StreamableToolUseContexts.Find(SessionId);
	// FString map lookups ignore case. Preserve the exact server-issued session spelling for attribution.
	if (Context && Context->SessionId.Equals(SessionId, ESearchCase::CaseSensitive)) return *Context;
	FMCPToolUseContext Unattributed; Unattributed.Transport = EMCPToolUseTransport::StreamableHTTP; return Unattributed;
}

void FMCPServer::BeginToolUse(const FGuid& RequestId, const FString& ToolName, FMCPToolUseContext Context, bool bTask)
{
	check(IsInGameThread());
	if (bToolRequestsStopped || !OnToolUseObserved.IsBound() || ToolUseRequests.Num() >= MCP_MAX_TOOL_USE_RECORDS || !IsBoundedToolUseText(ToolName, MCP_MAX_TOOL_USE_NAME_CHARS)) return;
	FMCPToolUseObservation Observation; Observation.RequestId = RequestId; Observation.ServerGeneration = ToolUseGeneration;
	Observation.ToolName = ToolName; Observation.Context = MoveTemp(Context); Observation.bNegotiatedTask = bTask;
	Observation.AdmissionSequence = ++ToolUseSequence;
	// Live, already-owned editor facts only. Never use request fields or read discovery files back.
	if (const auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI")))
	{
		FGuid Instance;
		FString Project = FPaths::ProjectDir();
		if (FGuid::ParseExact(Module->GetProjectDiscoveryInstanceId(), EGuidFormats::DigitsWithHyphens, Instance) && Instance.IsValid()
			&& IsBoundedToolUseText(Project, MCP_MAX_TOOL_USE_PROJECT_CHARS))
		{
			Project = FPaths::ConvertRelativePathToFull(Project); FPaths::NormalizeDirectoryName(Project);
			if (FPaths::CollapseRelativeDirectories(Project) && !FPaths::IsRelative(Project) && IsBoundedToolUseText(Project, MCP_MAX_TOOL_USE_PROJECT_CHARS))
			{ Observation.EditorInstanceId = Instance; Observation.CanonicalProject = MoveTemp(Project); }
		}
	}
	ToolUseRequests.Add(RequestId, MoveTemp(Observation));
}

void FMCPServer::PublishSuccessfulToolUse(const FGuid& RequestId, TSharedPtr<const NeoStackGuidedCheck::FProof> GuidedProof)
{
	check(IsInGameThread());
	FMCPToolUseObservation Observation;
	if (bToolRequestsStopped || !ToolUseRequests.RemoveAndCopyValue(RequestId, Observation) || Observation.ServerGeneration != ToolUseGeneration) return;
	Observation.CompletionSequence = ++ToolUseSequence;
	Observation.GuidedProof = MoveTemp(GuidedProof);
	// Remove ownership first: recursive completion can never publish this request twice.
	OnToolUseObserved.Broadcast(Observation);
}

TSharedPtr<FJsonObject> FMCPServer::BuildConnectionStatusResult(
	const FString& InstanceId, const FString& ProjectDir, const FString& PluginVersion)
{
	FGuid ParsedInstance;
	if (!FGuid::ParseExact(InstanceId, EGuidFormats::DigitsWithHyphens, ParsedInstance) || !ParsedInstance.IsValid()
		|| ProjectDir.IsEmpty() || PluginVersion.IsEmpty() || PluginVersion == TEXT("unknown")) return nullptr;
	FString ProjectPath = FPaths::ConvertRelativePathToFull(ProjectDir);
	FPaths::NormalizeDirectoryName(ProjectPath);
	if (!FPaths::CollapseRelativeDirectories(ProjectPath) || FPaths::IsRelative(ProjectPath)) return nullptr;
	auto Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("schemaVersion"), 1);
	Result->SetStringField(TEXT("instanceId"), InstanceId);
	Result->SetStringField(TEXT("projectPath"), ProjectPath);
	Result->SetStringField(TEXT("pluginVersion"), PluginVersion);
	return Result;
}

TSharedPtr<FJsonObject> FMCPServer::HandleConnectionStatus(TSharedPtr<FJsonValue> Id)
{
	// These are already-owned editor facts. Never read runtime.json back from disk
	// to attest ourselves, create provider work, or expose the discovery bearer token.
	const auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI"));
	const auto Result = Module ? BuildConnectionStatusResult(Module->GetProjectDiscoveryInstanceId(),
		FPaths::ProjectDir(), FNeoStackAIModule::GetCurrentPluginVersion()) : nullptr;
	return Result ? CreateResponse(Id, Result)
		: CreateErrorResponse(Id, -32002, TEXT("The editor connection identity is not available yet."));
}

bool FMCPServer::HandleModernHTTPRequest(
	const TSharedPtr<FJsonObject>& Request,
	const FHttpResultCallback& OnComplete,
	bool bUseSseResponse)
{
	FString Method;
	Request->TryGetStringField(TEXT("method"), Method);
	TSharedPtr<FJsonValue> Id = Request->TryGetField(TEXT("id"));
	TSharedPtr<FJsonObject> Params = Request->HasTypedField<EJson::Object>(TEXT("params"))
		? Request->GetObjectField(TEXT("params"))
		: MakeShared<FJsonObject>();

	auto CompleteSync = [this, OnComplete, bUseSseResponse](const TSharedPtr<FJsonObject>& JsonResponse, int32 StatusCode = 200)
	{
		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(JsonResponse, bUseSseResponse, StatusCode);
		AddCommonHeaders(*Response, FString(), UE::NeoStack::MCP::ModernProtocolVersion);
		OnComplete(MoveTemp(Response));
	};

	if (Method == TEXT("server/discover"))
	{
		CompleteSync(HandleServerDiscover(Id));
		return true;
	}
	if (Method == TEXT("tools/list"))
	{
		CompleteSync(HandleModernToolsList(Id, Params));
		return true;
	}
	if (Method == TEXT("tools/call"))
	{
		auto WrappedOnComplete = [this, OnComplete](TUniquePtr<FHttpServerResponse> Response)
		{
			AddCommonHeaders(*Response, FString(), UE::NeoStack::MCP::ModernProtocolVersion);
			OnComplete(MoveTemp(Response));
		};

		FString ToolName;
		Params->TryGetStringField(TEXT("name"), ToolName);
		FNeoStackToolBase* Tool = FNeoStackToolRegistry::Get().GetTool(ToolName);
		if (UE::NeoStack::MCP::HasTasksCapability(Request) && Tool && !Tool->IsSynchronous())
		{
			return HandleModernToolsCallAsTask(Id, Params, WrappedOnComplete, bUseSseResponse);
		}
		FMCPToolUseContext UseContext; UseContext.Transport = EMCPToolUseTransport::StatelessHTTP;
		return HandleToolsCallAsync(Id, Params, WrappedOnComplete, bUseSseResponse, true, MoveTemp(UseContext));
	}
	if (Method == TEXT("tasks/get") || Method == TEXT("tasks/update") || Method == TEXT("tasks/cancel"))
	{
		if (!UE::NeoStack::MCP::HasTasksCapability(Request))
		{
			TSharedPtr<FJsonObject> RequiredExtensions = MakeShared<FJsonObject>();
			RequiredExtensions->SetObjectField(UE::NeoStack::MCP::TasksExtensionId, MakeShared<FJsonObject>());
			TSharedPtr<FJsonObject> RequiredCapabilities = MakeShared<FJsonObject>();
			RequiredCapabilities->SetObjectField(TEXT("extensions"), RequiredExtensions);
			TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
			Data->SetObjectField(TEXT("requiredCapabilities"), RequiredCapabilities);
			CompleteSync(CreateErrorResponse(Id, -32003, TEXT("The Tasks extension capability is required"), Data), 400);
			return true;
		}
		CompleteSync(HandleModernTaskMethod(Method, Id, Params));
		return true;
	}
	if (Method == TEXT("ping"))
	{
		TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		UE::NeoStack::MCP::AddModernResultFields(Result, ServerInfo.Name, ServerInfo.Version);
		CompleteSync(CreateResponse(Id, Result));
		return true;
	}
	if (!Request->HasField(TEXT("id")))
	{
		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FString(), TEXT("application/json"));
		Response->Code = EHttpServerResponseCodes::Accepted;
		AddCommonHeaders(*Response, FString(), UE::NeoStack::MCP::ModernProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}
	if (Method == TEXT("neostack/status"))
	{
		CompleteSync(HandleConnectionStatus(Id));
		return true;
	}

	CompleteSync(CreateErrorResponse(Id, -32601, FString::Printf(TEXT("Method not found: %s"), *Method)), 404);
	return true;
}

TSharedPtr<FJsonObject> FMCPServer::CreateToolSchema(const FMCPToolDefinition& Tool)
{
	TSharedPtr<FJsonObject> ToolObj = MakeShared<FJsonObject>();
	ToolObj->SetStringField(TEXT("name"), Tool.Name);
	ToolObj->SetStringField(TEXT("description"), Tool.Description);

	if (Tool.InputSchema.IsValid())
	{
		ToolObj->SetObjectField(TEXT("inputSchema"), Tool.InputSchema);
	}

	TSharedPtr<FJsonObject> Annotations = MakeShared<FJsonObject>();
	Annotations->SetBoolField(TEXT("readOnlyHint"), Tool.bIsReadOnly);
	Annotations->SetBoolField(TEXT("destructiveHint"), !Tool.bIsReadOnly);
	// MCP has no standard confirmation annotation. This namespaced hint is
	// still useful to NeoStack-aware clients and is backed by the same metadata.
	Annotations->SetBoolField(TEXT("neostackRequiresConfirmation"), Tool.bRequiresConfirmation);
	ToolObj->SetObjectField(TEXT("annotations"), Annotations);

	return ToolObj;
}

TSharedPtr<FJsonObject> FMCPServer::CreateResponse(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Result)
{
	TSharedPtr<FJsonObject> Response = MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	Response->SetField(TEXT("id"), Id.IsValid() ? Id : MakeShared<FJsonValueNull>());
	Response->SetObjectField(TEXT("result"), Result);
	return Response;
}

TSharedPtr<FJsonObject> FMCPServer::CreateErrorResponse(TSharedPtr<FJsonValue> Id, int32 Code, const FString& Message)
{
	return CreateErrorResponse(Id, Code, Message, nullptr);
}

TSharedPtr<FJsonObject> FMCPServer::CreateErrorResponse(
	TSharedPtr<FJsonValue> Id,
	int32 Code,
	const FString& Message,
	TSharedPtr<FJsonObject> Data)
{
	TSharedPtr<FJsonObject> Response = MakeShared<FJsonObject>();
	Response->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
	Response->SetField(TEXT("id"), Id.IsValid() ? Id : MakeShared<FJsonValueNull>());

	TSharedPtr<FJsonObject> ErrorObj = MakeShared<FJsonObject>();
	ErrorObj->SetNumberField(TEXT("code"), Code);
	ErrorObj->SetStringField(TEXT("message"), Message);
	if (Data.IsValid())
	{
		ErrorObj->SetObjectField(TEXT("data"), Data);
	}
	Response->SetObjectField(TEXT("error"), ErrorObj);

	return Response;
}

FString FMCPServer::GetSessionIdFromHeader(const FHttpServerRequest& Request)
{
	// Look for MCP-Session-Id header (case-insensitive search)
	for (const auto& Header : Request.Headers)
	{
		if (Header.Key.Equals(TEXT("Mcp-Session-Id"), ESearchCase::IgnoreCase))
		{
			if (Header.Value.Num() > 0)
			{
				return Header.Value[0];
			}
		}
	}
	return FString();
}

void FMCPServer::AddCommonHeaders(FHttpServerResponse& Response, const FString& SessionId, const FString& ProtocolVersion)
{
	const UACPSettings* Settings = UACPSettings::Get();
	bool bAllowBrowser = Settings && Settings->bAllowBrowserMCPRequests;

	if (bAllowBrowser)
	{
		Response.Headers.Add(TEXT("Access-Control-Allow-Origin"), { TEXT("*") });
		Response.Headers.Add(TEXT("Access-Control-Allow-Methods"), { TEXT("GET, POST, OPTIONS, DELETE") });
		Response.Headers.Add(TEXT("Access-Control-Allow-Headers"), { TEXT("Content-Type, Accept, Authorization, MCP-Session-Id, Mcp-Session-Id, MCP-Protocol-Version, Mcp-Protocol-Version, Mcp-Method, Mcp-Name") });
		Response.Headers.Add(TEXT("Access-Control-Expose-Headers"), { TEXT("MCP-Session-Id, MCP-Protocol-Version, Mcp-Method, Mcp-Name") });
	}

	if (!SessionId.IsEmpty())
	{
		Response.Headers.Add(TEXT("MCP-Session-Id"), { SessionId });
	}

	const FString EffectiveProtocol = ProtocolVersion.IsEmpty()
		? MCP_DEFAULT_PROTOCOL_VERSION
		: ProtocolVersion;
	if (!EffectiveProtocol.IsEmpty())
	{
		Response.Headers.Add(TEXT("MCP-Protocol-Version"), { EffectiveProtocol });
	}
}

bool FMCPServer::HasOriginHeader(const FHttpServerRequest& Request)
{
	for (const auto& Header : Request.Headers)
	{
		if (Header.Key.Equals(TEXT("Origin"), ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

bool FMCPServer::RejectIfBrowserRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	const UACPSettings* Settings = UACPSettings::Get();
	if (Settings && Settings->bAllowBrowserMCPRequests)
	{
		return false;
	}

	// Check for Origin header - browsers always send this on cross-origin requests,
	// CLI tools (Claude Code, Gemini CLI, Codex, etc.) do not
	for (const auto& Header : Request.Headers)
	{
		if (Header.Key.Equals(TEXT("Origin"), ESearchCase::IgnoreCase))
		{
			FString OriginValue = Header.Value.Num() > 0 ? Header.Value[0] : TEXT("(empty)");
			UE_LOG(LogNeoStackAI, Warning,
				TEXT("MCPServer: Rejected browser request from Origin '%s'. "
				     "Enable 'Allow Browser Requests' in NeoStack settings > Advanced if you need browser access."),
				*OriginValue);

			TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(
				FString(TEXT("{\"jsonrpc\":\"2.0\",\"error\":{\"code\":-32001,\"message\":\"Browser requests are not allowed. Enable 'Allow Browser Requests' in plugin settings.\"}}")),
				TEXT("application/json"));
			Response->Code = EHttpServerResponseCodes::Denied;
			OnComplete(MoveTemp(Response));
			return true;
		}
	}

	return false;
}

bool FMCPServer::RejectIfUnauthorized(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	if (RejectIfBrowserRequest(Request, OnComplete))
	{
		return true;
	}

	const UACPSettings* Settings = UACPSettings::Get();
	if ((Settings && !Settings->bRequireMCPAuth) || AuthToken.IsEmpty())
	{
		return false;
	}

	// Loopback bind + no Origin header = a trusted local, non-browser client
	// (Claude Code, Codex, any hand-configured CLI). The token lives in
	// Saved/NeoStackAI/runtime.json, readable by any process running as this
	// user, so demanding it here adds no security boundary. The Origin gate
	// above still blocks browsers (CSRF), and the token still gates every
	// request when the server is reachable off-loopback.
	if (bBoundLoopback && !HasOriginHeader(Request))
	{
		return false;
	}

	// Constant-time equality (leaks only length): defense-in-depth for the
	// non-loopback-bind case the Start() warning flags.
	const auto TokenMatches = [this](const FString& Candidate) -> bool
	{
		if (Candidate.Len() != AuthToken.Len())
		{
			return false;
		}
		uint32 Difference = 0;
		for (int32 Index = 0; Index < AuthToken.Len(); ++Index)
		{
			Difference |= static_cast<uint32>(Candidate[Index]) ^ static_cast<uint32>(AuthToken[Index]);
		}
		return Difference == 0;
	};

	for (const auto& Header : Request.Headers)
	{
		if (!Header.Key.Equals(TEXT("Authorization"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		for (const FString& Value : Header.Value)
		{
			FString Scheme, Credential;
			if (Value.TrimStartAndEnd().Split(TEXT(" "), &Scheme, &Credential)
				&& Scheme.Equals(TEXT("Bearer"), ESearchCase::IgnoreCase)
				&& TokenMatches(Credential.TrimStartAndEnd()))
			{
				return false;
			}
		}
	}

	UE_LOG(LogNeoStackAI, Warning,
		TEXT("MCPServer: Rejected request without a valid bearer token (server is not loopback-bound, or the request carried an Origin header). "
		     "NeoStack-managed agents receive the token automatically; external clients should use the NeoStack Connect bridge "
		     "or send 'Authorization: Bearer <token>' from Saved/NeoStackAI/runtime.json."));

	// Deliberately NO 'WWW-Authenticate: Bearer' header here: MCP clients
	// (Claude Code et al.) treat it as "this server speaks OAuth" and go
	// probing /.well-known/oauth-* endpoints that don't exist, which surfaces
	// to the user as the plugin never responding.
	TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(
		FString(TEXT("{\"jsonrpc\":\"2.0\",\"error\":{\"code\":-32001,\"message\":\"Unauthorized: missing or invalid bearer token. Use the NeoStack Connect bridge, or send 'Authorization: Bearer <token>' with the token from Saved/NeoStackAI/runtime.json.\"}}")),
		TEXT("application/json"));
	Response->Code = EHttpServerResponseCodes::Denied;
	OnComplete(MoveTemp(Response));
	return true;
}

bool FMCPServer::HandleOptionsRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	// Preflights cannot carry Authorization — browser check only. The actual
	// request that follows still hits the full auth gate.
	if (RejectIfBrowserRequest(Request, OnComplete)) return true;

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: OPTIONS preflight request"));

	TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
	Response->Code = EHttpServerResponseCodes::Ok;  // 200 OK for CORS preflight
	const FString RequestedVersion = GetProtocolVersionFromHeader(Request);
	AddCommonHeaders(
		*Response,
		FString(),
		RequestedVersion == UE::NeoStack::MCP::ModernProtocolVersion
			? RequestedVersion
			: ResolveProtocolVersion(RequestedVersion));

	OnComplete(MoveTemp(Response));
	return true;
}

bool FMCPServer::HandleStreamableHTTPDelete(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	if (RejectIfUnauthorized(Request, OnComplete)) return true;

	const FString SessionId = GetSessionIdFromHeader(Request);
	const FString RequestedProtocolVersion = GetProtocolVersionFromHeader(Request);
	if (RequestedProtocolVersion == UE::NeoStack::MCP::ModernProtocolVersion)
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(
			nullptr,
			-32600,
			TEXT("MCP 2026-07-28 is stateless and supports POST /mcp only"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 405);
		AddCommonHeaders(*Response, FString(), RequestedProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}
	FString ProtocolVersion = ResolveProtocolVersion(RequestedProtocolVersion);

	if (!RequestedProtocolVersion.IsEmpty() && !IsSupportedProtocolVersion(RequestedProtocolVersion))
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600,
			FString::Printf(TEXT("Bad Request: Unsupported protocol version: %s"), *RequestedProtocolVersion));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 400);
		AddCommonHeaders(*Response, FString(), MCP_DEFAULT_PROTOCOL_VERSION);
		OnComplete(MoveTemp(Response));
		return true;
	}

	if (SessionId.IsEmpty())
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32602, TEXT("Missing MCP-Session-Id header"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 400);
		AddCommonHeaders(*Response, FString(), ProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	bool bSessionExists = false;
	{
		FScopeLock Lock(&StreamableSessionLock);
		bSessionExists = StreamableSessions.Contains(SessionId);
		if (bSessionExists)
		{
			if (const FString* StoredProtocol = StreamableSessionProtocols.Find(SessionId))
			{
				ProtocolVersion = *StoredProtocol;
			}

			StreamableSessions.Remove(SessionId);
			StreamableSessionProtocols.Remove(SessionId);
			StreamableToolUseContexts.Remove(SessionId);
			StreamableSessionEvents.Remove(SessionId);
		}
	}

	if (!bSessionExists)
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600, TEXT("Session not found"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 404);
		AddCommonHeaders(*Response, FString(), ProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
	Response->Code = static_cast<EHttpServerResponseCodes>(200);
	AddCommonHeaders(*Response, FString(), ProtocolVersion);
	OnComplete(MoveTemp(Response));
	return true;
}

bool FMCPServer::HandleStreamableHTTPGet(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	if (RejectIfUnauthorized(Request, OnComplete)) return true;

	const FString RequestedProtocolVersion = GetProtocolVersionFromHeader(Request);
	if (RequestedProtocolVersion == UE::NeoStack::MCP::ModernProtocolVersion)
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(
			nullptr,
			-32600,
			TEXT("MCP 2026-07-28 is stateless and supports POST /mcp only"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 405);
		AddCommonHeaders(*Response, FString(), RequestedProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	if (!RequestAcceptsSSE(Request))
	{
		FString AcceptHeader;
		TryGetHeaderValue(Request, TEXT("Accept"), AcceptHeader);
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("MCPServer: Rejecting GET /mcp due to incompatible Accept header '%s'"),
			AcceptHeader.IsEmpty() ? TEXT("(missing)") : *AcceptHeader);
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600, TEXT("Not Acceptable: Client must accept text/event-stream"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 406);
		AddCommonHeaders(*Response, FString(), MCP_DEFAULT_PROTOCOL_VERSION);
		OnComplete(MoveTemp(Response));
		return true;
	}

	// Log at Verbose level to avoid spam from polling clients
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: Streamable HTTP GET /mcp (SSE notification stream)"));

	FString SessionId = GetSessionIdFromHeader(Request);
	FString LastEventId;
	TryGetHeaderValue(Request, TEXT("Last-Event-ID"), LastEventId);
	PruneExpiredStreamableSessions();

	FString ProtocolVersion = ResolveProtocolVersion(RequestedProtocolVersion);
	if (!RequestedProtocolVersion.IsEmpty() && !IsSupportedProtocolVersion(RequestedProtocolVersion))
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600,
			FString::Printf(TEXT("Bad Request: Unsupported protocol version: %s"), *RequestedProtocolVersion));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 400);
		AddCommonHeaders(*Response, FString(), MCP_DEFAULT_PROTOCOL_VERSION);
		OnComplete(MoveTemp(Response));
		return true;
	}

	if (SessionId.IsEmpty())
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32602, TEXT("Missing MCP-Session-Id header"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 400);
		AddCommonHeaders(*Response, FString(), ProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	bool bSessionExists = false;
	TArray<FQueuedStreamableEvent> EventsToSend;
	bool bHasReplayCursor = !LastEventId.IsEmpty();
	bool bFoundReplayCursor = false;
	{
		FScopeLock Lock(&StreamableSessionLock);
		bSessionExists = StreamableSessions.Contains(SessionId);
		if (bSessionExists)
		{
			if (const FString* StoredProtocol = StreamableSessionProtocols.Find(SessionId))
			{
				ProtocolVersion = *StoredProtocol;
			}
			if (double* LastSeen = StreamableSessions.Find(SessionId))
			{
				*LastSeen = FPlatformTime::Seconds();
			}

			TArray<FQueuedStreamableEvent>& SessionEvents = StreamableSessionEvents.FindOrAdd(SessionId);
			if (bHasReplayCursor)
			{
				int32 LastEventIndex = INDEX_NONE;
				for (int32 EventIndex = 0; EventIndex < SessionEvents.Num(); ++EventIndex)
				{
					if (SessionEvents[EventIndex].EventId == LastEventId)
					{
						LastEventIndex = EventIndex;
						break;
					}
				}

				if (LastEventIndex != INDEX_NONE)
				{
					bFoundReplayCursor = true;
					for (int32 EventIndex = LastEventIndex + 1; EventIndex < SessionEvents.Num(); ++EventIndex)
					{
						EventsToSend.Add(SessionEvents[EventIndex]);
					}
				}
			}
			else
			{
				EventsToSend = SessionEvents;
				if (EventsToSend.Num() == 0 && ProtocolVersion.Compare(TEXT("2025-03-26"), ESearchCase::CaseSensitive) >= 0)
				{
					FQueuedStreamableEvent& PrimingEvent = SessionEvents.AddDefaulted_GetRef();
					PrimingEvent.EventId = GenerateStreamableEventId();
					PrimingEvent.PayloadJson = TEXT("");
					PrimingEvent.CreatedAt = FPlatformTime::Seconds();
					PrimingEvent.bIsPriming = true;
					EventsToSend.Add(PrimingEvent);
				}
			}
		}
	}

	if (!bSessionExists)
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600, TEXT("Session not found"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 404);
		AddCommonHeaders(*Response, FString(), ProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	if (bHasReplayCursor && !bFoundReplayCursor)
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600,
			FString::Printf(TEXT("Invalid Last-Event-ID: %s"), *LastEventId));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 400);
		AddCommonHeaders(*Response, SessionId, ProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	TUniquePtr<FHttpServerResponse> Response = MakeUnique<FHttpServerResponse>();
	Response->Code = EHttpServerResponseCodes::Ok;
	Response->Headers.Add(TEXT("Content-Type"), { TEXT("text/event-stream") });
	Response->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
	Response->Headers.Add(TEXT("Connection"), { TEXT("keep-alive") });
	AddCommonHeaders(*Response, SessionId, ProtocolVersion);

	FString SSEContent;
	for (const FQueuedStreamableEvent& Event : EventsToSend)
	{
		SSEContent += BuildSSEEventPayload(Event.EventId, Event.PayloadJson, Event.bIsPriming);
	}

	if (SSEContent.IsEmpty())
	{
		SSEContent = TEXT(": heartbeat\n\n");
	}

	FTCHARToUTF8 Converter(*SSEContent);
	Response->Body.Append((const uint8*)Converter.Get(), Converter.Length());

	OnComplete(MoveTemp(Response));
	return true;
}

bool FMCPServer::HandleStreamableHTTPRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
{
	if (RejectIfUnauthorized(Request, OnComplete)) return true;

	const bool bAcceptsJsonResponse = RequestAcceptsJsonResponse(Request);
	const bool bAcceptsSseResponse = RequestAcceptsSSE(Request, false);
	const bool bUseSseResponse = !bAcceptsJsonResponse && bAcceptsSseResponse;

	if (!bAcceptsJsonResponse && !bAcceptsSseResponse)
	{
		FString AcceptHeader;
		TryGetHeaderValue(Request, TEXT("Accept"), AcceptHeader);
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("MCPServer: Rejecting POST /mcp due to incompatible Accept header '%s'"),
			AcceptHeader.IsEmpty() ? TEXT("(missing)") : *AcceptHeader);
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600,
			TEXT("Not Acceptable: Client must accept application/json, text/event-stream, or */*"));
		TUniquePtr<FHttpServerResponse> Response = CreateJsonHttpResponse(ErrorResponse, 406);
		AddCommonHeaders(*Response, FString(), MCP_DEFAULT_PROTOCOL_VERSION);
		OnComplete(MoveTemp(Response));
		return true;
	}

	if (!RequestHeaderContainsToken(Request, TEXT("Content-Type"), TEXT("application/json")))
	{
		FString ContentTypeHeader;
		TryGetHeaderValue(Request, TEXT("Content-Type"), ContentTypeHeader);
		UE_LOG(LogNeoStackAI, Warning,
			TEXT("MCPServer: Rejecting POST /mcp due to incompatible Content-Type header '%s'"),
			ContentTypeHeader.IsEmpty() ? TEXT("(missing)") : *ContentTypeHeader);
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600,
			TEXT("Unsupported Media Type: Content-Type must be application/json"));
		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(ErrorResponse, bUseSseResponse, 415);
		AddCommonHeaders(*Response, FString(), MCP_DEFAULT_PROTOCOL_VERSION);
		OnComplete(MoveTemp(Response));
		return true;
	}

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-1] Streamable HTTP POST /mcp, body size: %d bytes"), Request.Body.Num());
	PruneExpiredStreamableSessions();

	// Get session ID from header (may be empty for initialize request)
	FString SessionId = GetSessionIdFromHeader(Request);
	FString RequestedProtocolVersion = GetProtocolVersionFromHeader(Request);
	FString NegotiatedProtocolVersion = ResolveProtocolVersion(RequestedProtocolVersion);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-2] Session ID from header: '%s'"), *SessionId);

	FString RequestBody;
	TSharedPtr<FJsonObject> JsonRequest;
	const bool bParsed = ParseJsonRequestBody(Request, RequestBody, JsonRequest);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-3] Request body: %s"), *RequestBody);

	if (!bParsed || !JsonRequest.IsValid())
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("MCPServer: [STREAM-4] JSON parse failed"));
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32700, TEXT("Parse error"));
		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(ErrorResponse, bUseSseResponse, 400);
		AddCommonHeaders(*Response, SessionId, NegotiatedProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	// Extract method
	FString Method;
	JsonRequest->TryGetStringField(TEXT("method"), Method);
	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-5] Method: '%s'"), *Method);

	// MCP 2026-07-28 is a stateless protocol era identified by the reserved
	// request metadata claim. The header is only a cross-check; a malformed body
	// claim must fail as modern instead of falling back to a legacy session.
	FString MethodHeader;
	FString NameHeader;
	TryGetHeaderValue(Request, TEXT("Mcp-Method"), MethodHeader);
	TryGetHeaderValue(Request, TEXT("Mcp-Name"), NameHeader);
	const UE::NeoStack::MCP::FModernValidationResult ModernValidation =
		UE::NeoStack::MCP::ValidateModernRequest(
			JsonRequest,
			RequestedProtocolVersion,
			MethodHeader,
			NameHeader);
	if (ModernValidation.bIsModern)
	{
		if (!ModernValidation.bIsValid)
		{
			TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(
				JsonRequest->TryGetField(TEXT("id")),
				ModernValidation.ErrorCode,
				ModernValidation.ErrorMessage,
				ModernValidation.ErrorData);
			TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(ErrorResponse, bUseSseResponse, 400);
			AddCommonHeaders(*Response, FString(), UE::NeoStack::MCP::ModernProtocolVersion);
			OnComplete(MoveTemp(Response));
			return true;
		}

		return HandleModernHTTPRequest(JsonRequest, OnComplete, bUseSseResponse);
	}

	// Handle initialize specially - create session and return session ID in header
	if (Method == TEXT("initialize"))
	{
		TSharedPtr<FJsonObject> Params;
		if (JsonRequest->HasField(TEXT("params")))
		{
			Params = JsonRequest->GetObjectField(TEXT("params"));
		}
		else
		{
			Params = MakeShared<FJsonObject>();
		}

		FString BodyProtocolVersion;
		if (Params.IsValid() && Params->TryGetStringField(TEXT("protocolVersion"), BodyProtocolVersion) && RequestedProtocolVersion.IsEmpty())
		{
			RequestedProtocolVersion = BodyProtocolVersion;
		}
		NegotiatedProtocolVersion = ResolveProtocolVersion(RequestedProtocolVersion);
		Params->SetStringField(TEXT("protocolVersion"), NegotiatedProtocolVersion);

		// Generate new session ID for this client
		FString NewSessionId = GenerateSessionId();
		{
			FScopeLock Lock(&StreamableSessionLock);
			StreamableSessions.Add(NewSessionId, FPlatformTime::Seconds());
			StreamableSessionProtocols.Add(NewSessionId, NegotiatedProtocolVersion);
			auto Context = MakeStreamableToolUseContext(NewSessionId, Params);
			if (!NeoStackGuidedCheck::IsUniqueEnvelope(RequestBody))
			{
				Context.bBridgeContextReported = false; Context.bGuidedCheckNegotiated = false; Context.BridgeConnectionNonce.Invalidate();
				Context.ReportedFamily = NeoStackGuidedCheck::EClientFamily::Unknown;
				Context.ReportedClientName.Reset(); Context.ReportedClientVersion.Reset();
			}
			// A reconnect retires old guided attribution even when the bounded new
			// context cannot be retained. It does not remove ordinary MCP sessions.
			if (Context.bBridgeContextReported)
				for (auto& Prior : StreamableToolUseContexts)
					if (Prior.Value.BridgeConnectionNonce == Context.BridgeConnectionNonce) Prior.Value.bBridgeContextReported = false;
			if (StreamableToolUseContexts.Num() < MCP_MAX_TOOL_USE_RECORDS)
				StreamableToolUseContexts.Add(NewSessionId, MoveTemp(Context));
			StreamableSessionEvents.FindOrAdd(NewSessionId);
		}

		UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: [STREAM-6] Initialize - created session: %s"), *NewSessionId);

		TSharedPtr<FJsonValue> Id = JsonRequest->TryGetField(TEXT("id"));

		TSharedPtr<FJsonObject> JsonResponse = HandleInitialize(Id, Params);

		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(JsonResponse, bUseSseResponse);
		AddCommonHeaders(*Response, NewSessionId, NegotiatedProtocolVersion);
		OnComplete(MoveTemp(Response));

		UE_LOG(LogNeoStackAI, Log, TEXT("MCPServer: [STREAM-7] Initialize response sent with session ID"));
		return true;
	}

	if (!RequestedProtocolVersion.IsEmpty() && !IsSupportedProtocolVersion(RequestedProtocolVersion))
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600,
			FString::Printf(TEXT("Bad Request: Unsupported protocol version: %s"), *RequestedProtocolVersion));
		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(ErrorResponse, bUseSseResponse, 400);
		AddCommonHeaders(*Response, FString(), MCP_DEFAULT_PROTOCOL_VERSION);
		OnComplete(MoveTemp(Response));
		return true;
	}

	if (SessionId.IsEmpty())
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32602, TEXT("Missing MCP-Session-Id header"));
		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(ErrorResponse, bUseSseResponse, 400);
		AddCommonHeaders(*Response, FString(), NegotiatedProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	bool bSessionExists = false;
	{
		FScopeLock Lock(&StreamableSessionLock);
		bSessionExists = StreamableSessions.Contains(SessionId);
		if (bSessionExists)
		{
			StreamableSessions.Add(SessionId, FPlatformTime::Seconds());
			if (const FString* StoredProtocol = StreamableSessionProtocols.Find(SessionId))
			{
				NegotiatedProtocolVersion = *StoredProtocol;
			}
			else
			{
				StreamableSessionProtocols.Add(SessionId, NegotiatedProtocolVersion);
			}
		}
	}

	if (!bSessionExists)
	{
		TSharedPtr<FJsonObject> ErrorResponse = CreateErrorResponse(nullptr, -32600, TEXT("Session not found"));
		TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(ErrorResponse, bUseSseResponse, 404);
		AddCommonHeaders(*Response, FString(), NegotiatedProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	// Check for tools/call - use async handler with timeout
	if (Method == TEXT("tools/call"))
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-6] Routing to async tools/call handler"));

		TSharedPtr<FJsonValue> Id = JsonRequest->TryGetField(TEXT("id"));

		TSharedPtr<FJsonObject> Params;
		if (JsonRequest->HasField(TEXT("params")))
		{
			Params = JsonRequest->GetObjectField(TEXT("params"));
		}
		else
		{
			Params = MakeShared<FJsonObject>();
		}

		// Wrap OnComplete so streamable HTTP responses get MCP headers exactly once.
		FString CapturedSessionId = SessionId;
		FString CapturedProtocolVersion = NegotiatedProtocolVersion;
		auto WrappedOnComplete = [this, OnComplete, CapturedSessionId, CapturedProtocolVersion](TUniquePtr<FHttpServerResponse> Response)
		{
			AddCommonHeaders(*Response, CapturedSessionId, CapturedProtocolVersion);
			OnComplete(MoveTemp(Response));
		};

		// A later subscriber can use the retained initialize context, but work
		// admitted without a subscriber does not acquire retrospective evidence.
		FString CalledName; if (Params) Params->TryGetStringField(TEXT("name"), CalledName);
		const bool GuidedName = CalledName.Equals(UE::NeoStack::GuidedCheckToolName, ESearchCase::IgnoreCase);
		if (GuidedName && !NeoStackGuidedCheck::IsUniqueEnvelope(RequestBody))
		{
			WrappedOnComplete(CreateStreamableHttpResponse(CreateErrorResponse(Id, -32602,
				TEXT("Copy a fresh check from NeoStack; this check request is ambiguous or too large.")), bUseSseResponse)); return true;
		}
		FMCPToolUseContext UseContext;
		if (OnToolUseObserved.IsBound() || GuidedName) UseContext = CaptureStreamableToolUseContext(SessionId);
		return HandleToolsCallAsync(Id, Params, WrappedOnComplete, bUseSseResponse, false, MoveTemp(UseContext));
	}

	// Process other JSON-RPC requests synchronously
	TSharedPtr<FJsonObject> JsonResponse = ProcessJsonRpcRequest(JsonRequest);

	// For notifications (nullptr response), send 202 Accepted
	if (!JsonResponse.IsValid())
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-7] Notification, sending 202"));
		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(FString(), TEXT("application/json"));
		Response->Code = EHttpServerResponseCodes::Accepted;
		AddCommonHeaders(*Response, SessionId, NegotiatedProtocolVersion);
		OnComplete(MoveTemp(Response));
		return true;
	}

	// Serialize and send response
	FString ResponseStr;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&ResponseStr);
	FJsonSerializer::Serialize(JsonResponse.ToSharedRef(), Writer);

	UE_LOG(LogNeoStackAI, Verbose, TEXT("MCPServer: [STREAM-8] Sending response: %s"), *ResponseStr);

	TUniquePtr<FHttpServerResponse> Response = CreateStreamableHttpResponse(JsonResponse, bUseSseResponse);
	AddCommonHeaders(*Response, SessionId, NegotiatedProtocolVersion);
	OnComplete(MoveTemp(Response));

	return true;
}
