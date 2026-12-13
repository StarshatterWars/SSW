// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MetaHumanPerformanceJobs.h"

#if NSAI_METAHUMAN_PERFORMANCE_JOBS

#include "HAL/PlatformTime.h"
#include "MetaHumanPerformance.h"
#include "Misc/ScopeLock.h"
#include "Pipeline/DataTreeTypes.h"
#include "Pipeline/PipelineData.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

namespace
{
	struct FJob
	{
		NSAIMetaHumanPerformanceJobs::FJobSnapshot Snapshot;
		/** Keeps the asset alive while its pipeline runs; released at completion. */
		TStrongObjectPtr<UMetaHumanPerformance> Strong;
		TWeakObjectPtr<UMetaHumanPerformance> Weak;
		FDelegateHandle FinishedHandle;
		FDelegateHandle FrameHandle;
		FDelegateHandle StageHandle;
		double StartSeconds = 0.0;
		double EndSeconds = 0.0;
	};

	// Retained job history is bounded so long sessions cannot grow without limit.
	constexpr int32 MaxRetainedJobs = 64;

	FCriticalSection JobsLock;
	TMap<int32, TUniquePtr<FJob>> Jobs;
	int32 NextJobId = 1;

	FString ExitStatusName(UE::MetaHuman::Pipeline::EPipelineExitStatus InStatus)
	{
		using UE::MetaHuman::Pipeline::EPipelineExitStatus;
		switch (InStatus)
		{
		case EPipelineExitStatus::Unknown: return TEXT("Unknown");
		case EPipelineExitStatus::OutOfScope: return TEXT("OutOfScope");
		case EPipelineExitStatus::AlreadyRunning: return TEXT("AlreadyRunning");
		case EPipelineExitStatus::NotInGameThread: return TEXT("NotInGameThread");
		case EPipelineExitStatus::InvalidNodeTypeName: return TEXT("InvalidNodeTypeName");
		case EPipelineExitStatus::InvalidNodeName: return TEXT("InvalidNodeName");
		case EPipelineExitStatus::DuplicateNodeName: return TEXT("DuplicateNodeName");
		case EPipelineExitStatus::InvalidPinName: return TEXT("InvalidPinName");
		case EPipelineExitStatus::DuplicatePinName: return TEXT("DuplicatePinName");
		case EPipelineExitStatus::InvalidConnection: return TEXT("InvalidConnection");
		case EPipelineExitStatus::AmbiguousConnection: return TEXT("AmbiguousConnection");
		case EPipelineExitStatus::Unconnected: return TEXT("Unconnected");
		case EPipelineExitStatus::LoopConnection: return TEXT("LoopConnection");
		case EPipelineExitStatus::Ok: return TEXT("Ok");
		case EPipelineExitStatus::Aborted: return TEXT("Aborted");
		case EPipelineExitStatus::StartError: return TEXT("StartError");
		case EPipelineExitStatus::ProcessError: return TEXT("ProcessError");
		case EPipelineExitStatus::EndError: return TEXT("EndError");
		default: return FString::FromInt(static_cast<int32>(InStatus));
		}
	}

	double ElapsedFor(const FJob& Job)
	{
		const double End = Job.Snapshot.bFinished ? Job.EndSeconds : FPlatformTime::Seconds();
		return FMath::Max(0.0, End - Job.StartSeconds);
	}

	/** Unbinds the three delegates; safe to call from inside a broadcast (multicast delegates compact after). */
	void UnbindJob(FJob& Job)
	{
		if (UMetaHumanPerformance* Perf = Job.Weak.Get())
		{
			if (Job.FinishedHandle.IsValid())
			{
				Perf->OnProcessingFinished().Remove(Job.FinishedHandle);
			}
			if (Job.FrameHandle.IsValid())
			{
				Perf->OnFrameProcessed().Remove(Job.FrameHandle);
			}
#if NSAI_MH_PERF_58
			if (Job.StageHandle.IsValid())
			{
				Perf->OnStageProcessingFinished().Remove(Job.StageHandle);
			}
#endif
		}
		Job.FinishedHandle.Reset();
		Job.FrameHandle.Reset();
		Job.StageHandle.Reset();
	}

	/** Caller holds JobsLock; runs on the game thread (ProcessComplete broadcasts there). */
	void FinishJob(FJob& Job, TSharedPtr<const UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
	{
		if (Job.Snapshot.bFinished)
		{
			return;
		}
		Job.EndSeconds = FPlatformTime::Seconds();
		Job.Snapshot.bFinished = true;

		using UE::MetaHuman::Pipeline::EPipelineExitStatus;
		EPipelineExitStatus Exit = EPipelineExitStatus::Unknown;
		FString Message;
		if (InPipelineData.IsValid())
		{
			Exit = InPipelineData->GetExitStatus();
			Message = InPipelineData->GetErrorMessage();
			if (Message.IsEmpty())
			{
				Message = InPipelineData->GetErrorNodeMessage();
			}
		}
		Job.Snapshot.ExitStatus = ExitStatusName(Exit);

		if (Exit == EPipelineExitStatus::Ok)
		{
			Job.Snapshot.Status = TEXT("completed");
		}
		else if (Job.Snapshot.bCancelRequested || Exit == EPipelineExitStatus::Aborted)
		{
			Job.Snapshot.Status = Job.Snapshot.bCancelRequested ? TEXT("cancelled") : TEXT("aborted");
			if (Job.Snapshot.Error.IsEmpty())
			{
				Job.Snapshot.Error = Message.IsEmpty() ? FString::Printf(TEXT("pipeline exit %s"), *Job.Snapshot.ExitStatus) : Message;
			}
		}
		else
		{
			Job.Snapshot.Status = TEXT("aborted");
			if (Job.Snapshot.Error.IsEmpty())
			{
				Job.Snapshot.Error = Message.IsEmpty() ? FString::Printf(TEXT("pipeline exit %s"), *Job.Snapshot.ExitStatus) : Message;
			}
		}

		UnbindJob(Job);
		// Drop the strong reference; the weak one keeps status readable while the asset lives.
		Job.Strong.Reset();
	}

	void RefreshCounters(FJob& Job)
	{
		if (UMetaHumanPerformance* Perf = Job.Weak.Get())
		{
			Job.Snapshot.Stage = Perf->GetPipelineStage();
#if NSAI_MH_PERF_58
			// GetTotalPipelineStage() is not exported (see EstimateTotalPipelineStages).
			Job.Snapshot.TotalStages = NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf);
			Job.Snapshot.FrameRangeIndex = Perf->GetPipelineFrameRange();
			Job.Snapshot.FrameRanges = Perf->GetPipelineFrameRanges();
#endif
		}
		Job.Snapshot.ElapsedSeconds = ElapsedFor(Job);
	}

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

	int32 FindRunningJobId()
	{
		for (const TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
		{
			if (!Pair.Value->Snapshot.bFinished)
			{
				return Pair.Key;
			}
		}
		return 0;
	}
}

namespace NSAIMetaHumanPerformanceJobs
{
	bool IsSupported()
	{
		return true;
	}

	int32 EstimateTotalPipelineStages(const UMetaHumanPerformance* InPerformance)
	{
		if (!IsValid(InPerformance))
		{
			return 0;
		}
#if NSAI_MH_PERF_58
		// Mirrors MetaHumanPerformance.cpp:3309-3345 without the private
		// BodyTrackerFinalPipelineStage refinement (worst case 5 for body tracking).
		if (InPerformance->InputType == EDataInputType::Audio)
		{
			return 1;
		}
		if (InPerformance->InputType == EDataInputType::MonoFootage)
		{
			return InPerformance->bBodyTracking ? 5 : 1;
		}
		int32 NumStages = 1;
		if (InPerformance->SolveType != ESolveType::Preview)
		{
			++NumStages;
		}
		if (!InPerformance->bSkipFiltering)
		{
			++NumStages;
		}
		return NumStages;
#else
		return 0;
#endif
	}

	int32 RunningJobId()
	{
		FScopeLock Lock(&JobsLock);
		return FindRunningJobId();
	}

	int32 Start(UMetaHumanPerformance* InPerformance, bool bBlocking, FString& OutError, FString& OutCode)
	{
		OutError.Reset();
		OutCode.Reset();
		if (!IsValid(InPerformance))
		{
			OutCode = TEXT("InvalidAsset");
			OutError = TEXT("performance asset is not valid");
			return 0;
		}

		int32 JobId = 0;
		FJob* JobPtr = nullptr;
		{
			FScopeLock Lock(&JobsLock);
			if (const int32 Running = FindRunningJobId())
			{
				OutCode = TEXT("AlreadyProcessing");
				OutError = FString::Printf(TEXT("job %d is still running; only one MetaHuman Performance can process at a time"), Running);
				return 0;
			}
			if (InPerformance->IsProcessing())
			{
				OutCode = TEXT("AlreadyProcessing");
				OutError = TEXT("this performance is already processing (started outside NeoStack)");
				return 0;
			}
			if (!InPerformance->CanProcess())
			{
				OutCode = TEXT("Disabled");
				OutError = InPerformance->GetCannotProcessTooltipText().ToString();
				if (OutError.IsEmpty())
				{
					OutError = TEXT("performance cannot process (CanProcess() is false)");
				}
				return 0;
			}

			PruneRetainedJobs();
			JobId = NextJobId++;
			TUniquePtr<FJob> Job = MakeUnique<FJob>();
			Job->Snapshot.Id = JobId;
			Job->Snapshot.Status = TEXT("running");
			Job->Snapshot.bBlocking = bBlocking;
			Job->Snapshot.AssetPath = InPerformance->GetPathName();
			Job->Strong = TStrongObjectPtr<UMetaHumanPerformance>(InPerformance);
			Job->Weak = InPerformance;
			Job->StartSeconds = FPlatformTime::Seconds();
			JobPtr = Job.Get();
			Jobs.Add(JobId, MoveTemp(Job));
		}

		// Bind before StartPipeline: in blocking mode the whole pipeline (and the
		// OnProcessingFinished broadcast) runs inside StartPipeline itself.
		JobPtr->FinishedHandle = InPerformance->OnProcessingFinished().AddLambda(
			[JobId](TSharedPtr<const UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
			{
				FScopeLock Lock(&JobsLock);
				if (TUniquePtr<FJob>* Found = Jobs.Find(JobId))
				{
					FinishJob(**Found, InPipelineData);
				}
			});
		JobPtr->FrameHandle = InPerformance->OnFrameProcessed().AddLambda(
			[JobId](int32 InFrame)
			{
				FScopeLock Lock(&JobsLock);
				if (TUniquePtr<FJob>* Found = Jobs.Find(JobId))
				{
					FJob& Job = **Found;
					++Job.Snapshot.FramesProcessed;
					Job.Snapshot.LastFrame = InFrame;
				}
			});
#if NSAI_MH_PERF_58
		JobPtr->StageHandle = InPerformance->OnStageProcessingFinished().AddLambda(
			[JobId](int32 InStage)
			{
				FScopeLock Lock(&JobsLock);
				if (TUniquePtr<FJob>* Found = Jobs.Find(JobId))
				{
					(*Found)->Snapshot.LastStageFinished = InStage;
				}
			});
#endif

		// bBlockingProcessing (MetaHumanPerformance.h:707) is a plain, non-UPROPERTY
		// member with no reset in the engine; a blocking pipeline runs entirely inside
		// StartPipeline (cpp:1280-1287, PushSync modes at :2086-2100) and ProcessComplete
		// still reads the flag after broadcasting OnProcessingFinished (cpp:3065), so it
		// is restored to false here, after StartPipeline returns, never inside the
		// finish delegate. Non-blocking jobs set it to false, so nothing else to undo.
		InPerformance->SetBlockingProcessing(bBlocking);
		const EStartPipelineErrorType Result = InPerformance->StartPipeline(/*bInIsScriptedProcessing=*/ true);
		if (bBlocking)
		{
			InPerformance->SetBlockingProcessing(false);
		}
		if (Result != EStartPipelineErrorType::None)
		{
			FScopeLock Lock(&JobsLock);
			if (TUniquePtr<FJob>* Found = Jobs.Find(JobId))
			{
				UnbindJob(**Found);
				Jobs.Remove(JobId);
			}
			switch (Result)
			{
			case EStartPipelineErrorType::NoFrames:
				OutCode = TEXT("NoFrames");
				OutError = TEXT("StartPipeline refused: no frames to process (check start_frame/end_frame and excluded frames)");
				break;
			case EStartPipelineErrorType::Disabled:
			default:
				OutCode = TEXT("Disabled");
				OutError = InPerformance->GetCannotProcessTooltipText().ToString();
				if (OutError.IsEmpty())
				{
					OutError = TEXT("StartPipeline refused: processing is disabled (footage view lookups invalid or CanProcess() false)");
				}
				break;
			}
			return 0;
		}

		{
			FScopeLock Lock(&JobsLock);
			if (TUniquePtr<FJob>* Found = Jobs.Find(JobId))
			{
				FJob& Job = **Found;
				// Blocking pipelines may already have finished inside StartPipeline; a
				// non-blocking start that immediately dropped processing (no pipeline
				// stage scheduled) is reported as aborted so status() never spins.
				if (!Job.Snapshot.bFinished && !Job.Snapshot.bBlocking && !InPerformance->IsProcessing())
				{
					Job.Snapshot.Error = TEXT("performance stopped processing immediately after StartPipeline");
					FinishJob(Job, nullptr);
				}
				RefreshCounters(Job);
			}
		}
		return JobId;
	}

	bool GetSnapshot(int32 Id, FJobSnapshot& OutSnapshot)
	{
		FScopeLock Lock(&JobsLock);
		TUniquePtr<FJob>* Found = Jobs.Find(Id);
		if (!Found)
		{
			return false;
		}
		FJob& Job = **Found;
		// A running job whose asset vanished (GC after a rename/delete) is a stale job.
		if (!Job.Snapshot.bFinished && !Job.Weak.IsValid())
		{
			Job.Snapshot.Error = TEXT("performance asset was destroyed while processing");
			FinishJob(Job, nullptr);
		}
		RefreshCounters(Job);
		OutSnapshot = Job.Snapshot;
		return true;
	}

	bool Cancel(int32 Id, FString& OutError)
	{
		UMetaHumanPerformance* Perf = nullptr;
		{
			FScopeLock Lock(&JobsLock);
			TUniquePtr<FJob>* Found = Jobs.Find(Id);
			if (!Found)
			{
				OutError = FString::Printf(TEXT("unknown job %d"), Id);
				return false;
			}
			FJob& Job = **Found;
			if (Job.Snapshot.bFinished)
			{
				OutError = FString::Printf(TEXT("job %d already finished (%s)"), Id, *Job.Snapshot.Status);
				return false;
			}
			Job.Snapshot.bCancelRequested = true;
			Perf = Job.Weak.Get();
		}
		if (Perf)
		{
			// CancelPipeline is a no-op unless IsProcessing(); the finish delegate
			// resolves the job to 'cancelled' when the engine reports Aborted.
			Perf->CancelPipeline();
		}
		return true;
	}

	TArray<FJobSnapshot> List()
	{
		FScopeLock Lock(&JobsLock);
		TArray<FJobSnapshot> Result;
		Result.Reserve(Jobs.Num());
		for (TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
		{
			RefreshCounters(*Pair.Value);
			Result.Add(Pair.Value->Snapshot);
		}
		Result.Sort([](const FJobSnapshot& A, const FJobSnapshot& B) { return A.Id < B.Id; });
		return Result;
	}

	void Shutdown()
	{
		TArray<UMetaHumanPerformance*> ToCancel;
		{
			FScopeLock Lock(&JobsLock);
			for (TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
			{
				FJob& Job = *Pair.Value;
				if (!Job.Snapshot.bFinished)
				{
					if (UMetaHumanPerformance* Perf = Job.Weak.Get())
					{
						ToCancel.Add(Perf);
					}
					Job.Snapshot.bCancelRequested = true;
					Job.Snapshot.Error = TEXT("module shutdown");
					FinishJob(Job, nullptr);
				}
				UnbindJob(Job);
				Job.Strong.Reset();
			}
			Jobs.Empty();
		}
		for (UMetaHumanPerformance* Perf : ToCancel)
		{
			if (IsValid(Perf))
			{
				Perf->CancelPipeline();
			}
		}
	}
}

#else // !NSAI_METAHUMAN_PERFORMANCE_JOBS

namespace NSAIMetaHumanPerformanceJobs
{
	bool IsSupported() { return false; }
	int32 EstimateTotalPipelineStages(const UMetaHumanPerformance* /*InPerformance*/) { return 0; }
	int32 RunningJobId() { return 0; }
	int32 Start(UMetaHumanPerformance* /*InPerformance*/, bool /*bBlocking*/, FString& OutError, FString& OutCode)
	{
		OutCode = TEXT("Unsupported");
		OutError = TEXT("unsupported: MetaHuman Performance processing needs the MetaHuman (Animator) plugin compiled into NSAI_MetaHuman_Integration");
		return 0;
	}
	bool GetSnapshot(int32 /*Id*/, FJobSnapshot& /*OutSnapshot*/) { return false; }
	bool Cancel(int32 Id, FString& OutError)
	{
		OutError = FString::Printf(TEXT("unknown job %d (MetaHuman Performance processing not compiled in)"), Id);
		return false;
	}
	TArray<FJobSnapshot> List() { return {}; }
	void Shutdown() {}
}

#endif
