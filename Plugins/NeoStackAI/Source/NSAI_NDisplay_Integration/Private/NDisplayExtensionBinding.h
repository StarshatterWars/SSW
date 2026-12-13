#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAINDisplayExtension
{
	const TArray<FLuaFunctionDoc>& GetNDisplayLuaDocs();
	void BindNDisplayLua(sol::state& Lua, FLuaSessionData& Session);
}
