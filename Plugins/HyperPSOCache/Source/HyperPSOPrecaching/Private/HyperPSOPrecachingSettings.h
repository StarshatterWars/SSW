// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "HAL/IConsoleManager.h"

namespace HyperPSOPrecaching
{
	extern TAutoConsoleVariable<int32> CVarStartupBatchMode;
	extern TAutoConsoleVariable<int32> CVarStartupResume;
	extern TAutoConsoleVariable<int32> CVarDebugScreen;
	extern TAutoConsoleVariable<float> CVarDebugLogInterval;

	extern TAutoConsoleVariable<int32> CVarStartupScreenEnabled;
	extern TAutoConsoleVariable<int32> CVarStartupScreenAllowInEditor;
	extern TAutoConsoleVariable<int32> CVarStartupScreenUseForMapLoads;
	extern TAutoConsoleVariable<float> CVarStartupScreenMinDisplayTime;
	extern TAutoConsoleVariable<float> CVarStartupScreenGraceTime;
	extern TAutoConsoleVariable<float> CVarStartupScreenMaxWaitTime;

	extern TAutoConsoleVariable<int32> CVarWorldPartitionSmoothProfileEnabled;
	extern TAutoConsoleVariable<int32> CVarWorldPartitionSpikeDetectorEnabled;
	extern TAutoConsoleVariable<float> CVarWorldPartitionSpikeThresholdMs;
	extern TAutoConsoleVariable<int32> CVarWorldPartitionDebugScreen;

	extern float GLastWorldPartitionFrameTimeMs;
	extern float GLastWorldPartitionSpikeFrameTimeMs;
	extern int32 GWorldPartitionSpikeCount;

	bool GetBoolCVar(const TCHAR* Name);
	int32 GetIntCVar(const TCHAR* Name, int32 DefaultValue = 0);
	float GetFloatCVar(const TCHAR* Name, float DefaultValue = 0.0f);
	const TCHAR* BoolToText(bool bValue);
	const TCHAR* BatchModeToText(int32 BatchModeValue);
	void ApplyProjectSettingsToConsoleVariables();
}
