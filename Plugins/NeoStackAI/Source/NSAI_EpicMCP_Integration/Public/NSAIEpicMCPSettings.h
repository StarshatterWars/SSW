// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "NSAIEpicMCPSettings.generated.h"

/**
 * Per-user opt-in policy for the Epic MCP server interop.
 *
 * Publishing is OFF by default: Epic's server (UE 5.8 ModelContextProtocol plugin) only
 * checks the Origin header, has no bearer auth and no confirmation semantics, so exposing
 * `neostack_execute_script` there hands arbitrary editor Lua to any local process that
 * can reach the port. The consume direction is allow-listed with the same fail-closed
 * wildcard rules as the ue_toolsets bridge (UEToolsetsBridgePolicy.h).
 *
 * This class is reflected on every engine version so the settings page exists even where
 * the integration compiled to a stub (5.5-5.7); the verbs then report "unsupported".
 */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "NeoStack AI - Epic MCP"))
class NSAI_EPICMCP_INTEGRATION_API UNSAIEpicMCPSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UNSAIEpicMCPSettings();

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	static const UNSAIEpicMCPSettings* Get() { return GetDefault<UNSAIEpicMCPSettings>(); }

	/** Publish NeoStack tools into Epic's MCP server at startup. Default off; read the tooltip before enabling. */
	UPROPERTY(config, EditAnywhere, Category = "Publish", meta = (DisplayName = "Publish NeoStack Tools To Epic MCP",
		ToolTip = "When enabled, the tools listed below are added to Epic's in-editor MCP server (UE 5.8 ModelContextProtocol plugin) as neostack_<name>. Epic's server has no bearer token and no confirmation prompt, so neostack_execute_script becomes reachable by any local process that can open the Epic port. Leave off unless you run Epic's server deliberately."))
	bool bPublishNeoStackTools = false;

	/** Which NeoStack surfaces to publish. Keys: execute_script, help, list_skills, get_skill, list_integrations, status. */
	UPROPERTY(config, EditAnywhere, Category = "Publish", meta = (DisplayName = "Published Tools",
		ToolTip = "Tool keys published as neostack_<key> when publishing is enabled. Unknown keys are reported as rejected by epic_mcp('status')."))
	TArray<FString> PublishedTools;

	/** Also register the read-only neostack://skills/<name> resource provider. */
	UPROPERTY(config, EditAnywhere, Category = "Publish", meta = (DisplayName = "Publish Skill Resources",
		ToolTip = "Registers a read-only MCP resource provider that serves every NeoStack SKILL.md as neostack://skills/<name> (text/markdown). Skills imported from Epic AgentSkills are never re-exported."))
	bool bPublishSkillResources = false;

	/**
	 * Epic MCP tools NeoStack may execute through epic_mcp('call'). Discovery (list/describe)
	 * is always allowed. An empty list denies every call. Wildcards are supported.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Consume", meta = (DisplayName = "Allowed Epic MCP Calls",
		ToolTip = "Case-insensitive wildcard patterns over Epic MCP tool names (flat namespace: list_toolsets, describe_toolset, call_tool, <ToolLibraryFunction>). Empty denies all execution."))
	TArray<FString> AllowedEpicToolCalls;

	/** Block always wins over the allow list. call_tool and every NeoStack-owned name stay blocked by default. */
	UPROPERTY(config, EditAnywhere, Category = "Consume", meta = (DisplayName = "Blocked Epic MCP Calls",
		ToolTip = "Case-insensitive wildcard patterns denied even when an allow pattern matches. call_tool is blocked because Epic dispatches it to any top-level tool, which would let a NeoStack call loop back into neostack_execute_script."))
	TArray<FString> BlockedEpicToolCalls;

	/** Caller timeout only; Epic's IModelContextProtocolTool::CancelAsync is best effort. */
	UPROPERTY(config, EditAnywhere, Category = "Consume", meta = (DisplayName = "Epic MCP Call Timeout",
		ClampMin = 1, ClampMax = 300,
		ToolTip = "Seconds before NeoStack stops waiting for an Epic MCP tool. CancelAsync is requested but the underlying tool may keep running."))
	float CallTimeoutSeconds = 30.0f;
};
