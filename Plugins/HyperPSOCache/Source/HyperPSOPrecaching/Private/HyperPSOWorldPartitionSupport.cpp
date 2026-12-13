// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOWorldPartitionSupport.h"

#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "HyperPSOPrecaching.h"
#include "HyperPSOPrecachingProjectSettings.h"
#include "HyperPSOPrecachingSettings.h"
#include "Misc/App.h"
#include "ShaderPipelineCache.h"

namespace HyperPSOPrecaching
{
	namespace WorldPartitionSupport
	{
		static double LastSpikeLogTime = 0.0;
		static constexpr double SpikeLogIntervalSeconds = 10.0;

		static void SetCVar(const TCHAR* Name, const FString& Value, EConsoleVariableFlags SetBy = ECVF_SetByProjectSetting)
		{
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				CVar->Set(*Value, SetBy);
			}
		}

		static void SetCVarBool(const TCHAR* Name, bool bValue, EConsoleVariableFlags SetBy = ECVF_SetByProjectSetting)
		{
			SetCVar(Name, bValue ? TEXT("1") : TEXT("0"), SetBy);
		}

		static void SetCVarInt(const TCHAR* Name, int32 Value, EConsoleVariableFlags SetBy = ECVF_SetByProjectSetting)
		{
			SetCVar(Name, LexToString(Value), SetBy);
		}

		static void SetCVarFloat(const TCHAR* Name, float Value, EConsoleVariableFlags SetBy = ECVF_SetByProjectSetting)
		{
			SetCVar(Name, FString::SanitizeFloat(Value), SetBy);
		}

		static UWorld* ResolveConsoleWorld(UWorld* PreferredWorld)
		{
			if (PreferredWorld)
			{
				return PreferredWorld;
			}

			if (!GEngine)
			{
				return nullptr;
			}

			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				UWorld* World = Context.World();
				if (World && World->IsGameWorld())
				{
					return World;
				}
			}

			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (UWorld* World = Context.World())
				{
					return World;
				}
			}

			return nullptr;
		}

		static void RunConsoleCommand(const TCHAR* Command, UWorld* World)
		{
			IConsoleManager::Get().ProcessUserConsoleInput(Command, *GLog, ResolveConsoleWorld(World));
		}
	}

	FHyperPSOWorldPartitionStatus GetWorldPartitionStatus()
	{
		FHyperPSOWorldPartitionStatus Status;
		Status.bSmoothProfileEnabled = CVarWorldPartitionSmoothProfileEnabled.GetValueOnGameThread() != 0;
		Status.bSpikeDetectorEnabled = CVarWorldPartitionSpikeDetectorEnabled.GetValueOnGameThread() != 0;
		Status.SpikeThresholdMs = CVarWorldPartitionSpikeThresholdMs.GetValueOnGameThread();
		Status.LastFrameTimeMs = GLastWorldPartitionFrameTimeMs;
		Status.LastSpikeFrameTimeMs = GLastWorldPartitionSpikeFrameTimeMs;
		Status.SpikeCount = GWorldPartitionSpikeCount;
		Status.RemainingPrecompiles = static_cast<int32>(FShaderPipelineCache::NumPrecompilesRemaining());
		Status.bBlockOnSlowStreaming = GetBoolCVar(TEXT("wp.Runtime.BlockOnSlowStreaming"));
		Status.MaxLoadingStreamingCells = GetIntCVar(TEXT("wp.Runtime.MaxLoadingStreamingCells"), 4);
		Status.UpdateStreamingStateTimeLimitMs = GetFloatCVar(TEXT("wp.Runtime.UpdateStreamingStateTimeLimit"), 0.0f);
		Status.AsyncLoadingTimeLimitMs = GetFloatCVar(TEXT("s.AsyncLoadingTimeLimit"), 5.0f);
		Status.LevelStreamingActorsUpdateTimeLimitMs = GetFloatCVar(TEXT("s.LevelStreamingActorsUpdateTimeLimit"), 5.0f);
		Status.MaximumMakingVisibleLevels = GetIntCVar(TEXT("LevelStreaming.MaximumMakingVisibleLevels"), 1);
		return Status;
	}

	void RecordWorldPartitionFrameTiming(float DeltaTime)
	{
		GLastWorldPartitionFrameTimeMs = DeltaTime * 1000.0f;

		if (CVarWorldPartitionSpikeDetectorEnabled.GetValueOnGameThread() == 0)
		{
			return;
		}

		if (!FApp::HasFocus())
		{
			return;
		}

		const uint32 RemainingPrecompiles = FShaderPipelineCache::NumPrecompilesRemaining();
		if (RemainingPrecompiles == 0 && !FShaderPipelineCache::IsPrecompiling())
		{
			return;
		}

		const float SpikeThresholdMs = FMath::Max(1.0f, CVarWorldPartitionSpikeThresholdMs.GetValueOnGameThread());
		if (GLastWorldPartitionFrameTimeMs < SpikeThresholdMs)
		{
			return;
		}

		++GWorldPartitionSpikeCount;
		GLastWorldPartitionSpikeFrameTimeMs = GLastWorldPartitionFrameTimeMs;

		const double CurrentTime = FPlatformTime::Seconds();
		if (CurrentTime - WorldPartitionSupport::LastSpikeLogTime < WorldPartitionSupport::SpikeLogIntervalSeconds)
		{
			return;
		}

		WorldPartitionSupport::LastSpikeLogTime = CurrentTime;

		UE_LOG(
			LogHyperPSOPrecaching,
			Warning,
			TEXT("World Partition spike: Frame=%.2fms, Threshold=%.2fms, Count=%d, RemainingPSO=%u, WPMaxLoadingCells=%d, WPUpdateLimit=%.2fms, LevelStreamingLimit=%.2fms, AsyncLoadingLimit=%.2fms, BlockOnSlowStreaming=%s"),
			GLastWorldPartitionFrameTimeMs,
			SpikeThresholdMs,
			GWorldPartitionSpikeCount,
			RemainingPrecompiles,
			GetIntCVar(TEXT("wp.Runtime.MaxLoadingStreamingCells"), 4),
			GetFloatCVar(TEXT("wp.Runtime.UpdateStreamingStateTimeLimit"), 0.0f),
			GetFloatCVar(TEXT("s.LevelStreamingActorsUpdateTimeLimit"), 5.0f),
			GetFloatCVar(TEXT("s.AsyncLoadingTimeLimit"), 5.0f),
			BoolToText(GetBoolCVar(TEXT("wp.Runtime.BlockOnSlowStreaming"))));
	}

	void ApplyWorldPartitionSmoothProfileRuntime()
	{
		const UHyperPSOPrecachingProjectSettings* Settings = GetDefault<UHyperPSOPrecachingProjectSettings>();
		if (!Settings)
		{
			return;
		}

		WorldPartitionSupport::SetCVarBool(TEXT("s.UseBackgroundLevelStreaming"), Settings->bUseBackgroundLevelStreaming, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("s.AsyncLoadingUseFullTimeLimit"), Settings->bAsyncLoadingUseFullTimeLimit, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.AsyncLoadingTimeLimit"), Settings->AsyncLoadingTimeLimitMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.PriorityAsyncLoadingExtraTime"), Settings->PriorityAsyncLoadingExtraTimeMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.LevelStreamingActorsUpdateTimeLimit"), Settings->LevelStreamingActorsUpdateTimeLimitMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.PriorityLevelStreamingActorsUpdateExtraTime"), Settings->PriorityLevelStreamingActorsUpdateExtraTimeMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.UnregisterComponentsTimeLimit"), Settings->UnregisterComponentsTimeLimitMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("s.LevelStreamingComponentsRegistrationGranularity"), Settings->ComponentRegistrationGranularity, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("s.LevelStreamingAddPrimitiveGranularity"), Settings->AddPrimitiveGranularity, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("s.LevelStreamingComponentsUnregistrationGranularity"), Settings->ComponentUnregistrationGranularity, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("s.LevelStreamingRouteActorInitializationGranularity"), Settings->ActorInitializationGranularity, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("s.ForceRouteActorInitializeNextFrame"), Settings->bForceActorInitializationToNextFrame, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("LevelStreaming.MaximumMakingVisibleLevels"), Settings->MaximumMakingVisibleLevels, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("LevelStreaming.MaximumMakingInvisibleLevels"), Settings->MaximumMakingInvisibleLevels, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("LevelStreaming.AllowIncrementalPreRegisterComponents"), Settings->bAllowIncrementalComponentRegistration, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("LevelStreaming.AllowIncrementalPreUnregisterComponents"), Settings->bAllowIncrementalComponentUnregistration, ECVF_SetByCode);

		WorldPartitionSupport::SetCVarBool(TEXT("s.AdaptiveAddToWorld.Enabled"), Settings->bEnableAdaptiveAddToWorld, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.AdaptiveAddToWorld.AddToWorldTimeSliceMin"), Settings->AdaptiveAddToWorldTimeSliceMinMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.AdaptiveAddToWorld.AddToWorldTimeSliceMax"), Settings->AdaptiveAddToWorldTimeSliceMaxMs, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("s.AdaptiveAddToWorld.TargetMaxTimeRemaining"), Settings->AdaptiveAddToWorldTargetMaxTimeRemainingSeconds, ECVF_SetByCode);

		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.BlockOnSlowStreaming"), Settings->bBlockOnSlowWorldPartitionStreaming, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.DisplayStreamingPerformanceForNonBlockingStreaming"), Settings->bDisplayStreamingPerformanceForNonBlockingStreaming, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.UpdateStreaming.EnableOptimization"), Settings->bEnableWorldPartitionUpdateOptimization, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.UpdateStreaming.EnableAsyncUpdate"), Settings->bEnableAsyncWorldPartitionUpdate, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("wp.Runtime.UpdateStreaming.ForceUpdateFrameCount"), Settings->WorldPartitionForceUpdateFrameCount, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("wp.Runtime.MaxLoadingStreamingCells"), Settings->MaxLoadingStreamingCells, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarFloat(TEXT("wp.Runtime.UpdateStreamingStateTimeLimit"), Settings->WorldPartitionUpdateStreamingStateTimeLimitMs, ECVF_SetByCode);

		WorldPartitionSupport::SetCVarBool(TEXT("s.ForceGCAfterLevelStreamedOut"), Settings->bForceGCAfterLevelStreamedOut, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("s.ContinuouslyIncrementalGCWhileLevelsPendingPurge"), Settings->bContinuouslyIncrementalGCWhileLevelsPendingPurge, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("s.ContinuouslyIncrementalGCWhileActorsPendingPurge"), Settings->bContinuouslyIncrementalGCWhileActorsPendingPurge, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("wp.Runtime.LevelStreamingContinuouslyIncrementalGCWhileLevelsPendingPurgeForWP"), Settings->WorldPartitionIncrementalGCLevelsPendingPurge, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("wp.Runtime.LevelStreamingContinuouslyIncrementalGCWhileActorsPendingPurgeForWP"), Settings->WorldPartitionIncrementalGCActorsPendingPurge, ECVF_SetByCode);

		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.HLOD.WarmupEnabled"), Settings->bEnableHLODWarmup, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.HLOD.WarmupVT"), Settings->bEnableHLODVirtualTextureWarmup, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.HLOD.WarmupNanite"), Settings->bEnableHLODNaniteWarmup, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarInt(TEXT("wp.Runtime.HLOD.WarmupNumFrames"), Settings->HLODWarmupFrames, ECVF_SetByCode);
		WorldPartitionSupport::SetCVarBool(TEXT("wp.Runtime.HLOD.WarmupDebugDraw"), Settings->bDrawHLODWarmup, ECVF_SetByCode);

		CVarWorldPartitionSmoothProfileEnabled.AsVariable()->Set(1, ECVF_SetByCode);
	}

	void LogWorldPartitionStatus(const TCHAR* Reason)
	{
		const FHyperPSOWorldPartitionStatus Status = GetWorldPartitionStatus();

		UE_LOG(
			LogHyperPSOPrecaching,
			Display,
			TEXT("%sWorld Partition status: SmoothProfile=%s, SpikeDetector=%s, LastFrame=%.2fms, LastSpike=%.2fms, SpikeCount=%d, RemainingPSO=%d, BlockOnSlowStreaming=%s, MaxLoadingCells=%d, WPUpdateLimit=%.2fms, AsyncLoadingLimit=%.2fms, LevelStreamingLimit=%.2fms, MaxVisible=%d"),
			Reason ? Reason : TEXT(""),
			Status.bSmoothProfileEnabled ? TEXT("true") : TEXT("false"),
			Status.bSpikeDetectorEnabled ? TEXT("true") : TEXT("false"),
			Status.LastFrameTimeMs,
			Status.LastSpikeFrameTimeMs,
			Status.SpikeCount,
			Status.RemainingPrecompiles,
			Status.bBlockOnSlowStreaming ? TEXT("true") : TEXT("false"),
			Status.MaxLoadingStreamingCells,
			Status.UpdateStreamingStateTimeLimitMs,
			Status.AsyncLoadingTimeLimitMs,
			Status.LevelStreamingActorsUpdateTimeLimitMs,
			Status.MaximumMakingVisibleLevels);
	}

	void DumpWorldPartitionStreaming(UWorld* World)
	{
		WorldPartitionSupport::RunConsoleCommand(TEXT("wp.Runtime.DumpStreamingSources"), World);
		WorldPartitionSupport::RunConsoleCommand(TEXT("wp.Runtime.DumpWorldPartitions"), World);
	}

	void ToggleWorldPartitionDebugDraw(UWorld* World)
	{
		WorldPartitionSupport::RunConsoleCommand(TEXT("wp.Runtime.ToggleDrawStreamingSources"), World);
		WorldPartitionSupport::RunConsoleCommand(TEXT("wp.Runtime.ToggleDrawStreamingPerfs"), World);
		WorldPartitionSupport::RunConsoleCommand(TEXT("wp.Runtime.ToggleDrawRuntimeCellsDetails"), World);
	}
}
