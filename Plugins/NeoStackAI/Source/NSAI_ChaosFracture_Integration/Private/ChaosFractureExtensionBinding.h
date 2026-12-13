#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIChaosFractureExtension
{
	const TArray<FLuaFunctionDoc>& GetChaosFractureLuaDocs();
	void BindChaosFractureLua(sol::state& Lua, FLuaSessionData& Session);

#if WITH_DEV_AUTOMATION_TESTS
	// Failure injection for fracture_append_static_mesh (dev/test builds only):
	//   1 = skip the append ("UE could not convert" branch, nothing written)
	//   2 = null collection after a successful append (geometry written)
	// 0 disables injection. Defined in LuaBinding_ChaosFracture.cpp.
	namespace TestSupport
	{
		void SetAppendFailureForTest(int32 Stage);
		int32 GetAppendFailureForTest();
	}
#endif
}
