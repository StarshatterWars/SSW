// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"
#include "HyperPSOPrecachingTypes.h"

class UWorld;

namespace HyperPSOPrecaching
{
	FHyperPSOWorldPartitionStatus GetWorldPartitionStatus();
	void RecordWorldPartitionFrameTiming(float DeltaTime);
	void ApplyWorldPartitionSmoothProfileRuntime();
	void LogWorldPartitionStatus(const TCHAR* Reason = nullptr);
	void DumpWorldPartitionStreaming(UWorld* World);
	void ToggleWorldPartitionDebugDraw(UWorld* World);
}
