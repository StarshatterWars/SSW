// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Coroutine-based async-await for Lua bindings.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

struct lua_State;

namespace UE::NeoStack::Lua
{
	/** Push values onto the coroutine stack and return the number pushed. */
	using FPushValuesFn = TFunction<int(lua_State*)>;

	/** Resume a suspended coroutine with values supplied by the callback. */
	using FAwaitContinuation = TFunction<void(FPushValuesFn)>;

	/** Start asynchronous work and retain the supplied continuation. */
	using FKickOffFn = TFunction<void(FAwaitContinuation)>;

	/**
	 * Yield the current NeoLua coroutine and resume it through Continuation.
	 * Exported so optional integration modules can close the core edit
	 * transaction before invoking engine operations that rebuild object graphs.
	 */
	NEOSTACKAI_API int AwaitAsync(lua_State* L, FKickOffFn&& KickOff);

	/** Yield for a bounded editor-ticker delay, then resume with no values. */
	NEOSTACKAI_API int AwaitDelay(lua_State* L, float Seconds);
}
