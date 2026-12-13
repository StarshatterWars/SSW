// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Lua conversion for standalone PCG generation job snapshots, shared with sibling
// integration modules so every job (standalone or vegetation) has one table shape.

#pragma once

#include "CoreMinimal.h"
#include "Lua/LuaStr.h"
#include "NSAIPCGStandaloneGeneration.h"

namespace NSAIPCGStandalone
{
	/**
	 * {id, status, finished, cancel_requested, graph, usage, kind, seed, elapsed_seconds,
	 *  output_received, output_count, point_total, outputs[], error?, inspection_enabled,
	 *  inspected_nodes[{node_index, title, settings_class, pin, input_pin, has_data, point_total, data[], extra{}}]}
	 */
	NSAI_PCG_INTEGRATION_API sol::table JobSnapshotToLuaTable(sol::state_view Lua, const FJobSnapshot& Job);
}
