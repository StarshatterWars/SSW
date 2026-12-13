#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIControlRigExtension
{
	const TArray<FLuaFunctionDoc>& GetControlRigLuaDocs();
	void BindControlRigLua(sol::state& Lua, FLuaSessionData& Session);
	const TArray<FLuaFunctionDoc>& GetControlRigGraphOpsLuaDocs();
	void BindControlRigGraphOpsLua(sol::state& Lua, FLuaSessionData& Session);

#if WITH_DEV_AUTOMATION_TESTS
	// Failure injection for the Sequencer verbs (dev/test builds only):
	//   1 = cr_sequence_add_track fails after MovieScene->AddTrack
	//   2 = cr_sequence_set_euler_keys reports an exact-readback mismatch
	//   3 = cr_sequence_add_track fails after CreateControlRigSection
	// 0 disables injection. Defined in LuaBinding_ControlRig.cpp.
	namespace TestSupport
	{
		void SetSequenceFailureForTest(int32 Stage);
		int32 GetSequenceFailureForTest();
	}
#endif
}
