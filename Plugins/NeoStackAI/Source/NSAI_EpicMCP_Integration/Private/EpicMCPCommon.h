// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Shared constants and JSON helpers for the Epic MCP interop module.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Logging/LogMacros.h"
#include "ModelContextProtocolToolResults.h"

class IModelContextProtocolModule;
struct FModelContextProtocolToolRequestId;
struct FToolResult;

DECLARE_LOG_CATEGORY_EXTERN(LogNSAIEpicMCP, Log, All);

namespace NSAIEpicMCP
{
	constexpr const TCHAR* ExtensionId = TEXT("neostack.epic_mcp");
	constexpr const TCHAR* LuaBindingName = TEXT("EpicMCP");
	constexpr const TCHAR* BridgeToolName = TEXT("epic_mcp");

	/** Epic's tool namespace is flat and case-insensitive; every NeoStack tool carries this prefix. */
	constexpr const TCHAR* PublishedPrefix = TEXT("neostack_");
	constexpr const TCHAR* SkillUriPrefix = TEXT("neostack://skills/");
	constexpr const TCHAR* SkillMimeType = TEXT("text/markdown");

	/** Mirrors of ModelContextProtocolEditor/Private/ModelContextProtocolToolSearch.h:10-12 (private header). */
	constexpr const TCHAR* ListToolsetsName = TEXT("list_toolsets");
	constexpr const TCHAR* DescribeToolsetName = TEXT("describe_toolset");
	constexpr const TCHAR* CallToolName = TEXT("call_tool");

	/** Skills imported from Epic AgentSkills (NSAI_EpicToolsets_Integration) are never re-exported to Epic. */
	constexpr const TCHAR* EpicSkillSourceId = TEXT("ue.agentskill");

	/** The Epic module, or nullptr when the plugin is disabled or not yet loaded. Never loads it. */
	IModelContextProtocolModule* GetEpicModule();

	/** True for list_toolsets / describe_toolset / call_tool (case-insensitive). */
	bool IsEpicMetaToolName(const FString& ToolName);

	FString SerializeJson(const TSharedRef<FJsonObject>& Object, bool bPretty = false);
	FString SerializeJsonValue(const TSharedPtr<FJsonValue>& Value);
	TSharedPtr<FJsonValue> ParseJsonValue(const FString& Text);

	TSharedRef<FJsonObject> MakeErrorObject(const FString& Error);
	TSharedRef<FJsonObject> MakeOkObject();
	FString EngineVersionString();

	/** Stable map key for an Epic request id (operator== of the id is not exported). */
	FString RequestIdKey(const FModelContextProtocolToolRequestId& RequestId);

	/** NeoStack FToolResult -> MCP result {content:[text, image...], isError?}; mirrors FMCPServer's BuildToolResult. */
	FModelContextProtocolToolResult ConvertToolResult(const FToolResult& Result);

	/** Structured result with a text summary so 2024-11-05 clients still see something. */
	FModelContextProtocolToolResult MakeStructuredResult(const TSharedRef<FJsonObject>& Structured, const FString& TextSummary = FString());

	/**
	 * Normalise an Epic result into Out: is_error (bool), text (joined text blocks),
	 * structured (structuredContent when present), content (raw array). A result whose
	 * JsonObject is null (void tool-library function) is ok with empty text.
	 */
	void NormalizeEpicResult(const FModelContextProtocolToolResult& Result, const TSharedRef<FJsonObject>& Out);
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
