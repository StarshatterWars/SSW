#pragma once
#include "Lua/LuaBindingRegistry.h"
namespace sol {class state;}
class AWaterBody;
namespace NSAIMeshTerrainWater
{
const TArray<FLuaFunctionDoc>& GetLuaDocs();
void BindLua(sol::state& Lua,FLuaSessionData& Session);
#if WITH_NSAI_MESHTERRAINWATER_INTEGRATION
bool ValidateBody(AWaterBody* Body,FString& Error);
#if WITH_DEV_AUTOMATION_TESTS
void SetAttachFailureForTest(bool Enabled);
#endif
#endif
}
