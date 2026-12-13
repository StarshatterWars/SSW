// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Binds the whole PCG Lua surface (_enrich_pcg, pcg_generation_* globals, interop helpers,
// pcg_interops_support) into a sol state. Used by sibling integration modules' native
// tests that build their own sol::state; production states are bound through the
// registrar (NSAI_PCGModule.cpp).

#pragma once

#include "CoreMinimal.h"
#include "Lua/LuaBindingRegistry.h"

namespace sol { class state; }

namespace NSAIPCGExtension
{
	NSAI_PCG_INTEGRATION_API void BindAllPCGLua(sol::state& Lua, FLuaSessionData& Session);
}
