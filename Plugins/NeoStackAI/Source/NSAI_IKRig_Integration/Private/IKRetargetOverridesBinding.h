// Copyright 2026 Betide Studio. All Rights Reserved.
//
// IK Retargeter override-set verbs (UE 5.8+). The retargeter handle's
// add/remove/list/configure lambdas in LuaBinding_IKRetargeter.cpp delegate the
// "override_set" / "override_sets" / "overridable_properties" / "override" kinds
// to the functions declared here; the dedicated verbs (configure_override,
// remove_override, clear_override_set, duplicate_override_set) are bound by
// BindIKRetargetOverrideVerbs. On engines older than 5.8 every entry point
// compiles to a structured "unsupported" refusal so scripts never hit a missing
// symbol.
#pragma once

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

class UIKRetargeter;
class UIKRetargeterController;

namespace NSAIIKRetargetOverrides
{
	/** True when the running engine ships FRetargetOverrideSet (UE 5.8+). */
	bool IsSupported();

	/** Structured reason used by every refusal on engines older than 5.8. */
	FString UnsupportedReason(const TCHAR* Verb);

	// ---- delegates for the handle's generic add/remove/list/configure lambdas ----
	sol::object AddOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::optional<sol::table> Params, sol::state_view Lv, FLuaSessionData& Session);
	sol::object RemoveOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::optional<sol::object> Id, sol::state_view Lv, FLuaSessionData& Session);
	sol::object ListOverrideSets(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::optional<std::string> SetName, sol::state_view Lv, FLuaSessionData& Session);
	sol::object ListOverridableProperties(UIKRetargeterController* Ctrl,
		sol::optional<std::string> OpName, sol::state_view Lv, FLuaSessionData& Session);
	sol::object ConfigureOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::object Param, sol::state_view Lv, FLuaSessionData& Session);

	// ---- dedicated verbs (also reachable through the delegates above) ----
	sol::object ConfigureOverride(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::object A, sol::optional<sol::object> B, sol::optional<sol::object> C,
		sol::optional<sol::object> D, sol::state_view Lv, FLuaSessionData& Session);
	sol::object RemoveOverride(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::object Param, sol::state_view Lv, FLuaSessionData& Session);
	sol::object ClearOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::object Name, sol::state_view Lv, FLuaSessionData& Session);
	sol::object DuplicateOverrideSet(UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::object Name, sol::state_view Lv, FLuaSessionData& Session);

	/** Bind configure_override / remove_override / clear_override_set / duplicate_override_set on a retargeter handle. */
	void BindIKRetargetOverrideVerbs(sol::table& Handle, UIKRetargeterController* Ctrl,
		UIKRetargeter* Retargeter, FLuaSessionData& Session);

	/** Extend info() with num_override_sets / override_sets / active_override_sets / override_sets_supported. */
	void AppendInfo(sol::table& Result, UIKRetargeterController* Ctrl, UIKRetargeter* Retargeter,
		sol::state_view Lv);

	/** run_batch_retarget gate: every name must exist (5.8) or the list must be empty (<5.8). */
	bool ValidateOverrideSetNames(UIKRetargeterController* Ctrl, const TArray<FName>& Names,
		FString& OutError);

	/** Help text block appended to the retargeter handle's _help_text. */
	const char* GetHelpText();
}
