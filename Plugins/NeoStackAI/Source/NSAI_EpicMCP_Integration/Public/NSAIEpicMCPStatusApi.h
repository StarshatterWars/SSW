// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

/**
 * Link-free status hook for the core plugin.
 *
 * Core never links this module; the status block is collected through a core
 * delegate and surfaced in `Saved/NeoStackAI/runtime.json` and in the
 * `connection/status` JSON-RPC result that the connector's `unreal_status`
 * reads. Both functions are defined in every build: when the integration is
 * compiled out they answer `available=false` with a structured reason.
 */
namespace NSAIEpicMCP
{
	/** Coexistence report; same JSON as epic_mcp('status') and the published neostack_status tool. */
	NSAI_EPICMCP_INTEGRATION_API TSharedPtr<FJsonObject> GetStatusJson();

	/** Condensed serialisation of GetStatusJson(). */
	NSAI_EPICMCP_INTEGRATION_API FString GetStatusJsonString();

	/**
	 * Camel-cased subset for runtime.json / connection/status:
	 * {available, running, port, urlPath, autoStart, publishedTools[], portConflict, reason?}.
	 */
	NSAI_EPICMCP_INTEGRATION_API TSharedPtr<FJsonObject> GetDiscoveryExtrasJson();
}
