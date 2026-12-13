#pragma once

#include "Lua/LuaBindingRegistry.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

class UInterchangeGenericAssetsPipeline;

namespace NSAIInterchange { struct FMeshImportOptions; }

namespace NSAIInterchangeExtension
{
	const TArray<FLuaFunctionDoc>& GetInterchangeLuaDocs();
	void BindInterchangeLua(sol::state& Lua, FLuaSessionData& Session);

	// interchange_plan_import: translate-only dry run that reports the mesh factory
	// nodes (LOD and collision counts) the generic assets pipeline would create.
	// Registered from BindInterchangeLua; declared here so tests can bind it alone.
	void BindInterchangePlanLua(sol::state& Lua, FLuaSessionData& Session);

	// Shared pipeline builder used by ExecuteInterchangeImport and the plan verb so
	// both apply the same opts (rotation/translation/scale/type/skeleton/build_nanite,
	// the validated mesh aliases, then the properties={} reflection passthrough).
	// Returns a transient UInterchangeGenericAssetsPipeline the caller must keep
	// alive (root or TStrongObjectPtr) for as long as it is used.
	UInterchangeGenericAssetsPipeline* CreateConfiguredPipeline(
		const sol::table* Opts,
		const NSAIInterchange::FMeshImportOptions& MeshOptions,
		FLuaSessionData& Session);
}
