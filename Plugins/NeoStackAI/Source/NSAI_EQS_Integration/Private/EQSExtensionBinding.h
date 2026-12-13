#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIEQSExtension
{
	const TArray<FLuaFunctionDoc>& GetEQSLuaDocs();
	void BindEQSLua(sol::state& Lua, FLuaSessionData& Session);
}
