#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIIKRigExtension
{
	const TArray<FLuaFunctionDoc>& GetIKRigLuaDocs();
	void BindIKRigLua(sol::state& Lua, FLuaSessionData& Session);
	const TArray<FLuaFunctionDoc>& GetIKRetargeterLuaDocs();
	void BindIKRetargeterLua(sol::state& Lua, FLuaSessionData& Session);

	// Override-set verbs (UE 5.8+; structured "unsupported" refusals on older engines).
	// Implemented in LuaBinding_IKRetargetOverrides.cpp and merged into GetIKRetargeterLuaDocs().
	// The sol-dependent entry points (delegates for add/remove/list/configure, the dedicated
	// verbs and the run_batch_retarget gate) are declared in IKRetargetOverridesBinding.h.
	const TArray<FLuaFunctionDoc>& GetIKRetargetOverrideDocs();
}
