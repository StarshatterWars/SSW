#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIMassAIExtension
{
	const TArray<FLuaFunctionDoc>& GetMassAILuaDocs();
	void BindMassAILua(sol::state& Lua, FLuaSessionData& Session);
}
