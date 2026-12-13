#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIMovieRenderGraphExtension
{
	/** Docs for the mrg_* globals and the graph/job handle methods added by this binding. */
	const TArray<FLuaFunctionDoc>& GetMovieRenderGraphLuaDocs();

	/** Binds mrg_* globals. Handle methods are attached from BuildGraphHandle/BuildJobHandle (MovieRenderQueueShared.h). */
	void BindMovieRenderGraphLua(sol::state& Lua, FLuaSessionData& Session);
}
