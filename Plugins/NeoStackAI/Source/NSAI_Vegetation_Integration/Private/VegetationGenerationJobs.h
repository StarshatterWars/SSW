// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Vegetation generation jobs: a thin wrapper over the shared NSAIPCGStandalone registry
// (Public/NSAIPCGStandaloneGeneration.h of NSAI_PCG_Integration). Runs a Procedural
// Vegetation graph on a UPCGDefaultExecutionSource exactly as FPVEditor::Initialize does
// (PVEditor.cpp:93-107) and, when inspection is enabled, summarises the UPVData reaching
// every Export node at completion (collection group counts, foliage group presence).

#pragma once

#include "CoreMinimal.h"

#ifndef WITH_NSAI_VEGETATION_INTEGRATION
#define WITH_NSAI_VEGETATION_INTEGRATION 0
#endif

class UProceduralVegetationInterface;

namespace NSAIVegetationJobs
{
	/** Returns the job id (> 0) or 0 with OutError set. Poll with the pcg_generation_* globals. */
	int32 Start(UProceduralVegetationInterface* Vegetation, int32 Seed, bool bInspect, FString& OutError);

	/** Human-readable availability (5.8 execution sources + PVE plugin). */
	bool IsSupported(FString& OutReason);
}
