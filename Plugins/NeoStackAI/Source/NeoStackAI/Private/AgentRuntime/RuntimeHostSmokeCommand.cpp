// Copyright 2026 Betide Studio. All Rights Reserved.

// In-editor smoke test for the shared runtime sidecar path:
//   NSAI.RuntimeHostSmokeTest <agentId> [prompt words...]
//   NSAI.RuntimeHostStop
//
// Spawns neostack-agent-hostd, completes the runtime-host-v1 hello, starts a
// session in the project directory with the plugin's embedded MCP server
// attached (so editor tools reach the agent through the existing HTTP path),
// sends one prompt, and logs every event/session-state frame. This exercises
// the sidecar transport end to end without touching the ACP flow.

#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "ACPSettings.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "AgentRuntime/RuntimeHostClient.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "HAL/IConsoleManager.h"
#include "MCPServer.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"

namespace
{
TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe> GSmokeClient;

FString ResolveSidecarPath()
{
	return FRuntimeHostSessionBridge::ResolveSidecarExecutablePath();
}

TSharedPtr<FJsonObject> BuildEditorMcpServerEntry()
{
	const FMCPServer& Server = FMCPServer::Get();
	if (!Server.IsRunning())
	{
		return nullptr;
	}
	// ACP http-typed MCP server entry (agent-client-protocol McpServerHttp).
	const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
	Entry->SetStringField(TEXT("type"), TEXT("http"));
	Entry->SetStringField(TEXT("name"), TEXT("unreal-editor"));
	Entry->SetStringField(TEXT("url"),
		FString::Printf(TEXT("http://127.0.0.1:%d/mcp"), Server.GetPort()));
	TArray<TSharedPtr<FJsonValue>> Headers;
	{
		const TSharedPtr<FJsonObject> Header = MakeShared<FJsonObject>();
		Header->SetStringField(TEXT("name"), TEXT("Authorization"));
		Header->SetStringField(TEXT("value"),
			FString::Printf(TEXT("Bearer %s"), *Server.GetAuthToken()));
		Headers.Add(MakeShared<FJsonValueObject>(Header));
	}
	Entry->SetArrayField(TEXT("headers"), Headers);
	return Entry;
}

void RunSmokeTest(const TArray<FString>& Args)
{
	const FString SidecarPath = ResolveSidecarPath();
	if (SidecarPath.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Error,
			TEXT("RuntimeHostSmokeTest: no hostd executable found (bundled binary missing; set the settings override or NEOSTACK_HOSTD_PATH)"));
		return;
	}
	const FString AgentId = Args.Num() > 0 ? Args[0] : TEXT("claude-code");
	FString PromptText = TEXT("Reply with the single word: pong");
	if (Args.Num() > 1)
	{
		PromptText = FString::Join(TArray<FString>(Args.GetData() + 1, Args.Num() - 1), TEXT(" "));
	}

	if (GSmokeClient.IsValid())
	{
		GSmokeClient->Disconnect();
		GSmokeClient.Reset();
	}
	GSmokeClient = MakeShared<FRuntimeHostClient, ESPMode::ThreadSafe>();

	GSmokeClient->OnSessionEvent.AddLambda([](const FString& SessionId, TSharedPtr<FJsonObject> Record)
	{
		FString Kind;
		if (Record.IsValid())
		{
			Record->TryGetStringField(TEXT("kind"), Kind);
		}
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostSmokeTest[%s]: event kind=%s"), *SessionId, *Kind);
	});
	GSmokeClient->OnSessionState.AddLambda([](const FString& SessionId, TSharedPtr<FJsonObject> Frame)
	{
		FString RuntimeState, TurnState;
		Frame->TryGetStringField(TEXT("runtimeState"), RuntimeState);
		Frame->TryGetStringField(TEXT("turnState"), TurnState);
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostSmokeTest[%s]: state runtime=%s turn=%s"),
			*SessionId, *RuntimeState, *TurnState);
	});
	GSmokeClient->OnFatal.AddLambda([](const FString& Code, const FString& Message)
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostSmokeTest: fatal %s: %s"), *Code, *Message);
	});

	const FString SessionId = FString::Printf(TEXT("smoke-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
	GSmokeClient->OnConnected.AddLambda([SessionId, AgentId, PromptText]()
	{
		UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostSmokeTest: connected; starting session %s on %s"),
			*SessionId, *AgentId);
		const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->SetStringField(TEXT("sessionId"), SessionId);
		Params->SetStringField(TEXT("agentId"), AgentId);
		Params->SetStringField(TEXT("cwd"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		if (const TSharedPtr<FJsonObject> McpEntry = BuildEditorMcpServerEntry())
		{
			TArray<TSharedPtr<FJsonValue>> Servers;
			Servers.Add(MakeShared<FJsonValueObject>(McpEntry));
			Params->SetArrayField(TEXT("mcpServers"), Servers);
		}
		GSmokeClient->SendRequest(TEXT("session.start"), Params,
			[SessionId, PromptText](bool bOk, TSharedPtr<FJsonObject> Payload)
			{
				if (!bOk)
				{
					FString Message;
					if (Payload.IsValid())
					{
						Payload->TryGetStringField(TEXT("message"), Message);
					}
					UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostSmokeTest: session.start failed: %s"), *Message);
					return;
				}
				UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostSmokeTest: session started; sending prompt"));
				const TSharedPtr<FJsonObject> PromptParams = MakeShared<FJsonObject>();
				PromptParams->SetStringField(TEXT("sessionId"), SessionId);
				PromptParams->SetStringField(TEXT("commandId"),
					FString::Printf(TEXT("smoke-prompt-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short)));
				TArray<TSharedPtr<FJsonValue>> Content;
				{
					const TSharedPtr<FJsonObject> Block = MakeShared<FJsonObject>();
					Block->SetStringField(TEXT("type"), TEXT("text"));
					Block->SetStringField(TEXT("text"), PromptText);
					Content.Add(MakeShared<FJsonValueObject>(Block));
				}
				PromptParams->SetArrayField(TEXT("content"), Content);
				GSmokeClient->SendRequest(TEXT("session.prompt"), PromptParams,
					[](bool bPromptOk, TSharedPtr<FJsonObject> PromptPayload)
					{
						UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostSmokeTest: prompt %s"),
							bPromptOk ? TEXT("accepted") : TEXT("REJECTED"));
					});
			},
			/*TimeoutSeconds=*/120.0f);
	});

	FRuntimeHostClient::FLaunchConfig Config;
	Config.ExecutablePath = SidecarPath;
	Config.StateRoot = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStack"), TEXT("RuntimeHost"));
	Config.ClientVersion = TEXT("smoke-test");
	FString Error;
	if (!GSmokeClient->Connect(Config, &Error))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeHostSmokeTest: %s"), *Error);
		GSmokeClient.Reset();
	}
}

void EnsureSmokeDelegateLogging()
{
	static bool bSubscribed = false;
	if (bSubscribed)
	{
		return;
	}
	bSubscribed = true;
	{
		FACPAgentManager& Manager = FACPAgentManager::Get();
		Manager.OnAgentStateChanged.AddLambda(
			[](const FString& SessionId, const FString& Agent, EACPClientState State, const FString& Message)
			{
				UE_LOG(LogNeoStackAI, Log, TEXT("BridgeSmoke[%s]: state=%d %s"),
					*SessionId, static_cast<int32>(State), *Message);
			});
		Manager.OnAgentMessage.AddLambda(
			[](const FString& SessionId, const FString& Agent, const FACPSessionUpdate& Update)
			{
				UE_LOG(LogNeoStackAI, Log, TEXT("BridgeSmoke[%s]: message type=%d text=%.60s"),
					*SessionId, static_cast<int32>(Update.UpdateType), *Update.TextChunk);
			});
		Manager.OnAgentPromptComplete.AddLambda(
			[](const FString& SessionId, const FString& Agent, const FString& StopReason)
			{
				UE_LOG(LogNeoStackAI, Log, TEXT("BridgeSmoke[%s]: PROMPT COMPLETE stop=%s"),
					*SessionId, *StopReason);
				// Cache dump: every per-session surface the UI reads. A zero
				// here for a capability the agent advertises means a wire
				// field is being dropped somewhere.
				FRuntimeHostSessionBridge& Bridge = FRuntimeHostSessionBridge::Get();
				const FACPSessionModelState Models = Bridge.GetModelState(SessionId);
				const FACPSessionModeState Modes = Bridge.GetModeState(SessionId);
				const TArray<TSharedPtr<FJsonValue>> Config = Bridge.GetConfigOptions(SessionId);
				UE_LOG(LogNeoStackAI, Log,
					TEXT("BridgeSmoke[%s]: STATE DUMP models=%d currentModel=%s modes=%d currentMode=%s configOptions=%d reasoningControl=%d reasoningEffort=%s"),
					*SessionId,
					Models.AvailableModels.Num(), *Models.CurrentModelId,
					Modes.AvailableModes.Num(), *Modes.CurrentModeId,
					Config.Num(),
					Bridge.SupportsReasoningControl(SessionId) ? 1 : 0,
					*Bridge.GetReasoningEffort(SessionId));
			});
		Manager.OnAgentError.AddLambda(
			[](const FString& SessionId, const FString& Agent, int32 Code, const FString& Message)
			{
				UE_LOG(LogNeoStackAI, Error, TEXT("BridgeSmoke[%s]: ERROR %d %s"),
					*SessionId, Code, *Message);
			});
		// Auto-answer permission requests with the first allow option, so a
		// tool-using prompt proves the whole permission loop headlessly.
		Manager.OnAgentPermissionRequest.AddLambda(
			[](const FString& SessionId, const FString& Agent, const FACPPermissionRequest& Request)
			{
				FString AllowOptionId;
				for (const FACPPermissionOption& Option : Request.Options)
				{
					if (Option.Kind.StartsWith(TEXT("allow")))
					{
						AllowOptionId = Option.OptionId;
						break;
					}
				}
				UE_LOG(LogNeoStackAI, Log,
					TEXT("BridgeSmoke[%s]: PERMISSION REQUEST %s (%s) -> answering %s"),
					*SessionId, *Request.RequestId, *Request.ToolCall.Title, *AllowOptionId);
				if (!AllowOptionId.IsEmpty())
				{
					// Use the production click path: the agent-scoped manager
					// responder resolves runtime-host sessions via the
					// bridge's permission index.
					FACPAgentManager::Get().RespondToPermissionRequest(
						Agent, Request.RequestId, AllowOptionId, nullptr);
				}
			});
		Manager.OnAgentPermissionResolved.AddLambda(
			[](const FString& SessionId, const FString& Agent, const FString& RequestId, const FString& OptionId)
			{
				UE_LOG(LogNeoStackAI, Log, TEXT("BridgeSmoke[%s]: PERMISSION RESOLVED %s -> %s"),
					*SessionId, *RequestId, *OptionId);
			});
	}
}

/**
 * Drives the full dispatch path end to end: service runtime-kind
 * selection -> bridge -> sidecar -> shared parser -> FACPAgentManager
 * delegates.
 *   NSAI.RuntimeBridgeSmokeTest <agentId> [prompt...]
 */
void RunBridgeSmokeTest(const TArray<FString>& Args)
{
	if (!FRuntimeHostSessionBridge::IsEnabled())
	{
		UE_LOG(LogNeoStackAI, Error,
			TEXT("RuntimeBridgeSmokeTest: no hostd executable found (bundled binary missing; set the settings override or NEOSTACK_HOSTD_PATH)"));
		return;
	}
	const FString AgentName = Args.Num() > 0 ? Args[0] : TEXT("claude-code");
	FString PromptText = TEXT("Reply with the single word: pong");
	if (Args.Num() > 1)
	{
		PromptText = FString::Join(TArray<FString>(Args.GetData() + 1, Args.Num() - 1), TEXT(" "));
	}

	EnsureSmokeDelegateLogging();

	FNeoStackAgentRuntimeService& Service = FNeoStackAgentRuntimeService::Get();
	const FString SessionId = FString::Printf(TEXT("bridge-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
	UE_LOG(LogNeoStackAI, Log, TEXT("BridgeSmoke: runtime kind for %s = %d"),
		*AgentName, static_cast<int32>(Service.GetRuntimeKindForAgent(AgentName)));

	FNeoStackAgentRuntimeCreateOptions Options;
	Options.SessionId = SessionId;
	Options.AgentName = AgentName;
	Options.WorkingDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	if (!Service.CreateSession(Options))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("BridgeSmoke: CreateSession failed"));
		return;
	}
	UE_LOG(LogNeoStackAI, Log, TEXT("BridgeSmoke: session %s created; sending prompt"), *SessionId);

	FACPAgentPrompt Prompt;
	Prompt.Text = PromptText;
	FString Error;
	if (!Service.SendPrompt(SessionId, AgentName, Prompt, &Error))
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("BridgeSmoke: SendPrompt failed: %s"), *Error);
	}
}


/**
 * Exercises the runtime-owned chat model across processes: refreshes the
 * runtime chat list, resumes the newest chat (journal replay + provider
 * resume), then asks a continuity question a fresh process could only
 * answer if replay and resume both worked.
 *   NSAI.RuntimeResumeSmokeTest
 */
void RunResumeSmokeTest(const TArray<FString>&)
{
	if (!FRuntimeHostSessionBridge::IsEnabled())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("RuntimeResumeSmokeTest: no hostd executable found"));
		return;
	}
	EnsureSmokeDelegateLogging();
	FRuntimeHostSessionBridge::Get().RefreshChatList();
	// Poll until the async list lands, then resume the newest chat.
	static FTSTicker::FDelegateHandle WaitHandle;
	WaitHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		const TArray<FRuntimeHostSessionBridge::FRuntimeChatSummary>& Chats =
			FRuntimeHostSessionBridge::Get().GetCachedChats();
		if (Chats.Num() == 0)
		{
			return true; // keep waiting
		}
		const FRuntimeHostSessionBridge::FRuntimeChatSummary& Newest = Chats[0];
		UE_LOG(LogNeoStackAI, Log, TEXT("ResumeSmoke: %d runtime chats; resuming %s (%s, title '%s')"),
			Chats.Num(), *Newest.SessionId, *Newest.AgentName, *Newest.Title);

		FACPSessionManager::Get().ResumeSession(Newest.SessionId);
		if (FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(Newest.SessionId))
		{
			Session->Metadata.AgentName = Newest.AgentName;
		}
		FNeoStackAgentRuntimeResumeOptions Options;
		Options.SessionId = Newest.SessionId;
		Options.AgentName = Newest.AgentName;
		Options.WorkingDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		const FNeoStackAgentRuntimeResumeResult Result =
			FNeoStackAgentRuntimeService::Get().ResumeSession(Options);
		UE_LOG(LogNeoStackAI, Log, TEXT("ResumeSmoke: resume started=%d loading=%d %s"),
			Result.bStarted, Result.bLoading, *Result.Error);
		if (!Result.bStarted)
		{
			return false;
		}
		// Give replay + provider resume a moment, then log the replayed
		// transcript size and ask the continuity question.
		const FString SessionId = Newest.SessionId;
		const FString AgentName = Newest.AgentName;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[SessionId, AgentName](float)
		{
			const FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(SessionId);
			if (!Session || Session->bIsLoadingHistory)
			{
				return true; // still replaying
			}
			UE_LOG(LogNeoStackAI, Log, TEXT("ResumeSmoke: REPLAYED %d message(s); sending continuity prompt"),
				Session->Messages.Num());
			FACPAgentPrompt Prompt;
			Prompt.Text = TEXT("In one short line: what exact word did I ask you to reply with earlier in this conversation?");
			FString Error;
			if (!FNeoStackAgentRuntimeService::Get().SendPrompt(SessionId, AgentName, Prompt, &Error))
			{
				UE_LOG(LogNeoStackAI, Error, TEXT("ResumeSmoke: prompt failed: %s"), *Error);
			}
			return false;
		}), 0.5f);
		return false; // stop the list-wait ticker
	}), 0.25f);
}

FAutoConsoleCommand GRuntimeResumeSmokeTestCommand(
	TEXT("NSAI.RuntimeResumeSmokeTest"),
	TEXT("Resume the newest runtime chat with replay and ask a continuity question"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RunResumeSmokeTest));

FAutoConsoleCommand GRuntimeBridgeSmokeTestCommand(
	TEXT("NSAI.RuntimeBridgeSmokeTest"),
	TEXT("Smoke-test the production shared-runtime dispatch: NSAI.RuntimeBridgeSmokeTest <agentId> [prompt...]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RunBridgeSmokeTest));

FAutoConsoleCommand GRuntimeHostSmokeTestCommand(
	TEXT("NSAI.RuntimeHostSmokeTest"),
	TEXT("Smoke-test the shared runtime sidecar: NSAI.RuntimeHostSmokeTest <agentId> [prompt...]"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RunSmokeTest));

FAutoConsoleCommand GRuntimeHostStopCommand(
	TEXT("NSAI.RuntimeHostStop"),
	TEXT("Stop the shared runtime sidecar smoke-test client"),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		if (GSmokeClient.IsValid())
		{
			GSmokeClient->Disconnect();
			GSmokeClient.Reset();
			UE_LOG(LogNeoStackAI, Log, TEXT("RuntimeHostStop: client stopped"));
		}
	}));
}
