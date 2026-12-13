// Copyright 2025 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MCPTypes.h"
#include "MCPToolUseObservation.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"

class FMCPToolTimeoutScheduler;

/** Delegate for tool execution results with images (for UI display when using ACP) */
DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnMCPToolExecuted, const FString& /*ToolName*/, bool /*bSuccess*/, const FMCPToolResult& /*Result*/);

/** Success-only, game-thread execution evidence; not external-client receipt or onboarding completion. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMCPToolUseObserved, const FMCPToolUseObservation&);

/** Delegate broadcast when a new MCP client completes initialization (tools/list) */
DECLARE_MULTICAST_DELEGATE(FOnMCPClientToolsDiscovered);

/**
 * MCP (Model Context Protocol) Server
 *
 * Exposes Unreal Editor tools to AI agents via HTTP.
 * Supports both protocol eras:
 * - Modern stateless HTTP (MCP 2026-07-28): POST /mcp with request metadata
 * - Streamable HTTP (MCP 2025-03-26 through 2025-11-25): POST /mcp with MCP-Session-Id
 * - Legacy HTTP+SSE (MCP spec 2024-11-05): GET /sse + POST /message
 *
 * Implements the MCP JSON-RPC 2.0 protocol.
 */
class NEOSTACKAI_API FMCPServer
{
public:
	/** Get the singleton instance */
	static FMCPServer& Get();

	/** Delegate broadcast when a tool executes (for capturing images in ACP mode) */
	FOnMCPToolExecuted OnToolExecuted;

	/** Bounded value evidence published after the once-only successful completion gate. */
	FOnMCPToolUseObserved OnToolUseObserved;

	/** GT consumer scope. Pair with IsRunning(); each successful Start creates a new generation. */
	TSharedPtr<NeoStackGuidedCheck::FService> GetGuidedChecks();
	FGuid GetToolUseGeneration() const { check(IsInGameThread()); return ToolUseGeneration; }

	/** Delegate broadcast (on game thread) when a new MCP client discovers tools.
	 *  Used by the chat UI to unblock input after ACP sessions configure MCP. */
	FOnMCPClientToolsDiscovered OnClientToolsDiscovered;

	/** Start the MCP server on the specified port */
	bool Start(int32 Port);

	/** Stop the MCP server */
	void Stop();

	/** Check if the server is running */
	bool IsRunning() const { return bIsRunning; }

	/** Whether any MCP client has completed tools/list discovery */
	bool HasClientDiscoveredTools() const { return bClientDiscoveredTools; }

	/** Get the server port */
	int32 GetPort() const { return ServerPort; }

	/** Bearer token gating non-loopback binds and browser-origin requests (loopback
	 *  non-browser clients are trusted without it — see RejectIfUnauthorized).
	 *  Handed to trusted local peers: our own ACP child agents, the desktop app via the
	 *  authenticated IDE bridge (FLocalClient), and — via the user-private discovery files
	 *  (runtime.json / runtimes.json, see WriteProjectDiscoveryFile) — local MCP connectors
	 *  such as the Claude Desktop / Codex bridge. Regenerated on every editor launch. */
	const FString& GetAuthToken() const { return AuthToken; }

	/** Register a tool that AI agents can call */
	void RegisterTool(const FMCPToolDefinition& Tool);

	/** Unregister a tool by name */
	void UnregisterTool(const FString& ToolName);

	/** Get all registered tools */
	const TMap<FString, FMCPToolDefinition>& GetRegisteredTools() const { return RegisteredTools; }

private:
	FMCPServer();
	~FMCPServer();

	TSharedPtr<NeoStackGuidedCheck::FService> GuidedChecks;
	FGuid GuidedAuthorityGeneration;
	bool IsGuidedSessionCurrent(const NeoStackGuidedCheck::FConnection& Connection) const;
	TUniquePtr<FMCPToolTimeoutScheduler> ToolTimeouts;
	struct FToolResponseState;
	TMap<FGuid, TSharedPtr<FToolResponseState>> ToolResponses;
	bool bToolRequestsStopped = false;
	// Observation capacity is independent of tool/session admission. Overflow stays unobserved.
	TMap<FGuid, FMCPToolUseObservation> ToolUseRequests;
	FGuid ToolUseGeneration = FGuid::NewGuid();
	uint64 ToolUseSequence = 0;
	static FMCPToolUseContext MakeStreamableToolUseContext(const FString& SessionId, const TSharedPtr<FJsonObject>& InitializeParams);
	FMCPToolUseContext CaptureStreamableToolUseContext(const FString& SessionId) const;
	void BeginToolUse(const FGuid& RequestId, const FString& ToolName, FMCPToolUseContext Context, bool bTask);
	void PublishSuccessfulToolUse(const FGuid& RequestId, TSharedPtr<const NeoStackGuidedCheck::FProof> GuidedProof = {});
#if WITH_DEV_AUTOMATION_TESTS
	friend class FMCPServerStopOwnershipTest;
	friend class FMCPServerTaskExpiryOwnershipTest;
	friend class FMCPConnectionReceiptTest;
	friend class FMCPToolUseContextTest;
	friend class FMCPToolUseCompletionTest;
	friend class FMCPToolUseTasksTest;
	friend class FMCPGuidedServerTest;
	// Isolated fixtures exercise the actual deadline worker without editing user preferences.
	TOptional<double> ToolTimeoutSecondsForTest;
#endif

	// Non-copyable
	FMCPServer(const FMCPServer&) = delete;
	FMCPServer& operator=(const FMCPServer&) = delete;

	/** Handle SSE endpoint (GET /sse) - establishes SSE connection (Legacy HTTP+SSE transport) */
	bool HandleSSERequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Handle message endpoint (POST /message) - receives JSON-RPC messages (Legacy HTTP+SSE transport) */
	bool HandleMessageRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Handle Streamable HTTP transport (POST /mcp) - unified endpoint for MCP spec 2025-03-26 */
	bool HandleStreamableHTTPRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Handle Streamable HTTP GET (GET /mcp) - for server-to-client SSE notifications */
	bool HandleStreamableHTTPGet(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Handle CORS preflight (OPTIONS /mcp) - for browser-based clients */
	bool HandleOptionsRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Handle Streamable HTTP session termination (DELETE /mcp) */
	bool HandleStreamableHTTPDelete(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Legacy: Handle incoming HTTP request at /mcp (POST) - redirects to StreamableHTTP handler */
	bool HandleRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Parse JSON-RPC request and dispatch to handler */
	TSharedPtr<FJsonObject> ProcessJsonRpcRequest(const TSharedPtr<FJsonObject>& Request);

	/** MCP Protocol Handlers — Id is preserved as TSharedPtr<FJsonValue> per JSON-RPC 2.0 spec (string, number, or null) */
	TSharedPtr<FJsonObject> HandleInitialize(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params);
	TSharedPtr<FJsonObject> HandleToolsList(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params);
	/** Read-only live identity; both HTTP protocol eras use this same result. */
	TSharedPtr<FJsonObject> HandleConnectionStatus(TSharedPtr<FJsonValue> Id);
	static TSharedPtr<FJsonObject> BuildConnectionStatusResult(const FString& InstanceId, const FString& ProjectDir, const FString& PluginVersion);

	/** Async tool execution with timeout - sends response via callback */
	bool HandleToolsCallAsync(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params, const FHttpResultCallback& OnComplete, bool bUseSseResponse = false, bool bModern = false, FMCPToolUseContext UseContext = {});

	/** Handle a stateless MCP 2026-07-28 request after envelope/header validation */
	bool HandleModernHTTPRequest(const TSharedPtr<FJsonObject>& Request, const FHttpResultCallback& OnComplete, bool bUseSseResponse);

	/** Modern protocol handlers */
	TSharedPtr<FJsonObject> HandleServerDiscover(TSharedPtr<FJsonValue> Id);
	TSharedPtr<FJsonObject> HandleModernToolsList(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params);
	bool HandleModernToolsCallAsTask(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params, const FHttpResultCallback& OnComplete, bool bUseSseResponse);
	TSharedPtr<FJsonObject> HandleModernTaskMethod(const FString& Method, TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Params);
	/** Expiry owns cancellation; explicit time also permits isolated lifecycle tests. */
	int32 PruneExpiredTasks(const FDateTime& Now);

	/** Create JSON-RPC response */
	TSharedPtr<FJsonObject> CreateResponse(TSharedPtr<FJsonValue> Id, TSharedPtr<FJsonObject> Result);
	TSharedPtr<FJsonObject> CreateErrorResponse(TSharedPtr<FJsonValue> Id, int32 Code, const FString& Message);
	TSharedPtr<FJsonObject> CreateErrorResponse(TSharedPtr<FJsonValue> Id, int32 Code, const FString& Message, TSharedPtr<FJsonObject> Data);

	/** Register all exposed tools for the MCP server */
	void RegisterDefaultTools();

	/** Create JSON schema for a tool */
	TSharedPtr<FJsonObject> CreateToolSchema(const FMCPToolDefinition& Tool);

	/** Generate a unique session ID */
	FString GenerateSessionId();

	/** Extract protocol version from MCP-Protocol-Version header */
	FString GetProtocolVersionFromHeader(const FHttpServerRequest& Request);

	/** Return true if protocol version is explicitly supported by this server */
	bool IsSupportedProtocolVersion(const FString& Version) const;

	/** Resolve negotiated protocol version (falls back to default if unsupported/empty) */
	FString ResolveProtocolVersion(const FString& RequestedVersion) const;

	/** Remove stale streamable sessions to avoid unbounded growth */
	void PruneExpiredStreamableSessions();

	/** Queue a JSON-RPC notification event for all active streamable sessions */
	void QueueStreamableNotificationForAllSessions(const TSharedPtr<FJsonObject>& Notification);

	/** Queue a streamable event for a single session and return the event id */
	FString QueueStreamableEventLocked(const FString& SessionId, const FString& PayloadJson);

	/** Generate a unique event id for streamable HTTP replay */
	FString GenerateStreamableEventId();

	struct FQueuedStreamableEvent
	{
		FString EventId;
		FString PayloadJson;
		double CreatedAt = 0.0;
		bool bIsPriming = false;
	};

	struct FTaskStore;

private:
	/** Registered tools */
	TMap<FString, FMCPToolDefinition> RegisteredTools;

	/** HTTP router handle */
	TSharedPtr<IHttpRouter> HttpRouter;

	/** Server port (set by Start()) */
	int32 ServerPort = 0;

	/** Server running state */
	bool bIsRunning = false;

	/** Set to true after the first tools/list response is sent to any client */
	bool bClientDiscoveredTools = false;

	/** Server info */
	FMCPServerInfo ServerInfo;

	/** Server capabilities */
	FMCPServerCapabilities Capabilities;

	/** Route handles for cleanup */
	FHttpRouteHandle SSERouteHandle;
	FHttpRouteHandle MessageRouteHandle;
	FHttpRouteHandle LegacyRouteHandle;
	FHttpRouteHandle StreamableHTTPGetHandle;
	FHttpRouteHandle OptionsRouteHandle;
	FHttpRouteHandle DeleteRouteHandle;

	/** Session counter for generating unique IDs */
	int32 SessionCounter = 0;

	/** Active sessions (for legacy SSE transport) */
	TSet<FString> ActiveSessions;

	/** Streamable HTTP sessions - maps session ID to creation time */
	TMap<FString, double> StreamableSessions;

	/** Negotiated protocol version per streamable HTTP session */
	TMap<FString, FString> StreamableSessionProtocols;

	/** Bounded reported initialize context; same lock and retirement as streamable sessions. */
	TMap<FString, FMCPToolUseContext> StreamableToolUseContexts;

	/** Replayable streamable HTTP SSE events per session */
	TMap<FString, TArray<FQueuedStreamableEvent>> StreamableSessionEvents;

	/** Guards streamable session, protocol, observation-context and event maps */
	mutable FCriticalSection StreamableSessionLock;

	/** Monotonic event id counter for streamable HTTP replay */
	int64 StreamableEventCounter = 0;

	/** In-memory task lifecycle state for the experimental negotiated Tasks extension */
	TUniquePtr<FTaskStore> TaskStore;

	/** Extract session ID from MCP-Session-Id header (case-insensitive) */
	FString GetSessionIdFromHeader(const FHttpServerRequest& Request);

	/** Add CORS and common headers to response */
	void AddCommonHeaders(FHttpServerResponse& Response, const FString& SessionId = FString(), const FString& ProtocolVersion = FString());

	/** Check Origin header for browser CSRF protection. Returns true if request was rejected (403 sent). */
	bool RejectIfBrowserRequest(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Whether the request carries an Origin header (case-insensitive), i.e. came from a browser context. */
	static bool HasOriginHeader(const FHttpServerRequest& Request);

	/** Browser check + bearer-token check. Returns true if the request was rejected (403/401 sent).
	 *  Used by every endpoint except OPTIONS — CORS preflights cannot carry Authorization. */
	bool RejectIfUnauthorized(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** Bearer token generated at Start() when auth is enabled */
	FString AuthToken;

	/** True when the HTTP server is bound to loopback only (the engine default).
	 *  Set at Start() from [HTTPServer.Listeners] DefaultBindAddress. When true,
	 *  local non-browser clients are trusted without the bearer token. */
	bool bBoundLoopback = true;

};
