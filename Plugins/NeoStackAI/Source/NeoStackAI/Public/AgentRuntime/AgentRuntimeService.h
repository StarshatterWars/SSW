// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"

class FNeoStackChatStore;

enum class ENeoStackAgentRuntimeKind : uint8
{
	Unknown,
	ChatGateway,
	/** The shared NeoStack runtime sidecar (neostack-agent-hostd) speaking
	 *  runtime-host-v1 — the only transport for ACP agents. */
	RuntimeHost
};

struct NEOSTACKAI_API FNeoStackAgentRuntimeCreateOptions
{
	FString SessionId;
	FString AgentName;
	FString WorkingDirectory;
	/** Explicit one-shot account intent; never persisted or inherited by ordinary chats. */
	FString RequestedAuthMethod;
};

struct NEOSTACKAI_API FNeoStackAgentRuntimeResumeOptions
{
	FString SessionId;
	FString AgentName;
	FString WorkingDirectory;
};

struct NEOSTACKAI_API FNeoStackAgentRuntimeResumeResult
{
	bool bStarted = false;
	bool bLoading = false;
	FString Error;
};

/**
 * Provider-shaped runtime facade for live agent interactions.
 *
 * Callers deal in NeoStack session IDs.
 * This service owns the transport split underneath those sessions: Chat
 * Gateway providers and the shared runtime sidecar (every ACP agent).
 */
class NEOSTACKAI_API FNeoStackAgentRuntimeService
{
public:
	static FNeoStackAgentRuntimeService& Get();

	ENeoStackAgentRuntimeKind GetRuntimeKindForAgent(const FString& AgentName) const;
	bool HasLiveSession(const FString& SessionId) const;

	bool CreateSession(const FNeoStackAgentRuntimeCreateOptions& Options);
	FNeoStackAgentRuntimeResumeResult ResumeSession(const FNeoStackAgentRuntimeResumeOptions& Options);
	/** Returns true once the prompt has been accepted by a live runtime. */
	bool SendPrompt(const FString& SessionId, const FString& AgentName, const FACPAgentPrompt& Prompt, FString* OutError = nullptr);
	/** Returns true once cancellation has been accepted by a live runtime. */
	bool CancelPrompt(const FString& SessionId);
	void CloseSession(const FString& SessionId);

private:
	friend class FNativePromptPresentationReadAdmissionTest;
	/** Read admission precedes every gateway attachment side effect. The callback
	 * receives an owned valid transcript or genuinely absent history, never a failed decode. */
	static FNeoStackAgentRuntimeResumeResult AttachStoredMessages(FNeoStackChatStore& Store, const FString& SessionId,
		TFunctionRef<bool(TArray<FACPChatMessage>&&)> Attach);
	FNeoStackAgentRuntimeService() = default;
};
