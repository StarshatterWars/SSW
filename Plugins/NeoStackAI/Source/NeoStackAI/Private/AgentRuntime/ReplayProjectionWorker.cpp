// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/ReplayProjectionWorker.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/ScopeLock.h"
#include <atomic>

struct FReplayProjectionWorker::FImpl final : FRunnable
{
	explicit FImpl(int32 InCapacity) : Capacity(FMath::Clamp(InCapacity, 1, 16)) { Queue.Reserve(Capacity); }
	FCriticalSection Lock;
	TArray<TUniqueFunction<void()>> Queue;
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Stopping = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	std::atomic<int32> Outstanding{0};
	const int32 Capacity;
	FEventRef Wake;
	TUniquePtr<FRunnableThread> Thread;

	uint32 Run() override
	{
		for (;;)
		{
			TUniqueFunction<void()> Work;
			{
				FScopeLock Guard(&Lock);
				if (!Queue.IsEmpty())
				{
					Work = MoveTemp(Queue[0]);
					Queue.RemoveAt(0, 1, EAllowShrinking::No);
				}
				else if (Stopping->Load()) break;
			}
			if (!Work) { Wake->Wait(); continue; }
			Work();
			// Promise readiness may precede this potentially expensive destruction.
			// Keep the lane admitted until captures are gone; never retire on GT.
			Work.Reset();
			Outstanding.fetch_sub(1);
		}
		return 0;
	}
};

FReplayProjectionWorker::FReplayProjectionWorker(int32 MaxOutstanding) : Impl(MakeUnique<FImpl>(MaxOutstanding)) {}
FReplayProjectionWorker::~FReplayProjectionWorker() { Shutdown(); }

bool FReplayProjectionWorker::TryReserve()
{
	check(IsInGameThread());
	if (Impl->Stopping->Load()) return false;
	if (!Impl->Thread)
	{
		if (!FPlatformProcess::SupportsMultithreading()) return false;
		Impl->Thread.Reset(FRunnableThread::Create(Impl.Get(), TEXT("NeoStackReplayProjection"), 0, TPri_BelowNormal));
		if (!Impl->Thread) return false;
	}
	if (Impl->Outstanding.load() >= Impl->Capacity) return false;
	Impl->Outstanding.fetch_add(1);
	return true;
}

FReplayProjectionCancellation FReplayProjectionWorker::MakeCancellation(TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Eligibility) const
{
	return FReplayProjectionCancellation(Impl->Stopping, MoveTemp(Eligibility));
}

void FReplayProjectionWorker::Enqueue(TUniqueFunction<void()>&& Function)
{
	check(IsInGameThread());
	{
		FScopeLock Guard(&Impl->Lock);
		Impl->Queue.Add(MoveTemp(Function));
	}
	Impl->Wake->Trigger();
}

void FReplayProjectionWorker::Shutdown()
{
	if (!Impl->Thread) { Impl->Stopping->Store(true); return; }
	check(IsInGameThread());
	Impl->Stopping->Store(true);
	Impl->Wake->Trigger();
	// Unlike Async's promise completion, joining includes the callable destructor.
	// Drain accepted cancelled work on its worker before this returns. The module
	// invokes the bridge barrier before ChatStore::Shutdown/SQLiteCore teardown.
	Impl->Thread->WaitForCompletion();
	Impl->Thread.Reset();
	check(Impl->Outstanding.load() == 0 && Impl->Queue.IsEmpty());
}

int32 FReplayProjectionWorker::GetOutstandingJobs() const { return Impl->Outstanding.load(); }
bool FReplayProjectionWorker::IsStopping() const { return Impl->Stopping->Load(); }
