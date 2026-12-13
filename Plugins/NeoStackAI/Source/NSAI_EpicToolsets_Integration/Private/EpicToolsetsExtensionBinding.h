// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIEpicToolsetsExtension
{
	extern const TCHAR* ExtensionId; // "neostack.epic_toolsets"

	/** epic_skills(), epic_toolsets_support(), epic_toolsets_settings() */
	const TArray<FLuaFunctionDoc>& GetEpicSkillsLuaDocs();
	void BindEpicSkillsLua(sol::state& Lua, FLuaSessionData& Session);

	/** sandbox_status/enter/changes/persist/discard/leave/list/delete */
	const TArray<FLuaFunctionDoc>& GetFileSandboxLuaDocs();
	void BindFileSandboxLua(sol::state& Lua, FLuaSessionData& Session);

	/** epic_toolsets_matrix() */
	const TArray<FLuaFunctionDoc>& GetMatrixLuaDocs();
	void BindMatrixLua(sol::state& Lua, FLuaSessionData& Session);
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
