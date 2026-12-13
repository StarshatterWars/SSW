#pragma once
#include "Lua/LuaBindingRegistry.h"
namespace sol { class state; }
namespace NSAIMeshTerrainEdit
{
const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state& Lua, FLuaSessionData& Session);
}
