// Copyright 2026 Betide Studio. All Rights Reserved.
//
// The Chooser Pose Match column verbs must exist on every engine the
// PoseSearch module compiles for. Where the column authoring API is missing
// (UE 5.6 rows-only FPoseSearchColumn, or no Chooser plugin) they answer with
// a structured "unsupported" error, and pose_search_column_supported()
// reports the capability either way.

#ifndef WITH_NSAI_POSESEARCH_INTEGRATION
#define WITH_NSAI_POSESEARCH_INTEGRATION 0
#endif
#ifndef WITH_NSAI_POSESEARCH_CHOOSER
#define WITH_NSAI_POSESEARCH_CHOOSER 0
#endif
#if WITH_NSAI_POSESEARCH_INTEGRATION && WITH_DEV_AUTOMATION_TESTS

#include "PoseSearchChooserColumnBinding.h"
#include "Lua/LuaBindingRegistry.h"
#include "Misc/AutomationTest.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoStackPoseSearchChooserColumnUnsupportedTest,
	"NeoStack.PoseSearch.ChooserColumnUnsupportedOn56",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoStackPoseSearchChooserColumnUnsupportedTest::RunTest(const FString& Parameters)
{
	FLuaSessionData Session;
	sol::state Lua;
	Lua.open_libraries(sol::lib::base, sol::lib::string, sol::lib::table);
	NSAIPoseSearchExtension::BindPoseSearchChooserColumnLua(Lua, Session);

	TestTrue(TEXT("pose_search_column_supported is bound"), Lua["pose_search_column_supported"].valid());
	TestTrue(TEXT("pose_search_column_info is bound"), Lua["pose_search_column_info"].valid());
	TestTrue(TEXT("pose_search_column_set_database is bound"), Lua["pose_search_column_set_database"].valid());
	TestTrue(TEXT("pose_search_column_bind_output is bound"), Lua["pose_search_column_bind_output"].valid());

	sol::protected_function_result Probe = Lua.safe_script(
		"local cap = pose_search_column_supported()\n"
		"return cap.supported == true, tostring(cap.engine_version), tostring(cap.min_version)",
		sol::script_pass_on_error);
	if (!Probe.valid())
	{
		sol::error Error = Probe;
		AddError(FString::Printf(TEXT("probe failed: %s"), UTF8_TO_TCHAR(Error.what())));
		return false;
	}
	const bool bSupported = Probe.get<bool>(0);
	const FString EngineVersion = UTF8_TO_TCHAR(Probe.get<std::string>(1).c_str());
	const FString MinVersion = UTF8_TO_TCHAR(Probe.get<std::string>(2).c_str());
	TestEqual(TEXT("probe reports the 5.7 floor"), MinVersion, FString(TEXT("5.7")));
	TestEqual(TEXT("probe reports this engine version"),
		EngineVersion, FString::Printf(TEXT("%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION));
	TestEqual(TEXT("probe matches the compile-time capability"), bSupported, WITH_NSAI_POSESEARCH_CHOOSER != 0);

	if (bSupported)
	{
		AddWarning(TEXT("Not exercised: chooser column supported on this engine; the unsupported stubs are compiled out"));
		return true;
	}

	sol::protected_function_result Stub = Lua.safe_script(
		"local info = pose_search_column_info('/Game/DoesNotMatter', 1)\n"
		"local db = pose_search_column_set_database('/Game/DoesNotMatter', 1, 1, {})\n"
		"local out = pose_search_column_bind_output('/Game/DoesNotMatter', 1, 'start_time', {})\n"
		"local function bad(t) return type(t) == 'table' and t.ok == false and t.supported == false"
		" and type(t.error) == 'string' and t.error:find('unsupported', 1, true) ~= nil and t.min_version == '5.7' end\n"
		"return bad(info) and bad(db) and bad(out), tostring(info.error)",
		sol::script_pass_on_error);
	if (!Stub.valid())
	{
		sol::error Error = Stub;
		AddError(FString::Printf(TEXT("stub call failed: %s"), UTF8_TO_TCHAR(Error.what())));
		return false;
	}
	TestTrue(FString::Printf(TEXT("stubs answer with a structured unsupported error: %s"),
		UTF8_TO_TCHAR(Stub.get<std::string>(1).c_str())), Stub.get<bool>(0));
	return true;
}

#endif // WITH_NSAI_POSESEARCH_INTEGRATION && WITH_DEV_AUTOMATION_TESTS
