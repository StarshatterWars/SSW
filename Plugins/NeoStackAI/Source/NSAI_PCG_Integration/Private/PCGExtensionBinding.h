#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIPCGExtension
{
	const TArray<FLuaFunctionDoc>& GetPCGLuaDocs();
	void BindPCGLua(sol::state& Lua, FLuaSessionData& Session);
}
