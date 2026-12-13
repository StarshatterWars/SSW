// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NSAIEpicMCPSettings.h"

UNSAIEpicMCPSettings::UNSAIEpicMCPSettings()
{
	CategoryName = TEXT("Plugins");
	SectionName = TEXT("NeoStack AI - Epic MCP");

	PublishedTools = {
		TEXT("execute_script"),
		TEXT("help"),
		TEXT("list_skills"),
		TEXT("get_skill"),
		TEXT("list_integrations"),
		TEXT("status")
	};

	// Discovery-shaped Epic meta tools only. Tool-library functions are opt-in by name.
	AllowedEpicToolCalls = {
		TEXT("list_toolsets"),
		TEXT("describe_toolset")
	};

	// call_tool dispatches to any top-level tool (including a published
	// neostack_execute_script), so it is the recursion edge and stays blocked.
	BlockedEpicToolCalls = {
		TEXT("call_tool"),
		TEXT("*neostack*"),
		TEXT("*execute_script*"),
		TEXT("*ue_toolsets*")
	};
}
