// Copyright 2026 Betide Studio. All Rights Reserved.
//
// FNeoOwnedScopedTransaction: the "own transaction only" rule for verbs that
// may run inside a caller's transaction (every Lua verb runs inside the
// execute_script segment transaction; native callers and MCP tools may not).
//
// Engine facts (UE 5.8, same shape since 5.5):
//   * UTransBuffer::Cancel(int32 StartIndex) with StartIndex != 0 logs
//     "Canceling transaction partially is unsupported. Canceling %s entirely."
//     and cancels the WHOLE outer transaction (GUndo = nullptr, undo record
//     popped).
//   * FScopedTransaction::Cancel() forwards to GEditor->CancelTransaction(Index),
//     so a nested FScopedTransaction::Cancel() destroys the caller's record.
//   * A nested FScopedTransaction only increments UTransBuffer::ActiveCount;
//     ending it never finalizes anything, so the nested verb must leave its
//     partial writes compensated (restore state explicitly) rather than
//     cancelled.
//   * UEditorEngine::IsTransactionActive() returns Trans && Trans->IsActive(),
//     i.e. ActiveCount > 0. Evaluated BEFORE FScopedTransaction begins, it tells
//     the verb whether cancelling is safe.
//
// Usage:
//   FNeoOwnedScopedTransaction Transaction(NSLOCTEXT("AIK", "X", "X"));
//   Object->Modify();
//   ... write ...
//   if (Failed)
//   {
//       RestoreStateExplicitly();        // always: nested callers rely on it
//       Transaction.CancelIfOwned();     // only discards a record this verb opened
//       return Fail();
//   }
//
// Header-only. UnrealEd is already a dependency of every binding module.

#pragma once

#include "CoreMinimal.h"
#include "Editor.h"
#include "ScopedTransaction.h"

struct FNeoOwnedScopedTransaction
{
	/** True when no editor transaction was active before this scope began. */
	const bool bOwnsTransaction;

	/** The real scoped transaction. Declared after bOwnsTransaction so the
	 *  ownership probe runs before UEditorEngine::BeginTransaction. */
	FScopedTransaction Transaction;

	explicit FNeoOwnedScopedTransaction(const FText& SessionName, const bool bShouldActuallyTransact = true)
		: bOwnsTransaction(ProbeOwnership())
		, Transaction(SessionName, bShouldActuallyTransact)
	{
	}

	FNeoOwnedScopedTransaction(const TCHAR* TransactionContext, const FText& SessionName, UObject* PrimaryObject, const bool bShouldActuallyTransact = true)
		: bOwnsTransaction(ProbeOwnership())
		, Transaction(TransactionContext, SessionName, PrimaryObject, bShouldActuallyTransact)
	{
	}

	FNeoOwnedScopedTransaction(const FNeoOwnedScopedTransaction&) = delete;
	FNeoOwnedScopedTransaction& operator=(const FNeoOwnedScopedTransaction&) = delete;

	/** Cancel only when this scope opened the transaction. Reentrant; a no-op
	 *  when nested inside a caller's transaction or already cancelled. */
	void CancelIfOwned()
	{
		if (bOwnsTransaction && Transaction.IsOutstanding())
		{
			Transaction.Cancel();
		}
	}

	/** Same as CancelIfOwned(). Kept so call sites read like FScopedTransaction;
	 *  there is deliberately no way to cancel a transaction this scope did not open. */
	void Cancel() { CancelIfOwned(); }

	bool OwnsTransaction() const { return bOwnsTransaction; }
	bool IsOutstanding() const { return Transaction.IsOutstanding(); }
	FScopedTransaction& Get() { return Transaction; }

private:
	static bool ProbeOwnership()
	{
		return GEditor != nullptr && !GEditor->IsTransactionActive();
	}
};
