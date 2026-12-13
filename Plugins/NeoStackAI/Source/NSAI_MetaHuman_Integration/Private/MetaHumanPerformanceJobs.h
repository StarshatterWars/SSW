// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Job registry for UMetaHumanPerformance processing (MetaHuman Animator).
// One performance processes at a time in the engine (static
// UMetaHumanPerformance::CurrentlyProcessedPerformance, MetaHumanPerformance.h:709-710),
// so the registry keeps at most one running job and a bounded history, and
// drives completion from UMetaHumanPerformance::OnProcessingFinished() rather
// than a ticker. Shape mirrors NSAIPCGStandalone (PCGStandaloneGeneration.h).

#pragma once

#include "CoreMinimal.h"
#include "Misc/EngineVersionComparison.h"

#ifndef WITH_NSAI_METAHUMAN_INTEGRATION
#define WITH_NSAI_METAHUMAN_INTEGRATION 0
#endif
#ifndef NSAI_HAS_METAHUMAN_PERFORMANCE
#define NSAI_HAS_METAHUMAN_PERFORMANCE 0
#endif

#if WITH_NSAI_METAHUMAN_INTEGRATION && WITH_EDITOR && NSAI_HAS_METAHUMAN_PERFORMANCE && !defined(NSAI_METAHUMAN_DISABLED)
#define NSAI_METAHUMAN_PERFORMANCE_JOBS 1
#else
#define NSAI_METAHUMAN_PERFORMANCE_JOBS 0
#endif

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
#define NSAI_MH_PERF_58 1
#else
#define NSAI_MH_PERF_58 0
#endif

// UMetaHumanPerformanceExport*Settings::bRemoveRedundantKeys arrived in 5.7 (5.6 has no such option).
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
#define NSAI_MH_PERF_57 1
#else
#define NSAI_MH_PERF_57 0
#endif

class UMetaHumanPerformance;

namespace NSAIMetaHumanPerformanceJobs
{
	struct FJobSnapshot
	{
		int32 Id = 0;
		/** running | completed | aborted | cancelled */
		FString Status;
		bool bFinished = false;
		bool bCancelRequested = false;
		bool bBlocking = false;
		FString AssetPath;
		double ElapsedSeconds = 0.0;
		/** Number of OnFrameProcessed broadcasts observed. */
		int32 FramesProcessed = 0;
		/** Last frame index reported by OnFrameProcessed (-1 when none yet). */
		int32 LastFrame = -1;
		/** Pipeline stage counters read from the performance at snapshot time. */
		int32 Stage = 0;
		/** EstimateTotalPipelineStages() at snapshot time (0 before 5.8 or when the asset is gone). */
		int32 TotalStages = 0;
		int32 FrameRangeIndex = 0;
		int32 FrameRanges = 0;
		/** Last stage index reported by OnStageProcessingFinished (-1 when none). */
		int32 LastStageFinished = -1;
		/** UE::MetaHuman::Pipeline::EPipelineExitStatus name ("Ok", "Aborted", ...) once finished. */
		FString ExitStatus;
		FString Error;
	};

	/** True when the MetaHumanPerformance module was compiled into this binding. */
	bool IsSupported();

	/**
	 * Local replica of UMetaHumanPerformance::GetTotalPipelineStage(). That accessor
	 * is declared without METAHUMANPERFORMANCE_API on a UCLASS(MinimalAPI) class
	 * (5.8 MetaHumanPerformance.h:575, class at :80) and defined out of line
	 * (MetaHumanPerformance.cpp:3309-3345), so calling it from this module is an
	 * unresolved external. This mirrors the exported-state part of that body:
	 *   Audio        -> 1
	 *   MonoFootage  -> bBodyTracking ? 5 (worst case; BodyTrackerFinalPipelineStage
	 *                   is private, h:688) : 1
	 *   DepthFootage -> 1 + (SolveType != Preview) + (!bSkipFiltering)
	 * Returns 0 on UE 5.7 (no MonoFootage / body tracking) or for a null asset.
	 */
	int32 EstimateTotalPipelineStages(const UMetaHumanPerformance* InPerformance);

	/**
	 * Start processing InPerformance. Returns the job id (> 0) or 0 with OutError and
	 * OutCode set. OutCode is one of: "InvalidAsset", "AlreadyProcessing", "Disabled",
	 * "NoFrames" (the last two are EStartPipelineErrorType names). "Disabled" carries
	 * UMetaHumanPerformance::GetCannotProcessTooltipText() in OutError.
	 * bBlocking forwards to SetBlockingProcessing (synchronous pipeline on the caller thread).
	 */
	int32 Start(UMetaHumanPerformance* InPerformance, bool bBlocking, FString& OutError, FString& OutCode);

	bool GetSnapshot(int32 Id, FJobSnapshot& OutSnapshot);

	/** Request cancellation (CancelPipeline). False when the job is unknown or already finished. */
	bool Cancel(int32 Id, FString& OutError);

	TArray<FJobSnapshot> List();

	/** Id of the currently running job, or 0. */
	int32 RunningJobId();

	/** Cancels running jobs, unbinds delegates and drops all retained state. Called at module shutdown. */
	void Shutdown();
}
