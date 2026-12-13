#pragma once

#include "Lua/LuaBindingRegistry.h"

class FNeoStackExtensionRegistrar;
namespace sol { class state; }

namespace NSAIMeshTerrainAssets
{
const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state& Lua, FLuaSessionData& Session);
void RegisterCapabilities(FNeoStackExtensionRegistrar& Registrar, const FString& ExtensionId);
bool IsDefinition(UObject* Asset);
bool IsPipeline(UObject* Asset);
}
