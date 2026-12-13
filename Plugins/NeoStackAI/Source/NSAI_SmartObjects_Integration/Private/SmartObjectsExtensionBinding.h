#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAISmartObjectsExtension
{
	const TArray<FLuaFunctionDoc>& GetSmartObjectsLuaDocs();
	void BindSmartObjectsLua(sol::state& Lua, FLuaSessionData& Session);
}
