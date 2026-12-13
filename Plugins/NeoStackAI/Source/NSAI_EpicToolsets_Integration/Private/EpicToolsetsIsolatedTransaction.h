// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Shared helper for verbs whose engine call must not run inside the Lua
// segment's editor transaction: FileSandbox enter/discard/leave/delete
// (hot-reload or purge of packages, ISandboxManager.h:76-86,
// SandboxInstance.cpp:223-229) and asset deletion (ObjectTools::DeleteSingleObject
// calls GEditor->ResetTransaction when the undo buffer is the only referencer,
// ObjectTools.cpp:3500-3504, which UE 5.8 turns into a cancel of every active
// transaction). FNeoLuaState::RunIsolatedTransaction checkpoints the earlier
// work, ends the segment transaction, runs the operation, then reopens a fresh
// rollback window (NeoLuaState.cpp:1052-1130).
//
// Callers must finish every refusal/no-op check BEFORE calling RunIsolated:
// the checkpoint is irreversible and shrinks the script's rollback window,
// so a refused call must never pay for it.

#pragma once

#ifndef WITH_NSAI_EPICTOOLSETS_INTEGRATION
#define WITH_NSAI_EPICTOOLSETS_INTEGRATION 0
#endif
#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "EpicToolsetsLuaJson.h"
#include "Lua/NeoLuaState.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace NSAIEpicToolsetsLua
{
	/**
	 * Runs Operation outside the segment's undo record. Without a NeoLua runner
	 * (bare sol::state in tests or the console) the operation runs directly and
	 * the operation itself is responsible for refusing when a foreign transaction
	 * is active. Returns Operation's result, or {ok=false, code="transaction_scope"}
	 * when the runner refused to isolate (nested/external transaction, denied edit).
	 */
	inline TSharedPtr<FJsonObject> RunIsolated(lua_State* L, const TCHAR* Reason, TFunctionRef<TSharedPtr<FJsonObject>()> Operation)
	{
		TSharedPtr<FJsonObject> Result;
		TSharedPtr<FNeoLuaState> Runner = FNeoLuaState::FindForState(L);
		if (!Runner.IsValid())
		{
			return Operation();
		}
		FString ScopeError;
		const bool bRan = Runner->RunIsolatedTransaction(Reason,
			[&Result, &Operation]() -> bool
			{
				Result = Operation();
				bool bOk = false;
				return Result.IsValid() && Result->TryGetBoolField(TEXT("ok"), bOk) && bOk;
			},
			ScopeError);
		if (!Result.IsValid())
		{
			return MakeErrorJson(ScopeError.IsEmpty()
				? FString::Printf(TEXT("%s could not run inside an isolated transaction scope."), Reason)
				: ScopeError, TEXT("transaction_scope"));
		}
		if (!bRan && !ScopeError.IsEmpty())
		{
			Result->SetStringField(TEXT("scope_error"), ScopeError);
		}
		return Result;
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
