// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Native read-only adapters published into Epic's MCP server:
// neostack_help, neostack_list_skills, neostack_get_skill, neostack_list_integrations, neostack_status.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FNSAIPublishedTool;

namespace NSAIEpicMCPBuiltin
{
	/** Build the native adapter for a source key (help, list_skills, get_skill, list_integrations, status). Null with OutError for unknown keys. */
	TSharedPtr<FNSAIPublishedTool> MakeNativeTool(const FString& SourceKey, FString& OutError);

	/** help(domain?) text rendered from FLuaBindingRegistry without running Lua. */
	FString RenderHelpText(const FString& Domain);

	/** {skills:[{name, description, source, source_display_name, tags[]}]} excluding Epic-origin skills. */
	TSharedRef<FJsonObject> BuildSkillList();

	/** Bounded SKILL.md readback; false with OutError for unknown names or Epic-origin skills. */
	bool ReadSkillMarkdown(const FString& SkillName, FString& OutText, FString& OutError);

	/** {integrations:[{extensionId, displayName, state, active, statusMessage, moduleName, tags[]}]}. */
	TSharedRef<FJsonObject> BuildIntegrationList();

	/** Object-typed JSON schema helper: properties map of name -> {type, description}. */
	TSharedRef<FJsonObject> MakeObjectSchema(
		const TArray<TTuple<FString, FString, FString>>& Properties,
		const TArray<FString>& Required = {});
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
