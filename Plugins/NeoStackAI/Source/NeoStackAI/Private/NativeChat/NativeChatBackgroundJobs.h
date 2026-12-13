// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"

namespace NeoStackNativeChat
{
struct FBackgroundJobState;
class FBackgroundQueuedWork;

// A panel owns a scope; work owns a snapshot of its cancellation state. Destroying
// or resetting the scope never waits and cannot leave a raw panel pointer behind.
class FBackgroundJobScope
{
public:
	FBackgroundJobScope();
	~FBackgroundJobScope();
	FBackgroundJobScope(const FBackgroundJobScope&) = delete;
	FBackgroundJobScope& operator=(const FBackgroundJobScope&) = delete;

	void Cancel();
	// Invalidate old work and allow a new request generation on this scope.
	void Reset();

private:
	friend class FNativeChatBackgroundJobs;
	TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> State;
};

class FBackgroundJobCancellation
{
public:
	bool IsCancelled() const;

private:
	friend class FNativeChatBackgroundJobs;
	friend class FBackgroundQueuedWork;
	FBackgroundJobCancellation(
		TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> InOwner,
		TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> InService);
	TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> Owner;
	TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> Service;
	bool bDiscarded = false;
};

// Module-owned, bounded queue for history reads. Management methods run on the
// game thread; callables run on dedicated workers and must own their captures and
// returned data. Do not capture a widget, UObject, or borrowed store reference.
// A store singleton is safe only while Unregister drains this service BEFORE
// FNeoStackChatStore::Shutdown. Do not schedule game-thread continuations here.
class FNativeChatBackgroundJobs
{
public:
	FNativeChatBackgroundJobs();
	~FNativeChatBackgroundJobs();
	FNativeChatBackgroundJobs(const FNativeChatBackgroundJobs&) = delete;
	FNativeChatBackgroundJobs& operator=(const FNativeChatBackgroundJobs&) = delete;

	bool Start(uint32 WorkerCount = 2, int32 MaxOutstanding = 16);
	// Module teardown only: cancels queued/running work, resolves every future,
	// and joins workers (including callable destruction) before returning.
	void Shutdown();
	bool IsRunning() const;
	int32 GetOutstandingJobs() const;

	// Empty result means canceled/rejected. Never synchronously runs Function on
	// the game thread when the service is unavailable or its queue is full.
	// Check Cancellation between bounded preparation steps; a SQLite query or
	// single JSON decode already in progress is not forcibly interruptible.
	// Future readiness is not an unload barrier; Shutdown is the unload barrier.
	template <typename TResult, typename TCallable>
	TFuture<TOptional<TResult>> Submit(const FBackgroundJobScope& Scope, TCallable&& Function)
	{
		TPromise<TOptional<TResult>> Promise;
		TFuture<TOptional<TResult>> Future = Promise.GetFuture();
		Enqueue(Scope,
			[Promise = MoveTemp(Promise), Function = Forward<TCallable>(Function)]
			(const FBackgroundJobCancellation& Cancellation) mutable
			{
				if (Cancellation.IsCancelled())
				{
					Promise.SetValue(TOptional<TResult>());
					return;
				}
				TResult Result = Function(Cancellation);
				if (Cancellation.IsCancelled()) Promise.SetValue(TOptional<TResult>());
				else Promise.SetValue(TOptional<TResult>(MoveTemp(Result)));
			});
		return Future;
	}

private:
	void Enqueue(const FBackgroundJobScope& Scope,
		TUniqueFunction<void(const FBackgroundJobCancellation&)>&& Work);
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};

FNativeChatBackgroundJobs& GetBackgroundJobs();
// Local app/setup probes must not consume the chat history workers. Started and
// drained by the same module registration lifecycle, never by a widget.
FNativeChatBackgroundJobs& GetClientSetupJobs();
}
