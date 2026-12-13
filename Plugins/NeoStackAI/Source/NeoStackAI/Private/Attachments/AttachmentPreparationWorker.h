// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Templates/Atomic.h"

struct FAttachmentPreparationResult
{
	TSharedPtr<FACPContextAttachment> Attachment;
	FString Error;
};

class FAttachmentPreparationCancellation
{
public:
	bool IsCancelled() const { return Stopping->Load() || !Eligible->Load(); }
private:
	friend class FAttachmentPreparationWorker;
	FAttachmentPreparationCancellation(TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> InStopping,
		TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> InEligible)
		: Stopping(MoveTemp(InStopping)), Eligible(MoveTemp(InEligible)) {}
	TSharedRef<TAtomic<bool>, ESPMode::ThreadSafe> Stopping, Eligible;
};

/** One admitted envelope remains charged until its input/result/callable is
 * destroyed, including after completion has become ready for GT publication. */
struct FAttachmentPreparationCompletion
{
	FString SessionId;
	uint64 Generation = 0;
	int64 ReservedBytes = 0;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Eligible;
	FAttachmentPreparationResult Result;
	TUniqueFunction<FAttachmentPreparationResult(const FAttachmentPreparationCancellation&)> Work;
};

struct FAttachmentPreparationStats
{
	int32 Outstanding = 0;
	int64 ReservedBytes = 0;
	int32 DestroyedOnWorker = 0;
	int32 DestroyedAtShutdownOnGT = 0;
};

/** Module-owned, bounded single lane. GT owns admission and publication; worker
 * owns preparation and all normal retirement. No queued GT continuations.
 * Shutdown joins callable/result destruction, not merely promise readiness. */
class FAttachmentPreparationWorker
{
public:
	explicit FAttachmentPreparationWorker(int32 MaxJobs = 8, int64 MaxInputBytes = 128ll * 1024 * 1024);
	~FAttachmentPreparationWorker();
	FAttachmentPreparationWorker(const FAttachmentPreparationWorker&) = delete;
	FAttachmentPreparationWorker& operator=(const FAttachmentPreparationWorker&) = delete;

	// Factory is borrowed and runs only after successful admission. Move owned
	// bytes into its returned function there, never into a rejected capture.
	template <typename TFactory>
	bool TrySubmit(const FString& SessionId, uint64 Generation, int64 InputBytes,
		const TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe>& Eligible, TFactory&& Factory)
	{
		if (!Eligible || !Eligible->Load() || !TryReserve(InputBytes)) return false;
		auto Completion = MakeUnique<FAttachmentPreparationCompletion>();
		Completion->SessionId = SessionId;
		Completion->Generation = Generation;
		Completion->ReservedBytes = InputBytes;
		Completion->Eligible = Eligible;
		Completion->Work = Forward<TFactory>(Factory)();
		Enqueue(MoveTemp(Completion));
		return true;
	}
	bool PopCompleted(TUniquePtr<FAttachmentPreparationCompletion>& Out);
	// Retirement uses the original admitted slot and therefore cannot be rejected.
	void Recycle(TUniquePtr<FAttachmentPreparationCompletion> Completion);
	void Shutdown();
	bool IsStopping() const;
	FAttachmentPreparationStats GetStats() const;

private:
	bool TryReserve(int64 InputBytes);
	void Enqueue(TUniquePtr<FAttachmentPreparationCompletion> Completion);
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
