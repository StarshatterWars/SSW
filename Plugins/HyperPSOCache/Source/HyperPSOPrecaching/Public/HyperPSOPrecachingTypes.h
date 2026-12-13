// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"
#include "HyperPSOPrecachingTypes.generated.h"

UENUM(BlueprintType)
enum class EHyperPSOPrecachingBatchMode : uint8
{
	Background UMETA(DisplayName = "Background"),
	Fast UMETA(DisplayName = "Fast"),
	Precompile UMETA(DisplayName = "Precompile")
};

USTRUCT(BlueprintType)
struct HYPERPSOPRECACHING_API FHyperPSOPrecachingStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching")
	int32 RemainingPrecompiles = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching")
	bool bIsComplete = true;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching")
	bool bIsPrecompiling = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching")
	bool bIsBatchingPaused = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching")
	bool bShaderPipelineCacheEnabled = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching")
	bool bRuntimePSOPrecachingEnabled = false;
};

USTRUCT(BlueprintType)
struct HYPERPSOPRECACHING_API FHyperPSOWorldPartitionStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	bool bSmoothProfileEnabled = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	bool bSpikeDetectorEnabled = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	float SpikeThresholdMs = 40.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	float LastFrameTimeMs = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	float LastSpikeFrameTimeMs = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	int32 SpikeCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	int32 RemainingPrecompiles = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	bool bBlockOnSlowStreaming = false;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	int32 MaxLoadingStreamingCells = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	float UpdateStreamingStateTimeLimitMs = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	float AsyncLoadingTimeLimitMs = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	float LevelStreamingActorsUpdateTimeLimitMs = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Hyper|PSO Precaching|World Partition")
	int32 MaximumMakingVisibleLevels = 0;
};
