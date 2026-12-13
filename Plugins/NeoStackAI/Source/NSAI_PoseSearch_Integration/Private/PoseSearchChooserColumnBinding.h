// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIPoseSearchExtension
{
	/** Lua globals for Chooser FPoseSearchColumn cells and outputs (UE 5.6+, PoseSearch + Chooser). No-ops when unavailable. */
	void BindPoseSearchChooserColumnLua(sol::state& Lua, FLuaSessionData& Session);
	const TArray<FLuaFunctionDoc>& GetPoseSearchChooserColumnDocs();
}
