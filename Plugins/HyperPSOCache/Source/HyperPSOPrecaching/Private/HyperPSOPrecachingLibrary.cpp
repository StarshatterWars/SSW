// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOPrecachingLibrary.h"

#include "HAL/IConsoleManager.h"
#include "HyperPSOWorldPartitionSupport.h"
#include "PipelineFileCache.h"
#include "ShaderPipelineCache.h"

namespace HyperPSOPrecachingLibrary
{
	static bool GetBoolCVar(const TCHAR* Name)
	{
		if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			return CVar->GetInt() != 0;
		}

		return false;
	}

	static FShaderPipelineCache::BatchMode ToShaderPipelineBatchMode(EHyperPSOPrecachingBatchMode BatchMode)
	{
		switch (BatchMode)
		{
		case EHyperPSOPrecachingBatchMode::Background:
			return FShaderPipelineCache::BatchMode::Background;
		case EHyperPSOPrecachingBatchMode::Fast:
			return FShaderPipelineCache::BatchMode::Fast;
		case EHyperPSOPrecachingBatchMode::Precompile:
		default:
			return FShaderPipelineCache::BatchMode::Precompile;
		}
	}
}

FHyperPSOPrecachingStatus UHyperPSOPrecachingLibrary::GetPSOPrecachingStatus()
{
	FHyperPSOPrecachingStatus Status;

	Status.RemainingPrecompiles = static_cast<int32>(FShaderPipelineCache::NumPrecompilesRemaining());
	Status.bIsComplete = Status.RemainingPrecompiles == 0;
	Status.bIsPrecompiling = FShaderPipelineCache::IsPrecompiling();
	Status.bIsBatchingPaused = FShaderPipelineCache::IsBatchingPaused();
	Status.bShaderPipelineCacheEnabled = HyperPSOPrecachingLibrary::GetBoolCVar(TEXT("r.ShaderPipelineCache.Enabled"));
	Status.bRuntimePSOPrecachingEnabled = HyperPSOPrecachingLibrary::GetBoolCVar(TEXT("r.PSOPrecaching"));

	return Status;
}

int32 UHyperPSOPrecachingLibrary::GetRemainingPSOPrecompiles()
{
	return GetPSOPrecachingStatus().RemainingPrecompiles;
}

bool UHyperPSOPrecachingLibrary::IsPSOPrecachingComplete()
{
	return GetPSOPrecachingStatus().bIsComplete;
}

FHyperPSOWorldPartitionStatus UHyperPSOPrecachingLibrary::GetWorldPartitionStatus()
{
	return HyperPSOPrecaching::GetWorldPartitionStatus();
}

void UHyperPSOPrecachingLibrary::SetPSOPrecompileBatchMode(EHyperPSOPrecachingBatchMode BatchMode)
{
	FShaderPipelineCache::SetBatchMode(HyperPSOPrecachingLibrary::ToShaderPipelineBatchMode(BatchMode));
}

void UHyperPSOPrecachingLibrary::PausePSOPrecompileBatching()
{
	FShaderPipelineCache::PauseBatching();
}

void UHyperPSOPrecachingLibrary::ResumePSOPrecompileBatching()
{
	FShaderPipelineCache::ResumeBatching();
}

bool UHyperPSOPrecachingLibrary::SavePSOPipelineCache()
{
	return FShaderPipelineCache::SavePipelineFileCache(FPipelineFileCacheManager::SaveMode::Incremental);
}

void UHyperPSOPrecachingLibrary::ApplyWorldPartitionSmoothStreamingProfile()
{
	HyperPSOPrecaching::ApplyWorldPartitionSmoothProfileRuntime();
}

void UHyperPSOPrecachingLibrary::LogWorldPartitionStatus()
{
	HyperPSOPrecaching::LogWorldPartitionStatus();
}
