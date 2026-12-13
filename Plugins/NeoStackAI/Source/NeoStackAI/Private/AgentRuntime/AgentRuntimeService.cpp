// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AgentRuntime/AgentRuntimeService.h"

#include "ACPAgentManager.h"
#include "ACPSessionManager.h"
#include "ACPSettings.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "Chat/ChatModelRegistry.h"
#include "Chat/ChatSessionManager.h"
#include "Chat/ChatStore.h"
#include "Misc/Paths.h"
#include "NeoStackAIModule.h"

FNeoStackAgentRuntimeService& FNeoStackAgentRuntimeService::Get()
{
	static FNeoStackAgentRuntimeService Instance;
	return Instance;
}

namespace
{
FString BuildChatGatewayRuntimePayload(const FChatSessionAttachOptions& Options)
{
	const FString EscapedModelId = Options.PrefixedModelId.ReplaceCharWithEscapedChar();
	const FString EscapedReasoning = Options.ReasoningLevel.ReplaceCharWithEscapedChar();
	return FString::Printf(TEXT("{\"modelId\":\"%s\",\"reasoning\":\"%s\"}"),
		*EscapedModelId,
		*EscapedReasoning);
}

FChatSessionAttachOptions BuildChatGatewayAttachOptions(const FString& AgentName, const FString& StoredModelId = FString())
{
	FChatSessionAttachOptions Options;
	Options.PrefixedModelId = StoredModelId;

	if (const UACPSettings* Settings = UACPSettings::Get())
	{
		// Prefer the model last picked in this agent's own pane over the global
		// registry selection, so e.g. a NeoStack Cloud pane doesn't inherit an
		// Ollama selection made in the Local & BYOK pane (or vice versa).
		if (Options.PrefixedModelId.IsEmpty())
		{
			Options.PrefixedModelId = Settings->GetSavedModelForAgent(AgentName);
		}
		Options.ReasoningLevel = Settings->GetSavedReasoningForAgent(AgentName);
	}

	if (Options.PrefixedModelId.IsEmpty())
	{
		Options.PrefixedModelId = FChatModelRegistry::Get().GetSelectedModel();
	}

	return Options;
}
}

ENeoStackAgentRuntimeKind FNeoStackAgentRuntimeService::GetRuntimeKindForAgent(const FString& AgentName) const
{
	if (AgentName.IsEmpty())
	{
		return ENeoStackAgentRuntimeKind::Unknown;
	}

	const FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	if (AgentMgr.IsChatGatewayAgent(AgentName))
	{
		return ENeoStackAgentRuntimeKind::ChatGateway;
	}
	return ENeoStackAgentRuntimeKind::RuntimeHost;
}

bool FNeoStackAgentRuntimeService::HasLiveSession(const FString& SessionId) const
{
	if (SessionId.IsEmpty())
	{
		return false;
	}

	if (FChatSessionManager::Get().HasSession(SessionId))
	{
		return true;
	}

	// A session that is merely registered but has no living transport must not
	// count as live.
	return FRuntimeHostSessionBridge::Get().HasLiveSession(SessionId);
}

bool FNeoStackAgentRuntimeService::CreateSession(const FNeoStackAgentRuntimeCreateOptions& Options)
{
	if (Options.SessionId.IsEmpty() || Options.AgentName.IsEmpty())
	{
		return false;
	}

	FACPAgentManager& AgentMgr = FACPAgentManager::Get();

	AgentMgr.RegisterSession(Options.SessionId, Options.AgentName);
	FString RegistryId;
	{
		FACPAgentConfig Config;
		if (AgentMgr.GetAgentConfig(Options.AgentName, Config))
		{
			RegistryId = Config.RegistryId;
		}
	}

	if (AgentMgr.IsChatGatewayAgent(Options.AgentName))
	{
		const FChatSessionAttachOptions AttachOptions = BuildChatGatewayAttachOptions(Options.AgentName);
		FACPSessionManager::Get().QueueProviderBinding(
			Options.SessionId, Options.AgentName, TEXT("chat_gateway"), RegistryId, TEXT("{}"),
			BuildChatGatewayRuntimePayload(AttachOptions),
			TEXT("active"));
		const bool bAttached = FChatSessionManager::Get().AttachSession(Options.SessionId, AttachOptions);
		return bAttached;
	}

	FACPSessionManager::Get().QueueProviderBinding(
		Options.SessionId, Options.AgentName, TEXT("runtime_host"), RegistryId,
		FString::Printf(TEXT("{\"sessionId\":\"%s\"}"), *Options.SessionId),
		TEXT("{}"), TEXT("active"));
	FString BridgeError;
	const bool bStarted = FRuntimeHostSessionBridge::Get().CreateSession(
		Options.SessionId, Options.AgentName, Options.WorkingDirectory, &BridgeError, Options.RequestedAuthMethod);
	if (!bStarted)
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("AgentRuntimeService: shared-runtime session failed: %s"),
			*BridgeError);
		// Surface the failure the moment the chat is created (antivirus
		// quarantine of the sidecar, missing binary, dead pipe) instead of
		// waiting for the first message to bounce.
		const FString UserMessage = FString::Printf(
			TEXT("Couldn't start the local agent runtime: %s"), *BridgeError);
		AgentMgr.OnAgentStateChanged.Broadcast(
			Options.SessionId, Options.AgentName, EACPClientState::Error, UserMessage);
		AgentMgr.OnAgentError.Broadcast(Options.SessionId, Options.AgentName, -1, UserMessage);
	}
	return bStarted;
}

FNeoStackAgentRuntimeResumeResult FNeoStackAgentRuntimeService::ResumeSession(const FNeoStackAgentRuntimeResumeOptions& Options)
{
	FNeoStackAgentRuntimeResumeResult Result;
	if (Options.SessionId.IsEmpty() || Options.AgentName.IsEmpty())
	{
		Result.Error = TEXT("Missing session id or agent name");
		return Result;
	}

	FACPAgentManager& AgentMgr = FACPAgentManager::Get();
	const FString WorkingDirectory = Options.WorkingDirectory.IsEmpty() ? FPaths::ProjectDir() : Options.WorkingDirectory;

	FString RegistryId;
	{
		FACPAgentConfig Config;
		if (AgentMgr.GetAgentConfig(Options.AgentName, Config))
		{
			RegistryId = Config.RegistryId;
		}
	}

	if (AgentMgr.IsChatGatewayAgent(Options.AgentName))
	{
		return AttachStoredMessages(FNeoStackChatStore::Get(), Options.SessionId,
			[&](TArray<FACPChatMessage>&& Messages)
			{
				AgentMgr.RegisterSession(Options.SessionId, Options.AgentName);
				FACPSessionMetadata StoredMetadata;
				FNeoStackChatStore::Get().LoadSession(Options.SessionId, StoredMetadata);
				FChatSessionAttachOptions AttachOptions = BuildChatGatewayAttachOptions(Options.AgentName, StoredMetadata.ModelId);
				AttachOptions.RestoredMessages = MoveTemp(Messages);
				FACPSessionManager::Get().QueueProviderBinding(
					Options.SessionId, Options.AgentName, TEXT("chat_gateway"), RegistryId, TEXT("{}"),
					BuildChatGatewayRuntimePayload(AttachOptions), TEXT("active"));
				return FChatSessionManager::Get().AttachSession(Options.SessionId, AttachOptions);
			});
	}

	AgentMgr.RegisterSession(Options.SessionId, Options.AgentName);
	FACPSessionManager::Get().QueueProviderBinding(
		Options.SessionId, Options.AgentName, TEXT("runtime_host"), RegistryId,
		FString::Printf(TEXT("{\"sessionId\":\"%s\"}"), *Options.SessionId),
		TEXT("{}"), TEXT("active"));
	FString BridgeError;
	Result.bStarted = FRuntimeHostSessionBridge::Get().ResumeSession(
		Options.SessionId, Options.AgentName, WorkingDirectory, &BridgeError);
	Result.bLoading = Result.bStarted;
	if (!Result.bStarted)
	{
		Result.Error = BridgeError;
	}
	return Result;
}

FNeoStackAgentRuntimeResumeResult FNeoStackAgentRuntimeService::AttachStoredMessages(FNeoStackChatStore& Store,
	const FString& SessionId, TFunctionRef<bool(TArray<FACPChatMessage>&&)> Attach)
{
	FNeoStackAgentRuntimeResumeResult Result;
	TArray<FACPChatMessage> Messages;
	ENeoStackStoredMessagesRead Read;
	Store.LoadMessages(SessionId, Messages, &Read);
	if (Read == ENeoStackStoredMessagesRead::Error)
	{
		Result.Error = TEXT("Saved history could not be read. It has been kept unchanged. Retry opening this chat, or start a new chat.");
		return Result;
	}
	Result.bStarted = Attach(MoveTemp(Messages));
	if (!Result.bStarted) Result.Error = TEXT("The agent could not reconnect to this chat. Try opening it again.");
	return Result;
}

bool FNeoStackAgentRuntimeService::SendPrompt(const FString& SessionId, const FString& AgentName, const FACPAgentPrompt& Prompt, FString* OutError)
{
	if (SessionId.IsEmpty() || Prompt.Text.IsEmpty())
	{
		if (OutError) *OutError = TEXT("Session and prompt text are required.");
		return false;
	}

	if (FChatSessionManager::Get().HasSession(SessionId))
	{
		return FChatSessionManager::Get().SendPrompt(SessionId, Prompt, OutError);
	}

	if (FRuntimeHostSessionBridge::Get().HasLiveSession(SessionId))
	{
		return FRuntimeHostSessionBridge::Get().SendPrompt(SessionId, Prompt, OutError);
	}

	if (OutError) *OutError = TEXT("The agent runtime is not connected to this session.");
	return false;
}

bool FNeoStackAgentRuntimeService::CancelPrompt(const FString& SessionId)
{
	if (SessionId.IsEmpty())
	{
		return false;
	}

	if (FChatSessionManager::Get().HasSession(SessionId))
	{
		FChatSessionManager::Get().CancelPrompt(SessionId);
		return true;
	}

	if (FRuntimeHostSessionBridge::Get().HasLiveSession(SessionId))
	{
		return FRuntimeHostSessionBridge::Get().CancelPrompt(SessionId);
	}

	return false;
}

void FNeoStackAgentRuntimeService::CloseSession(const FString& SessionId)
{
	if (SessionId.IsEmpty())
	{
		return;
	}

	FRuntimeHostSessionBridge::Get().CloseSession(SessionId);
	FChatSessionManager::Get().CloseSession(SessionId);
	FACPAgentManager::Get().UnregisterSession(SessionId);
}
