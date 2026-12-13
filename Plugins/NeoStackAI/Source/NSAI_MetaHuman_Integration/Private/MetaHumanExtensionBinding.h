#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIMetaHumanExtension
{
	// Creator editing verbs (LuaBinding_MetaHuman.cpp).
	const TArray<FLuaFunctionDoc>& GetMetaHumanLuaDocs();
	void BindMetaHumanLua(sol::state& Lua, FLuaSessionData& Session);

	// MetaHuman Animator Performance job family (LuaBinding_MetaHumanPerformance.cpp):
	// metahuman_performance_info/configure/start/status/cancel/jobs/get_animation_data/export.
	// Always bound; reports a structured "unsupported" error when the
	// MetaHumanPerformance module was not compiled in (NSAI_HAS_METAHUMAN_PERFORMANCE=0).
	const TArray<FLuaFunctionDoc>& GetMetaHumanPerformanceLuaDocs();
	void BindMetaHumanPerformanceLua(sol::state& Lua, FLuaSessionData& Session);

	// Creator export verbs over UMetaHumanCharacterExportBlueprintLibrary (UE 5.8+)
	// (LuaBinding_MetaHumanExport.cpp): metahuman_export_dcc/dna/geometry/materials/posed_dna
	// and metahuman_export_readiness. Always bound; reports "requires UE 5.8" otherwise.
	const TArray<FLuaFunctionDoc>& GetMetaHumanExportLuaDocs();
	void BindMetaHumanExportLua(sol::state& Lua, FLuaSessionData& Session);
}
