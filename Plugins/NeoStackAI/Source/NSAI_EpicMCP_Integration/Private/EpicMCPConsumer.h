// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Consume Epic MCP tools and resources through IModelContextProtocolModule with NeoStack's
// allow-list policy, the shared single-flight guard and a ticker timeout.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Templates/Function.h"

namespace NSAIEpicMCPConsumer
{
	using FCallComplete = TFunction<void(const TSharedRef<FJsonObject>& Result)>;

	/** Source classification for a tool name: epic_meta | tool_library | neostack | other. */
	FString ClassifySource(const FString& ToolName);

	/** Policy with the configured settings lists. Discovery never calls this. */
	bool IsCallAllowed(const FString& ToolName, FString& OutReason);
	/** Policy with explicit lists (tests, scoped overrides). */
	bool IsCallAllowedWith(const FString& ToolName, const TArray<FString>& Allowed, const TArray<FString>& Blocked, FString& OutReason);

	/** {ok, available, tools:[{name, description, source, execution_allowed, policy_reason?, input_schema?, output_schema?}]} */
	TSharedRef<FJsonObject> List(bool bIncludeSchema);
	/** {ok, name, description, source, input_schema, output_schema?, execution_allowed, policy_reason?} */
	TSharedRef<FJsonObject> Describe(const FString& ToolName);
	/** {ok, resources:[{uri, name?, title?, description?, mime_type?, provider}]} */
	TSharedRef<FJsonObject> Resources();
	/** {ok, uri, mime_type?, text?, blob_base64?, truncated, provider} */
	TSharedRef<FJsonObject> ReadResource(const FString& Uri, int32 MaxBytes);

	/**
	 * Async call. Refuses by policy or when the single-flight guard is held, otherwise runs
	 * Tool->RunAsync with a synthetic request id and normalises the MCP result to
	 * {ok, tool_name, is_error, text, structured?, content[], elapsed_seconds}. OnComplete
	 * always fires exactly once on the game thread. TimeoutSeconds <= 0 uses the setting.
	 */
	void Call(const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments, float TimeoutSeconds, FCallComplete OnComplete);

	/** Cancel NeoStack's wait for an in-flight call (best-effort CancelAsync on the tool). */
	void CancelAll();
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
