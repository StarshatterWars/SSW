// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tools/NeoStackToolBase.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Misc/Guid.h"

struct lua_State;

struct FScriptResult
{
	bool bSuccess = false;
	TArray<FString> Trace;
	TArray<FToolResultImage> Images;
	FString Error;
	bool bHasReturnValue = false;
	FString ReturnValue;
};

/**
 * Per-script Lua execution context with coroutine support.
 *
 * Heavyweight — heap-allocated (via MakeShared) and held alive across coroutine
 * yields. The state lives until the coroutine completes or is cancelled, then
 * fires its completion callback once.
 *
 * Lifecycle:
 *   1. `auto S = MakeShared<FNeoLuaState>();`
 *   2. `S->Execute(Script, OnComplete);` — script begins running as a coroutine.
 *   3. If a binding calls UE::NeoStack::Lua::AwaitAsync, the coroutine yields and
 *      the call to Execute returns without firing OnComplete. The async work
 *      eventually resumes the coroutine.
 *   4. When the coroutine finishes (success, error, cancelled), OnComplete fires
 *      on the game thread exactly once.
 *
 * Cancellation: Cancel() aborts the script. Any pending awaits are dropped.
 * OnComplete fires with bSuccess=false, Error="Cancelled."
 *
 * Safety wrapping: each coroutine "segment" (initial start or any resume, until
 * the next yield or end) runs inside a UE editor transaction with SEH crash
 * protection and post-segment Blueprint health validation. Transactions don't
 * span yields, so unrelated editor activity during an async wait isn't captured
 * in the script's transaction.
 */
class NEOSTACKAI_API FNeoLuaState : public TSharedFromThis<FNeoLuaState>
{
public:
	using FCompletionCallback = TFunction<void(FScriptResult)>;

	FNeoLuaState();
	~FNeoLuaState();

	FNeoLuaState(const FNeoLuaState&) = delete;
	FNeoLuaState& operator=(const FNeoLuaState&) = delete;

	/**
	 * Begin executing Script as a coroutine.
	 *
	 * Game thread only. OnComplete fires on the game thread when the coroutine
	 * finishes — possibly inline (script never yielded) or much later (script
	 * yielded for async work). Initial execution from a game-thread task is
	 * deferred to the core ticker so engine waits can process game-thread work.
	 */
	void Execute(const FString& Script, FCompletionCallback&& OnComplete);

	/**
	 * Convenience: synchronously execute a script and return the result.
	 *
	 * Used by internal callers that run trusted scripts not expected to call
	 * any async bindings (level serializer, content loader, etc.). If the
	 * script DOES yield, this helper cancels it and returns an error — async
	 * scripts must use the callback Execute instead.
	 *
	 * Constructs and owns its own FNeoLuaState internally. Game thread only.
	 */
	static FScriptResult ExecuteSyncBlocking(const FString& Script);

	/**
	 * Finalize an editor transaction that its owner never closed. The runner
	 * refuses to start a script while any editor transaction is active, so a
	 * leaked one blocks every script until the editor restarts.
	 *
	 * Finalizing commits the record into the undo history (UTransBuffer::End):
	 * nothing is cancelled or undone and the user can still Undo it. Refuses
	 * while the user is driving an interaction, because that transaction has a
	 * live owner. Returns the number of nesting levels closed; OutDescription
	 * reports what was found either way. Game thread only.
	 */
	static int32 FinalizeStrandedEditorTransaction(FString& OutDescription);

#if WITH_DEV_AUTOMATION_TESTS
	/** Dev-only: replace the "user is driving an editor interaction" probe, which
	 *  automation cannot trigger with real input. Pass an empty function to restore
	 *  the Slate-based probe. Compiled out of shipping builds. */
	static void SetUserInteractionProbeForTests(TFunction<bool()> Probe);
#endif

	/**
	 * Abort the running coroutine. If a callback is pending, fires it with
	 * bSuccess=false, Error="Cancelled". Pending awaits are dropped — their
	 * continuations become no-ops.
	 */
	void Cancel();

	// ──────────────────────────────────────────────────────────────────────
	// Internal — used by UE::NeoStack::Lua::AwaitAsync. Not for direct callers.
	// ──────────────────────────────────────────────────────────────────────

	/** Allocate a token marking that the coroutine is yielding pending an async result. */
	FGuid RegisterAwait();

	/** Fire a pending await: pushes values via PushFn onto the coroutine state, then resumes.
	 *  Safe to call from any thread; resumes through the game-thread core ticker,
	 *  outside named-task processing and after the current segment has yielded. */
	void FireAwait(const FGuid& Token, TFunction<int(lua_State*)>&& PushFn);

	/** Look up the FNeoLuaState owning the given coroutine state. Game thread only.
	 *  Returns nullptr if no FNeoLuaState is attached (e.g., bare Lua console). */
	static TSharedPtr<FNeoLuaState> FindForState(lua_State* L);

	/** Pointer to the script's session (Trace / Images / NodeMaps / etc.). Stays
	 *  valid as long as this FNeoLuaState is alive. Returns nullptr if Impl was
	 *  torn down (shouldn't happen in normal use — defensive only).
	 *
	 *  Bindings that capture this pointer inside async callbacks MUST also hold
	 *  a TWeakPtr<FNeoLuaState> alongside it and pin before each access, otherwise
	 *  the pointer will dangle if the runner is cancelled mid-flight. See
	 *  LuaBinding_Generate.cpp for the pin-and-access pattern. */
	struct FLuaSessionData* GetSession() const;

	/** Commit the current editor transaction and immediately open a fresh rollback
	 *  window for the remainder of this coroutine segment. Bindings must use this
	 *  after engine operations such as Blueprint compilation whose generated-class
	 *  reconstruction is not safe to replay through editor Undo. Returns false when
	 *  no segment checkpoint is active (for example, a bare Lua console state). */
	bool CommitTransactionCheckpoint(const FString& Reason, UPackage* Package);

	/** Checkpoint earlier work, synchronously run an operation that owns its own
	 *  transaction and recovery, then open a fresh Lua rollback window. The caller
	 *  must finish preflight first; Operation must not yield or leave a transaction
	 *  open. Refuses external/nested transactions without executing Operation. */
	bool RunIsolatedTransaction(const FString& Reason,
		TFunctionRef<bool()> Operation, FString& Error);
	bool ValidateTransactionScope(FString& Error);

private:
	struct FImpl;
	TUniquePtr<FImpl> Impl;

	/** The coroutine's single count hook: charges the script's instruction budget
	 *  and polls a deferred checkpoint split. See NeoLuaState.cpp. */
	static void CountHook(lua_State* L, struct lua_Debug* Ar);
	void ArmCountHook(int32 Count);

	void StartCoroutine();
	void ResumeSegment(int NArgs);
	void Finish(FScriptResult Result);
};
