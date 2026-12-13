// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Attachments/AttachmentPreparationWorker.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/ScopeLock.h"
#include <atomic>

struct FAttachmentPreparationWorker::FImpl final : FRunnable
{
	FImpl(int32 InMaxJobs, int64 InMaxBytes)
		: MaxJobs(FMath::Clamp(InMaxJobs, 1, 16)), MaxBytes(FMath::Max<int64>(1, InMaxBytes)) {}
	FCriticalSection Lock;
	TArray<TUniquePtr<FAttachmentPreparationCompletion>> Pending, Ready, Retiring;
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Stopping = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	int32 Outstanding = 0;
	int64 ReservedBytes = 0;
	const int32 MaxJobs;
	const int64 MaxBytes;
	std::atomic<int32> DestroyedOnWorker{0}, DestroyedAtShutdownOnGT{0};
	FEventRef Wake;
	TUniquePtr<FRunnableThread> Thread;

	void Destroy(TUniquePtr<FAttachmentPreparationCompletion> Completion)
	{
		const int64 Bytes = Completion->ReservedBytes;
		Completion.Reset(); // Includes the full result and callable, outside Lock.
		if (IsInGameThread()) { check(Stopping->Load()); DestroyedAtShutdownOnGT.fetch_add(1); }
		else DestroyedOnWorker.fetch_add(1);
		FScopeLock Guard(&Lock);
		check(Outstanding > 0 && Bytes > 0 && ReservedBytes >= Bytes);
		--Outstanding;
		ReservedBytes -= Bytes;
	}
	uint32 Run() override
	{
		for (;;)
		{
			TUniquePtr<FAttachmentPreparationCompletion> Completion;
			bool bRetire = false;
			{
				FScopeLock Guard(&Lock);
				auto Pop = [&Completion](auto& Queue)
				{
					Completion = MoveTemp(Queue[0]);
					Queue.RemoveAt(0, 1, EAllowShrinking::No);
				};
				if (!Retiring.IsEmpty()) { Pop(Retiring); bRetire = true; }
				else if (Stopping->Load() && !Ready.IsEmpty()) { Pop(Ready); bRetire = true; }
				else if (!Pending.IsEmpty()) Pop(Pending);
				else if (Stopping->Load()) break;
			}
			if (!Completion) { Wake->Wait(); continue; }
			if (!bRetire)
			{
				const FAttachmentPreparationCancellation Cancellation(Stopping, Completion->Eligible.ToSharedRef());
				if (!Cancellation.IsCancelled()) Completion->Result = Completion->Work(Cancellation);
				Completion->Work.Reset(); // Release source bytes and code before publishing ready.
				FScopeLock Guard(&Lock);
				if (!Stopping->Load()) { Ready.Add(MoveTemp(Completion)); continue; }
			}
			Destroy(MoveTemp(Completion));
		}
		return 0;
	}
};

FAttachmentPreparationWorker::FAttachmentPreparationWorker(int32 MaxJobs, int64 MaxInputBytes)
	: Impl(MakeUnique<FImpl>(MaxJobs, MaxInputBytes)) {}
FAttachmentPreparationWorker::~FAttachmentPreparationWorker() { Shutdown(); }

bool FAttachmentPreparationWorker::TryReserve(int64 InputBytes)
{
	check(IsInGameThread());
	if (InputBytes <= 0 || Impl->Stopping->Load()) return false;
	{
		FScopeLock Guard(&Impl->Lock);
		if (Impl->Outstanding >= Impl->MaxJobs || InputBytes > Impl->MaxBytes - Impl->ReservedBytes) return false;
	}
	if (!Impl->Thread)
	{
		if (!FPlatformProcess::SupportsMultithreading()) return false;
		Impl->Thread.Reset(FRunnableThread::Create(Impl.Get(), TEXT("NeoStackAttachments"), 0, TPri_BelowNormal));
		if (!Impl->Thread) return false;
	}
	FScopeLock Guard(&Impl->Lock);
	++Impl->Outstanding;
	Impl->ReservedBytes += InputBytes;
	return true;
}

void FAttachmentPreparationWorker::Enqueue(TUniquePtr<FAttachmentPreparationCompletion> Completion)
{
	check(IsInGameThread());
	{ FScopeLock Guard(&Impl->Lock); Impl->Pending.Add(MoveTemp(Completion)); }
	Impl->Wake->Trigger();
}

bool FAttachmentPreparationWorker::PopCompleted(TUniquePtr<FAttachmentPreparationCompletion>& Out)
{
	check(IsInGameThread() && !Out);
	FScopeLock Guard(&Impl->Lock);
	if (Impl->Stopping->Load() || Impl->Ready.IsEmpty()) return false;
	Out = MoveTemp(Impl->Ready[0]);
	Impl->Ready.RemoveAt(0, 1, EAllowShrinking::No);
	return true;
}

void FAttachmentPreparationWorker::Recycle(TUniquePtr<FAttachmentPreparationCompletion> Completion)
{
	check(IsInGameThread());
	if (!Completion) return;
	// A completion callback may reenter module shutdown. That borrowed envelope
	// is then released synchronously at the explicit final barrier while loaded.
	if (Impl->Stopping->Load()) { Impl->Destroy(MoveTemp(Completion)); return; }
	{ FScopeLock Guard(&Impl->Lock); Impl->Retiring.Add(MoveTemp(Completion)); }
	Impl->Wake->Trigger();
}

void FAttachmentPreparationWorker::Shutdown()
{
	check(IsInGameThread());
	Impl->Stopping->Store(true);
	Impl->Wake->Trigger();
	if (Impl->Thread) { Impl->Thread->WaitForCompletion(); Impl->Thread.Reset(); }
	// A reentrant GT publication may still borrow one envelope; it must Recycle
	// after its callback returns. Every queued/ready/retiring envelope is joined.
	FScopeLock Guard(&Impl->Lock);
	check(Impl->Pending.IsEmpty() && Impl->Ready.IsEmpty() && Impl->Retiring.IsEmpty());
}

bool FAttachmentPreparationWorker::IsStopping() const { return Impl->Stopping->Load(); }
FAttachmentPreparationStats FAttachmentPreparationWorker::GetStats() const
{
	FScopeLock Guard(&Impl->Lock);
	return {Impl->Outstanding, Impl->ReservedBytes, Impl->DestroyedOnWorker.load(), Impl->DestroyedAtShutdownOnGT.load()};
}
