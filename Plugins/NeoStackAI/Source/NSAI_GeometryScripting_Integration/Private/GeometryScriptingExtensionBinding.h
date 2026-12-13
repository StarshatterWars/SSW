#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIGeometryScriptingExtension
{
	const TArray<FLuaFunctionDoc>& GetGeometryScriptingLuaDocs();
	void BindGeometryScriptingLua(sol::state& Lua, FLuaSessionData& Session);
}
