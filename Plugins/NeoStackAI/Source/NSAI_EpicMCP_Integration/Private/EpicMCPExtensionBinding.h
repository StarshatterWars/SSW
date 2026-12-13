// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIEpicMCPExtension
{
	const TArray<FLuaFunctionDoc>& GetEpicMCPLuaDocs();
	void BindEpicMCPLua(sol::state& Lua, FLuaSessionData& Session);
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
