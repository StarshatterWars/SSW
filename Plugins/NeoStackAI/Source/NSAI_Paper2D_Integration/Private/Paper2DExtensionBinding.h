#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIPaper2DExtension
{
	const TArray<FLuaFunctionDoc>& GetPaperSpriteLuaDocs();
	void BindPaperSpriteLua(sol::state& Lua, FLuaSessionData& Session);
	const TArray<FLuaFunctionDoc>& GetPaperTileMapLuaDocs();
	void BindPaperTileMapLua(sol::state& Lua, FLuaSessionData& Session);
	const TArray<FLuaFunctionDoc>& GetPaperLevelActorLuaDocs();
	void BindPaperLevelActorLua(sol::state& Lua, FLuaSessionData& Session);
}
