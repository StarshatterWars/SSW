#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace NSAIWaveTableExtension
{
	TArray<FLuaFunctionDoc> GetWaveTableLuaDocs();
	void BindWaveTableLua(sol::state& Lua, FLuaSessionData& Session);
}
