// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Header-only pollable job registry shared by integration modules that wrap
// asynchronous engine work behind the Lua job contract (start -> id,
// status(id), cancel(id), jobs()).
//
// Usage:
//   struct FMySnapshot : NeoLuaJobs::FJobSnapshotBase { bool bCompiled = false; };
//   static NeoLuaJobs::TNeoLuaJobRegistry<FMySnapshot> Registry(64);
//   const int32 Id = Registry.Start(TEXT("compile"), TargetPath, CancelFn, ReleaseFn);
//   ... engine callback ...
//   Registry.Finish(Id, TEXT("completed"), [&](FMySnapshot& S) { S.bCompiled = true; });
//
// Every method is safe from any thread; engine callbacks normally arrive on the
// game thread. Release callbacks run outside the lock so they may drop
// TStrongObjectPtr references without re-entering the registry.

#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

namespace NeoLuaJobs
{
	/** Common snapshot keys every job kind reports. Modules derive their own snapshot from this. */
	struct FJobSnapshotBase
	{
		int32 Id = 0;
		/** Module-defined kind, e.g. compile | update | bake. */
		FString Kind;
		/** running until Finish; afterwards a module-defined terminal status (completed | failed | skipped | cancelled). */
		FString Status = TEXT("running");
		bool bFinished = false;
		bool bCancelRequested = false;
		/** What the job acts on (asset path, instance path, ...). */
		FString Target;
		double ElapsedSeconds = 0.0;
		FString Error;
	};

	template <typename TSnapshot>
	class TNeoLuaJobRegistry
	{
		static_assert(TIsDerivedFrom<TSnapshot, FJobSnapshotBase>::IsDerived,
			"TNeoLuaJobRegistry snapshots must derive from NeoLuaJobs::FJobSnapshotBase");

	public:
		/** Ask the engine to cancel; return true when a cancel was issued. */
		using FCancelFn = TFunction<bool(FString& OutError)>;
		/** Drop references held for the job. Called once when the job finishes, is cancelled, or at Shutdown. */
		using FReleaseFn = TFunction<void()>;

		explicit TNeoLuaJobRegistry(int32 InMaxRetainedJobs = 64)
			: MaxRetainedJobs(FMath::Max(1, InMaxRetainedJobs))
		{
		}

		/** Register a running job. Returns the new id (> 0). */
		int32 Start(const FString& Kind, const FString& Target, FCancelFn CancelFn = nullptr, FReleaseFn ReleaseFn = nullptr)
		{
			FScopeLock Lock(&JobsLock);
			const int32 Id = NextJobId++;
			TUniquePtr<FJob> Job = MakeUnique<FJob>();
			Job->Snapshot.Id = Id;
			Job->Snapshot.Kind = Kind;
			Job->Snapshot.Target = Target;
			Job->Snapshot.Status = TEXT("running");
			Job->StartSeconds = FPlatformTime::Seconds();
			Job->CancelFn = MoveTemp(CancelFn);
			Job->ReleaseFn = MoveTemp(ReleaseFn);
			Jobs.Add(Id, MoveTemp(Job));
			PruneRetainedJobs();
			return Id;
		}

		/** Mutate a running job's snapshot under the lock. False when unknown or already finished. */
		bool Update(int32 Id, TFunctionRef<void(TSnapshot&)> Mutator)
		{
			FScopeLock Lock(&JobsLock);
			FJob* Job = FindJob(Id);
			if (!Job || Job->Snapshot.bFinished)
			{
				return false;
			}
			Mutator(Job->Snapshot);
			return true;
		}

		/** Finish a running job with a terminal status. False when unknown or already finished. */
		bool Finish(int32 Id, const FString& Status, TFunctionRef<void(TSnapshot&)> Mutator)
		{
			FReleaseFn Release;
			{
				FScopeLock Lock(&JobsLock);
				FJob* Job = FindJob(Id);
				if (!Job || Job->Snapshot.bFinished)
				{
					return false;
				}
				Mutator(Job->Snapshot);
				Job->EndSeconds = FPlatformTime::Seconds();
				Job->Snapshot.bFinished = true;
				Job->Snapshot.Status = Status;
				Job->Snapshot.ElapsedSeconds = FMath::Max(0.0, Job->EndSeconds - Job->StartSeconds);
				Release = MoveTemp(Job->ReleaseFn);
				Job->CancelFn = nullptr;
			}
			if (Release)
			{
				Release();
			}
			return true;
		}

		bool Finish(int32 Id, const FString& Status)
		{
			return Finish(Id, Status, [](TSnapshot&) {});
		}

		bool GetSnapshot(int32 Id, TSnapshot& OutSnapshot) const
		{
			FScopeLock Lock(&JobsLock);
			const FJob* Job = FindJob(Id);
			if (!Job)
			{
				return false;
			}
			OutSnapshot = Job->Snapshot;
			if (!OutSnapshot.bFinished)
			{
				OutSnapshot.ElapsedSeconds = FMath::Max(0.0, FPlatformTime::Seconds() - Job->StartSeconds);
			}
			return true;
		}

		bool IsFinished(int32 Id) const
		{
			FScopeLock Lock(&JobsLock);
			const FJob* Job = FindJob(Id);
			return Job && Job->Snapshot.bFinished;
		}

		/**
		 * Request cancellation. Marks the snapshot, then invokes the job's cancel callback (outside the lock).
		 * False with OutError when the job is unknown, finished, or has no cancel path.
		 */
		bool Cancel(int32 Id, FString& OutError)
		{
			FCancelFn CancelFn;
			{
				FScopeLock Lock(&JobsLock);
				FJob* Job = FindJob(Id);
				if (!Job)
				{
					OutError = FString::Printf(TEXT("unknown job %d"), Id);
					return false;
				}
				if (Job->Snapshot.bFinished)
				{
					OutError = FString::Printf(TEXT("job %d already finished (%s)"), Id, *Job->Snapshot.Status);
					return false;
				}
				if (!Job->CancelFn)
				{
					OutError = FString::Printf(TEXT("job %d (%s) cannot be cancelled"), Id, *Job->Snapshot.Kind);
					return false;
				}
				Job->Snapshot.bCancelRequested = true;
				CancelFn = Job->CancelFn;
			}
			return CancelFn(OutError);
		}

		TArray<TSnapshot> List() const
		{
			TArray<TSnapshot> Result;
			FScopeLock Lock(&JobsLock);
			TArray<int32> Ids;
			Jobs.GetKeys(Ids);
			Ids.Sort();
			Result.Reserve(Ids.Num());
			for (const int32 Id : Ids)
			{
				const FJob& Job = *Jobs[Id];
				TSnapshot Copy = Job.Snapshot;
				if (!Copy.bFinished)
				{
					Copy.ElapsedSeconds = FMath::Max(0.0, FPlatformTime::Seconds() - Job.StartSeconds);
				}
				Result.Add(MoveTemp(Copy));
			}
			return Result;
		}

		int32 NumRunning() const
		{
			FScopeLock Lock(&JobsLock);
			int32 Count = 0;
			for (const TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
			{
				if (!Pair.Value->Snapshot.bFinished)
				{
					++Count;
				}
			}
			return Count;
		}

		/** Marks every running job cancelled, releases held references and drops all retained state. */
		void Shutdown()
		{
			TArray<FReleaseFn> Releases;
			{
				FScopeLock Lock(&JobsLock);
				for (TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
				{
					FJob& Job = *Pair.Value;
					if (!Job.Snapshot.bFinished)
					{
						Job.Snapshot.bFinished = true;
						Job.Snapshot.Status = TEXT("cancelled");
						Job.Snapshot.Error = TEXT("module shutdown");
					}
					if (Job.ReleaseFn)
					{
						Releases.Add(MoveTemp(Job.ReleaseFn));
					}
				}
				Jobs.Empty();
			}
			for (FReleaseFn& Release : Releases)
			{
				Release();
			}
		}

	private:
		struct FJob
		{
			TSnapshot Snapshot;
			double StartSeconds = 0.0;
			double EndSeconds = 0.0;
			FCancelFn CancelFn;
			FReleaseFn ReleaseFn;
		};

		FJob* FindJob(int32 Id)
		{
			TUniquePtr<FJob>* Found = Jobs.Find(Id);
			return Found ? Found->Get() : nullptr;
		}

		const FJob* FindJob(int32 Id) const
		{
			const TUniquePtr<FJob>* Found = Jobs.Find(Id);
			return Found ? Found->Get() : nullptr;
		}

		/** Caller holds JobsLock. Drops the oldest finished jobs once the retained history exceeds the cap. */
		void PruneRetainedJobs()
		{
			if (Jobs.Num() <= MaxRetainedJobs)
			{
				return;
			}
			TArray<int32> FinishedIds;
			for (const TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
			{
				if (Pair.Value->Snapshot.bFinished)
				{
					FinishedIds.Add(Pair.Key);
				}
			}
			FinishedIds.Sort();
			for (int32 Index = 0; Index < FinishedIds.Num() && Jobs.Num() > MaxRetainedJobs; ++Index)
			{
				Jobs.Remove(FinishedIds[Index]);
			}
		}

		mutable FCriticalSection JobsLock;
		TMap<int32, TUniquePtr<FJob>> Jobs;
		int32 NextJobId = 1;
		const int32 MaxRetainedJobs;
	};
}
