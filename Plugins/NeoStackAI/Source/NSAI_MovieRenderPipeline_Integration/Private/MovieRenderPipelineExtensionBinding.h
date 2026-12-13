#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIMovieRenderPipelineExtension
{
	const TArray<FLuaFunctionDoc>& GetMovieRenderPipelineLuaDocs();
	void BindMovieRenderPipelineLua(sol::state& Lua, FLuaSessionData& Session);
}
