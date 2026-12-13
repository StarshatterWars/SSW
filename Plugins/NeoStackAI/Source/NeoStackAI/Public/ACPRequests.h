// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

/**
 * Shared prompt assembly for the runtime-host bridge.
 *
 * The runtime sidecar owns every other ACP wire shape; what stays in C++ is
 * how a user turn is composed (system-prompt block per the agent's delivery
 * mode, attachment context blocks, then the user text).
 */
namespace ACPRequests
{
	/** Plain text content block ({type:"text", text}). */
	NEOSTACKAI_API TSharedRef<FJsonObject> MakeTextContentBlock(const FString& Text);

	/**
	 * The full user-prompt content array: optional system-prompt block (per
	 * the agent's delivery mode and whether this is the session's first
	 * prompt), attachment blocks, then the user text.
	 */
	NEOSTACKAI_API TArray<TSharedPtr<FJsonValue>> BuildPromptContent(
		const FString& AgentName,
		const struct FACPAgentPrompt& Prompt,
		bool bFirstPromptInSession);
}
