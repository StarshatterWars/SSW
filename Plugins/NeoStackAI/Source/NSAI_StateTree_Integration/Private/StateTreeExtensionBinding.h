#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }
class UStateTree;
class UStateTreeSchema;

namespace NSAIStateTreeExtension
{
	const TArray<FLuaFunctionDoc>& GetStateTreeLuaDocs();
	void BindStateTreeLua(sol::state& Lua, FLuaSessionData& Session);

#if WITH_DEV_AUTOMATION_TESTS
	// Test support (dev/test builds only). Defined in LuaBinding_StateTree.cpp.
	namespace TestSupport
	{
		// Stage 1 forces the post-write refusal branch of configure("schema")
		// after the first property is written; 0 disables injection.
		void SetSchemaApplyFailureForTest(int32 Stage);

		// Runs the configure("schema") apply path for one string-valued property
		// (same code the Lua verb uses), so tests in other translation units can
		// drive it without the anonymous-namespace helpers.
		bool ApplySchemaStringProperty(
			UStateTree* StateTree,
			UStateTreeSchema* Schema,
			const FString& PropertyName,
			const FString& Value,
			FString& OutError);
	}
#endif
}
