#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIComposureExtension
{
	const TArray<FLuaFunctionDoc>& GetComposureLuaDocs();
	void BindComposureLua(sol::state& Lua, FLuaSessionData& Session);
}
