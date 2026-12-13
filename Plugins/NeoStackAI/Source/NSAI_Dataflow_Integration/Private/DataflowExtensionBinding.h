#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIDataflowExtension
{
	const TArray<FLuaFunctionDoc>& GetDataflowLuaDocs();
	void BindDataflowLua(sol::state& Lua, FLuaSessionData& Session);
}
