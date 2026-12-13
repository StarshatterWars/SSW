// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "HyperPSOPrecachingTypes.h"
#include "HyperPSOPrecachingLibrary.generated.h"

UCLASS()
class HYPERPSOPRECACHING_API UHyperPSOPrecachingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Hyper|PSO Precaching")
	static FHyperPSOPrecachingStatus GetPSOPrecachingStatus();

	UFUNCTION(BlueprintPure, Category = "Hyper|PSO Precaching")
	static int32 GetRemainingPSOPrecompiles();

	UFUNCTION(BlueprintPure, Category = "Hyper|PSO Precaching")
	static bool IsPSOPrecachingComplete();

	UFUNCTION(BlueprintPure, Category = "Hyper|PSO Precaching|World Partition")
	static FHyperPSOWorldPartitionStatus GetWorldPartitionStatus();

	UFUNCTION(BlueprintCallable, Category = "Hyper|PSO Precaching")
	static void SetPSOPrecompileBatchMode(EHyperPSOPrecachingBatchMode BatchMode);

	UFUNCTION(BlueprintCallable, Category = "Hyper|PSO Precaching")
	static void PausePSOPrecompileBatching();

	UFUNCTION(BlueprintCallable, Category = "Hyper|PSO Precaching")
	static void ResumePSOPrecompileBatching();

	UFUNCTION(BlueprintCallable, Category = "Hyper|PSO Precaching")
	static bool SavePSOPipelineCache();

	UFUNCTION(BlueprintCallable, Category = "Hyper|PSO Precaching|World Partition")
	static void ApplyWorldPartitionSmoothStreamingProfile();

	UFUNCTION(BlueprintCallable, Category = "Hyper|PSO Precaching|World Partition")
	static void LogWorldPartitionStatus();
};
