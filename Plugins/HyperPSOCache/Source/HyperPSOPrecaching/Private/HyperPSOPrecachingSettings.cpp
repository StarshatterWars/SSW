// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOPrecachingSettings.h"

namespace HyperPSOPrecaching
{
	TAutoConsoleVariable<int32> CVarStartupBatchMode(
		TEXT("hyper.PSO.StartupBatchMode"),
		2,
		TEXT("Batch mode used while the plugin's loading screen is active. -1 disables control, 0=Background, 1=Fast, 2=Precompile. Returns to Background when the screen closes."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarStartupResume(
		TEXT("hyper.PSO.StartupResume"),
		1,
		TEXT("If non-zero, resumes shader pipeline cache batching when the plugin prepares its loading screen."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarDebugScreen(
		TEXT("hyper.PSO.DebugScreen"),
		0,
		TEXT("If non-zero, shows PSO precache status on screen while running or in PIE."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarDebugLogInterval(
		TEXT("hyper.PSO.DebugLogInterval"),
		0.0f,
		TEXT("Seconds between automatic PSO status log lines. 0 disables periodic logging."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarStartupScreenEnabled(
		TEXT("hyper.PSO.StartupScreen.Enabled"),
		1,
		TEXT("If non-zero, installs the Hyper PSO MoviePlayer loading screen."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarStartupScreenAllowInEditor(
		TEXT("hyper.PSO.StartupScreen.AllowInEditor"),
		0,
		TEXT("Legacy editor test switch for real editor sessions. UnrealEditor.exe standalone launches use a safe automatic viewport preview instead of blocking MoviePlayer startup."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarStartupScreenUseForMapLoads(
		TEXT("hyper.PSO.StartupScreen.UseForMapLoads"),
		1,
		TEXT("If non-zero, also installs the Hyper PSO loading screen for later MoviePlayer map loads."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarStartupScreenMinDisplayTime(
		TEXT("hyper.PSO.StartupScreen.MinDisplayTime"),
		0.75f,
		TEXT("Minimum seconds to keep the Hyper PSO loading screen visible once shown."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarStartupScreenGraceTime(
		TEXT("hyper.PSO.StartupScreen.GraceTime"),
		1.0f,
		TEXT("Seconds to wait for PSO work to appear before closing a no-work loading screen."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarStartupScreenMaxWaitTime(
		TEXT("hyper.PSO.StartupScreen.MaxWaitTime"),
		180.0f,
		TEXT("Maximum PSO wait after engine loading completes. Invalid or non-positive values use the safe 180-second default; the maximum is 600 seconds."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarWorldPartitionSmoothProfileEnabled(
		TEXT("hyper.PSO.WorldPartition.SmoothProfile.Enabled"),
		0,
		TEXT("If non-zero, applies Hyper's smooth World Partition streaming cvar profile from project settings."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarWorldPartitionSpikeDetectorEnabled(
		TEXT("hyper.PSO.WorldPartition.SpikeDetector.Enabled"),
		0,
		TEXT("If non-zero, logs focused frames that exceed hyper.PSO.WorldPartition.SpikeDetector.ThresholdMs while PSO work is active."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarWorldPartitionSpikeThresholdMs(
		TEXT("hyper.PSO.WorldPartition.SpikeDetector.ThresholdMs"),
		40.0f,
		TEXT("Frame time in milliseconds that counts as a World Partition/PSO spike for Hyper diagnostics."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarWorldPartitionDebugScreen(
		TEXT("hyper.PSO.WorldPartition.DebugScreen"),
		0,
		TEXT("If non-zero, shows World Partition spike and streaming cvar status on screen."),
		ECVF_Default);

	float GLastWorldPartitionFrameTimeMs = 0.0f;
	float GLastWorldPartitionSpikeFrameTimeMs = 0.0f;
	int32 GWorldPartitionSpikeCount = 0;

	bool GetBoolCVar(const TCHAR* Name)
	{
		if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			return CVar->GetInt() != 0;
		}

		return false;
	}

	int32 GetIntCVar(const TCHAR* Name, int32 DefaultValue)
	{
		if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			return CVar->GetInt();
		}

		return DefaultValue;
	}

	float GetFloatCVar(const TCHAR* Name, float DefaultValue)
	{
		if (const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			return CVar->GetFloat();
		}

		return DefaultValue;
	}

	const TCHAR* BoolToText(bool bValue)
	{
		return bValue ? TEXT("true") : TEXT("false");
	}

	const TCHAR* BatchModeToText(int32 BatchModeValue)
	{
		switch (BatchModeValue)
		{
		case 0:
			return TEXT("Background");
		case 1:
			return TEXT("Fast");
		case 2:
			return TEXT("Precompile");
		default:
			return TEXT("Disabled");
		}
	}
}
