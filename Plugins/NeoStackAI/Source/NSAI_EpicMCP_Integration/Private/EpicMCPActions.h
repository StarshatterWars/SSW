// Copyright 2026 Betide Studio. All Rights Reserved.
//
// One action dispatcher shared by the epic_mcp MCP tool and the epic_mcp Lua global.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Templates/Function.h"

namespace NSAIEpicMCPActions
{
	/** Result is a JSON object for every action except 'help', which yields a JSON string. */
	using FActionComplete = TFunction<void(bool bOk, const TSharedRef<FJsonValue>& Result)>;

	/** Args: {action, tool_name?, arguments?, uri?, tools?[], include_schema?, max_bytes?, timeout_seconds?, skill_resources?}. Fires OnComplete exactly once on the game thread. */
	void Run(const TSharedPtr<FJsonObject>& Args, FActionComplete OnComplete);

	const TArray<FString>& ActionNames();
	FString HelpText();
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
