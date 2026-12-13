// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tools/NeoStackToolBase.h"

/**
 * `epic_mcp` MCP tool: NeoStack-side mirror of the epic_mcp Lua global.
 * {action: status|list|describe|call|resources|read_resource|publish|unpublish|help,
 *  tool_name?, arguments?{}, uri?, tools?[], include_schema?, max_bytes?, timeout_seconds?, skill_resources?}
 *
 * Declared in both build branches: without the integration it answers a structured
 * {available:false, error} so callers never hit a missing tool.
 */
class FEpicMCPBridgeTool : public FNeoStackToolBase
{
public:
	virtual FString GetName() const override { return TEXT("epic_mcp"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual void Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& OnComplete) override;
	virtual bool IsSynchronous() const override { return false; }
	/**
	 * FNeoStackToolBase carries one safety classification per tool, not per action, and this tool
	 * multiplexes read-only discovery (status/list/describe/resources/read_resource/help) with
	 * mutating actions (call runs an Epic tool; publish/unpublish change what Epic's unauthenticated
	 * server serves). The whole tool therefore takes the conservative classification; the
	 * epic_mcp Lua global is the confirmation-free path for discovery from a script.
	 */
	virtual bool IsReadOnly() const override { return false; }
	virtual bool RequiresConfirmation() const override { return true; }

	/** JSON returned when the integration is compiled out or Epic's plugin is absent. */
	static FString MakeUnavailableJson();
};
