// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatBackgroundJobs.h"

#include "HAL/PlatformProcess.h"
#include "Misc/IQueuedWork.h"
#include "Misc/QueuedThreadPool.h"
#include <atomic>

namespace NeoStackNativeChat
{
struct FBackgroundJobState
{
	std::atomic<bool> bCancelled{false};
	std::atomic<int32> Outstanding{0};
};

FBackgroundJobScope::FBackgroundJobScope()
	: State(MakeShared<FBackgroundJobState, ESPMode::ThreadSafe>())
{
}

FBackgroundJobScope::~FBackgroundJobScope()
{
	Cancel();
}

void FBackgroundJobScope::Cancel()
{
	State->bCancelled.store(true);
}

void FBackgroundJobScope::Reset()
{
	check(IsInGameThread());
	Cancel();
	State = MakeShared<FBackgroundJobState, ESPMode::ThreadSafe>();
}

FBackgroundJobCancellation::FBackgroundJobCancellation(
	TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> InOwner,
	TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> InService)
	: Owner(MoveTemp(InOwner)), Service(MoveTemp(InService))
{
}

bool FBackgroundJobCancellation::IsCancelled() const
{
	return bDiscarded || Owner->bCancelled.load() || Service->bCancelled.load();
}

class FBackgroundQueuedWork final : public IQueuedWork
{
public:
	FBackgroundQueuedWork(FBackgroundJobCancellation InCancellation,
		TUniqueFunction<void(const FBackgroundJobCancellation&)>&& InWork)
		: Cancellation(MoveTemp(InCancellation)), Work(MoveTemp(InWork))
	{
		Cancellation.Service->Outstanding.fetch_add(1);
	}

	virtual void DoThreadedWork() override
	{
		Work(Cancellation);
		delete this;
	}

	virtual void Abandon() override
	{
		// UE's pool invokes this for queued work during Destroy. Complete the
		// promise without invoking its body; leaving a promise unset asserts.
		Cancellation.bDiscarded = true;
		Work(Cancellation);
		delete this;
	}

	virtual ~FBackgroundQueuedWork() override
	{
		// Account for captured data destruction as outstanding work too.
		Work.Reset();
		Cancellation.Service->Outstanding.fetch_sub(1);
	}

	virtual const TCHAR* GetDebugName() const override
	{
		return TEXT("NeoStack.NativeChat.History");
	}

private:
	FBackgroundJobCancellation Cancellation;
	TUniqueFunction<void(const FBackgroundJobCancellation&)> Work;
};

struct FNativeChatBackgroundJobs::FImpl
{
	TUniquePtr<FQueuedThreadPool> Pool;
	TSharedRef<FBackgroundJobState, ESPMode::ThreadSafe> State =
		MakeShared<FBackgroundJobState, ESPMode::ThreadSafe>();
	int32 MaxOutstanding = 16;
};

FNativeChatBackgroundJobs::FNativeChatBackgroundJobs() : Impl(MakeUnique<FImpl>())
{
}

FNativeChatBackgroundJobs::~FNativeChatBackgroundJobs()
{
	Shutdown();
}

bool FNativeChatBackgroundJobs::Start(uint32 WorkerCount, int32 MaxOutstanding)
{
	check(IsInGameThread());
	if (Impl->Pool) return true;
	if (!FPlatformProcess::SupportsMultithreading()) return false;
	Impl->State = MakeShared<FBackgroundJobState, ESPMode::ThreadSafe>();
	Impl->MaxOutstanding = FMath::Clamp(MaxOutstanding, 1, 64);
	TUniquePtr<FQueuedThreadPool> Pool(FQueuedThreadPool::Allocate());
	if (!Pool->Create(FMath::Clamp(WorkerCount, 1u, 2u), 256 * 1024,
		TPri_BelowNormal, TEXT("NeoStackChatHistory"))) return false;
	Impl->Pool = MoveTemp(Pool);
	return true;
}

void FNativeChatBackgroundJobs::Shutdown()
{
	if (!Impl->Pool) return;
	check(IsInGameThread());
	Impl->State->bCancelled.store(true);
	// UE5.8 ThreadingBase.cpp: Destroy abandons its queue, waits for running
	// jobs to return to the pool, then kills/joins all workers. Unlike waiting
	// on result futures this includes destruction of plugin-owned callables.
	Impl->Pool->Destroy();
	Impl->Pool.Reset();
	check(Impl->State->Outstanding.load() == 0);
}

bool FNativeChatBackgroundJobs::IsRunning() const
{
	return Impl->Pool.IsValid();
}

int32 FNativeChatBackgroundJobs::GetOutstandingJobs() const
{
	return Impl->State->Outstanding.load();
}

void FNativeChatBackgroundJobs::Enqueue(const FBackgroundJobScope& Scope,
	TUniqueFunction<void(const FBackgroundJobCancellation&)>&& Work)
{
	check(IsInGameThread());
	FBackgroundJobCancellation Cancellation(Scope.State, Impl->State);
	if (!Impl->Pool || Cancellation.IsCancelled()
		|| Impl->State->Outstanding.load() >= Impl->MaxOutstanding)
	{
		Cancellation.bDiscarded = true;
		Work(Cancellation);
		return;
	}
	Impl->Pool->AddQueuedWork(new FBackgroundQueuedWork(MoveTemp(Cancellation), MoveTemp(Work)));
}

FNativeChatBackgroundJobs& GetBackgroundJobs()
{
	static FNativeChatBackgroundJobs Jobs;
	return Jobs;
}
FNativeChatBackgroundJobs& GetClientSetupJobs()
{
	static FNativeChatBackgroundJobs Jobs;
	return Jobs;
}
}
