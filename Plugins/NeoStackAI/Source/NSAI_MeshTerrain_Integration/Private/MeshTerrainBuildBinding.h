#pragma once
#include "Lua/LuaBindingRegistry.h"
namespace sol { class state; }
namespace NSAIMeshTerrainBuild
{
const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state& Lua, FLuaSessionData& Session);
void Shutdown();
}
