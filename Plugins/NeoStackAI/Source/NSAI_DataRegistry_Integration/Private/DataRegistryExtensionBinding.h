#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace NSAIDataRegistryExtension
{
	TArray<FLuaFunctionDoc> GetDataRegistryLuaDocs();
	void BindDataRegistryLua(sol::state& Lua, FLuaSessionData& Session);
}
