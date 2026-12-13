#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIMediaCaptureExtension
{
	const TArray<FLuaFunctionDoc>& GetMediaCaptureLuaDocs();
	void BindMediaCaptureLua(sol::state& Lua, FLuaSessionData& Session);
}
