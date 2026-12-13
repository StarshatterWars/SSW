#pragma once
#include "Lua/LuaBindingRegistry.h"
namespace sol { class state; }
namespace NSAIMeshTerrainExtension
{
const TArray<FLuaFunctionDoc>& GetMeshTerrainLuaDocs();
void BindMeshTerrainLua(sol::state& Lua, FLuaSessionData& Session);
}
