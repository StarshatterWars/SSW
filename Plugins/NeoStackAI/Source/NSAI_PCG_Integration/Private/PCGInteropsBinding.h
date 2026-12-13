#pragma once

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

namespace sol { class state; }
class UPCGGraphInterface;

/**
 * Typed PCG interop helpers (Geometry Script, BiomeCore presets, external data, Python,
 * Mesh Partition writeback). Globals are bound through BindLua; the handle verbs are
 * dispatched from _enrich_pcg's add()/list() through TryAdd / TryList so no second
 * enrich function or handle wrapper is needed.
 */
namespace NSAIPCGInterops
{
	const TArray<FLuaFunctionDoc>& GetLuaDocs();
	void BindLua(sol::state& Lua, FLuaSessionData& Session);

	/** Help lines appended to the PCG handle help text. */
	FString HelpText();

	/**
	 * add("node", {type=...}) and add("terrain_writeback", {...}). Returns true when Kind was
	 * handled (OutResult holds the Lua result, nil on failure), false for kinds it does not own.
	 */
	bool TryAdd(sol::table Self, UPCGGraphInterface* GraphInterface, const FString& Kind, sol::optional<sol::table> Params, FLuaSessionData& Session, sol::this_state S, sol::object& OutResult);

	/** list("interop_kinds"). Same contract as TryAdd. */
	bool TryList(sol::table Self, UPCGGraphInterface* GraphInterface, const FString& Kind, sol::optional<sol::table> Params, FLuaSessionData& Session, sol::this_state S, sol::object& OutResult);
}
