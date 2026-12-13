// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Templates/Atomic.h"

class FReplayProjectionWorker;

class FReplayProjectionCancellation
{
public:
	bool IsCancelled() const { return Stopping->Load() || !Eligibility->Load(); }

private:
	friend class FReplayProjectionWorker;
	FReplayProjectionCancellation(TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> InStopping,
		TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> InEligibility)
		: Stopping(MoveTemp(InStopping)), Eligibility(MoveTemp(InEligibility)) {}
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Stopping;
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Eligibility;
};

/** Core/module-owned replay lane, independent of any UI. Management is GT-only.
 * Accepted functions, including cancelled queued functions, are destroyed on the
 * owned worker. Shutdown joins that destruction before SQLite/module teardown.
 * Functions must own captures, must not queue GT continuations, and must never
 * call Shutdown themselves. Futures alone are deliberately NOT the barrier. */
class FReplayProjectionWorker
{
public:
	explicit FReplayProjectionWorker(int32 MaxOutstanding = 16);
	~FReplayProjectionWorker();
	FReplayProjectionWorker(const FReplayProjectionWorker&) = delete;
	FReplayProjectionWorker& operator=(const FReplayProjectionWorker&) = delete;
	void Shutdown();
	int32 GetOutstandingJobs() const;
	bool IsStopping() const;

	/** Rejection returns an invalid future WITHOUT invoking Factory. Factory runs
	 * synchronously after admission; use borrowed references there and acquire/
	 * move the owned snapshot inside it, not before calling TrySubmit. Its return
	 * value runs on the worker. Cancellation resolves an accepted future to the
	 * default TResult without invoking a queued body. Single-lane FIFO, bounded
	 * outstanding count includes result publication AND callable destruction. */
	template <typename TResult, typename TFactory>
	TFuture<TResult> TrySubmit(const TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe>& Eligibility, TFactory&& Factory)
	{
		if (!Eligibility || !Eligibility->Load() || !TryReserve()) return {};
		const FReplayProjectionCancellation Cancellation = MakeCancellation(Eligibility.ToSharedRef());
		auto Function = Forward<TFactory>(Factory)();
		TPromise<TResult> Promise;
		TFuture<TResult> Future = Promise.GetFuture();
		Enqueue([Promise = MoveTemp(Promise), Function = MoveTemp(Function), Cancellation]() mutable
		{
			if (Cancellation.IsCancelled()) { Promise.SetValue(TResult()); return; }
			TResult Result = Function(Cancellation);
			Promise.SetValue(Cancellation.IsCancelled() ? TResult() : MoveTemp(Result));
		});
		return Future;
	}

private:
	bool TryReserve();
	FReplayProjectionCancellation MakeCancellation(TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Eligibility) const;
	void Enqueue(TUniqueFunction<void()>&& Function);
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
