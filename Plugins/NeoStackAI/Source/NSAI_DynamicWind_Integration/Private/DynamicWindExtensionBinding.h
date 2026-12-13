// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIDynamicWindExtension
{
	// Docs for every dynamic_wind_* global (help("DynamicWind")).
	const TArray<FLuaFunctionDoc>& GetDynamicWindLuaDocs();
	// Binds every global: status/set/get/place (LuaBinding_DynamicWind.cpp) and
	// convert/import/skeletal_data/set_skeletal_data (LuaBinding_DynamicWindAssets.cpp).
	void BindDynamicWindLua(sol::state& Lua, FLuaSessionData& Session);
	// Split binders, used by BindDynamicWindLua and by the native tests.
	void BindDynamicWindWorldLua(sol::state& Lua, FLuaSessionData& Session);
	void BindDynamicWindAssetLua(sol::state& Lua, FLuaSessionData& Session);
}
