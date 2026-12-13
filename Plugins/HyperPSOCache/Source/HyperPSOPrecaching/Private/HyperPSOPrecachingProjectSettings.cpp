// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOPrecachingProjectSettings.h"

#include "Engine/Font.h"
#include "Fonts/CompositeFont.h"
#include "HAL/IConsoleManager.h"
#include "HyperPSOPrecachingSettings.h"
#include "HyperPSOProjectSetup.h"
#include "HyperPSOPrecaching.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

#if WITH_EDITOR
#include "Settings/ProjectPackagingSettings.h"
#endif

#define LOCTEXT_NAMESPACE "HyperPSOPrecachingProjectSettings"

namespace HyperPSOPrecachingProjectSettings
{
	static int32 ToStartupBatchModeValue(EHyperPSOPrecachingBatchMode BatchMode)
	{
		switch (BatchMode)
		{
		case EHyperPSOPrecachingBatchMode::Background:
			return 0;
		case EHyperPSOPrecachingBatchMode::Fast:
			return 1;
		case EHyperPSOPrecachingBatchMode::Precompile:
		default:
			return 2;
		}
	}

	static void SetCVar(const TCHAR* Name, const FString& Value)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			// Respect higher-priority project/device/console overrides without
			// producing a warning every time a screen or settings panel updates.
			if ((CVar->GetFlags() & ECVF_SetByMask) <= ECVF_SetByProjectSetting
				&& CVar->GetString() != Value)
			{
				CVar->Set(*Value, ECVF_SetByProjectSetting);
			}
		}
	}

	static void SetEngineDefault(const TCHAR* Name, const TCHAR* DefaultValue)
	{
		FString Value(DefaultValue);
		// Follow the effective ini hierarchy, including intentional user choices.
		for (const TCHAR* Section : { TEXT("/Script/Engine.RendererSettings"), TEXT("SystemSettings"), TEXT("ConsoleVariables") })
		{
			FString Configured;
			if (GConfig && GConfig->GetString(Section, Name, Configured, GEngineIni))
			{
				Value = Configured;
			}
		}
		SetCVar(Name, Value);
	}

	static FString ProjectDefaultEngineIni()
	{
		return FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultEngine.ini"));
	}

	static FString ProjectDefaultGameIni()
	{
		return FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultGame.ini"));
	}

	static void SaveProjectDefaults(const FString& Filename)
	{
		if (FConfigFile* File = GConfig->Find(Filename))
		{
			// Default ini files loaded via Find are NoSave in UE 5.8. Flush is
			// for generated hierarchies; explicitly write this source file instead.
			const bool bWasNoSave = File->NoSave;
			File->NoSave = false;
			const bool bSaved = File->Write(Filename);
			File->NoSave = bWasNoSave;
			if (!bSaved)
			{
				UE_LOG(LogHyperPSOPrecaching, Warning, TEXT("Could not save recommended setup to %s. Make the project Config folder writable and use Restore Recommended Setup."), *Filename);
			}
		}
	}

	static void AddFontDirectoryToCook(const TSoftObjectPtr<UFont>& Font)
	{
		const FSoftObjectPath FontPath = Font.ToSoftObjectPath();
		if (!FontPath.IsValid())
		{
			return;
		}

		const FString PackageDirectory = FPackageName::GetLongPackagePath(FontPath.GetLongPackageName());
		if (PackageDirectory.IsEmpty() || PackageDirectory.StartsWith(TEXT("/Engine/")))
		{
			return;
		}

		const FString DefaultGameIni = ProjectDefaultGameIni();
		if (!GConfig->Find(DefaultGameIni)) { GConfig->Add(DefaultGameIni, FConfigFile()); }
		const TCHAR* PackagingSettingsSection = TEXT("/Script/UnrealEd.ProjectPackagingSettings");
		const TCHAR* DirectoriesToAlwaysCookKey = TEXT("DirectoriesToAlwaysCook");
		TArray<FString> DirectoriesToAlwaysCook;
		GConfig->GetArray(PackagingSettingsSection, DirectoriesToAlwaysCookKey, DirectoriesToAlwaysCook, DefaultGameIni);
		const int32 PreviousCount = DirectoriesToAlwaysCook.Num();
		DirectoriesToAlwaysCook.AddUnique(FString::Printf(TEXT("(Path=\"%s\")"), *PackageDirectory));
		if (DirectoriesToAlwaysCook.Num() != PreviousCount)
		{
			GConfig->SetArray(PackagingSettingsSection, DirectoriesToAlwaysCookKey, DirectoriesToAlwaysCook, DefaultGameIni);
			SaveProjectDefaults(DefaultGameIni);
		}
		TArray<FString> EffectiveDirectories;
		GConfig->GetArray(PackagingSettingsSection, DirectoriesToAlwaysCookKey, EffectiveDirectories, GGameIni);
		EffectiveDirectories.AddUnique(FString::Printf(TEXT("(Path=\"%s\")"), *PackageDirectory));
		GConfig->SetArray(PackagingSettingsSection, DirectoriesToAlwaysCookKey, EffectiveDirectories, GGameIni);
	}

#if WITH_EDITOR
	static void UpdateProjectSetup(const TSoftObjectPtr<UFont>& Font, bool bOverwriteExisting)
	{
		if (!GConfig)
		{
			return;
		}
		const FString EngineFile = ProjectDefaultEngineIni();
		const FString GameFile = ProjectDefaultGameIni();
		if (HyperPSOPrecaching::ApplyRecommendedConfigDefaults(*GConfig, EngineFile, GameFile, bOverwriteExisting))
		{
			SaveProjectDefaults(EngineFile);
			SaveProjectDefaults(GameFile);
		}
		HyperPSOPrecaching::SyncRecommendedConfig(*GConfig, EngineFile, GameFile, GEngineIni, GGameIni, bOverwriteExisting);
		AddFontDirectoryToCook(Font);
		// Cooking may happen in this same editor process, so disk-only changes
		// are insufficient once the packaging settings CDO has been created.
		GetMutableDefault<UProjectPackagingSettings>()->ReloadConfig();
	}
#endif
}

UHyperPSOPrecachingProjectSettings::UHyperPSOPrecachingProjectSettings()
{
	CategoryName = TEXT("Game");
	SectionName = TEXT("HyperPSOPrecaching");
	StartupTitleText = LOCTEXT("DefaultStartupTitle", "Preparing shaders");
	MapLoadTitleText = LOCTEXT("DefaultMapLoadTitle", "Preparing level shaders");
	CheckingCacheText = LOCTEXT("DefaultCheckingCache", "Checking shader cache");
	PreparingCacheText = LOCTEXT("DefaultPreparingCache", "Optimizing shader cache");
	StartingGameText = LOCTEXT("DefaultStartingGame", "Starting game");
}

FName UHyperPSOPrecachingProjectSettings::GetContainerName() const
{
	return TEXT("Project");
}

FName UHyperPSOPrecachingProjectSettings::GetCategoryName() const
{
	return TEXT("Game");
}

FName UHyperPSOPrecachingProjectSettings::GetSectionName() const
{
	return TEXT("HyperPSOPrecaching");
}

#if WITH_EDITOR
FText UHyperPSOPrecachingProjectSettings::GetSectionText() const
{
	return LOCTEXT("SectionText", "Hyper PSO Precaching");
}

FText UHyperPSOPrecachingProjectSettings::GetSectionDescription() const
{
	return LOCTEXT("SectionDescription", "Recommended defaults are configured automatically. Customize what players see; no Blueprint or C++ setup is required.");
}

void UHyperPSOPrecachingProjectSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UHyperPSOPrecachingProjectSettings, LoadingScreenFont))
	{
		HyperPSOPrecachingProjectSettings::AddFontDirectoryToCook(LoadingScreenFont);
		GetMutableDefault<UProjectPackagingSettings>()->ReloadConfig();
	}

	HyperPSOPrecaching::ApplyProjectSettingsToConsoleVariables();
}

void UHyperPSOPrecachingProjectSettings::ApplyRecommendedProjectSetup()
{
	HyperPSOPrecachingProjectSettings::UpdateProjectSetup(LoadingScreenFont, true);
	HyperPSOPrecaching::ApplyProjectSettingsToConsoleVariables();
}

void UHyperPSOPrecachingProjectSettings::EnsureRecommendedProjectSetup()
{
	HyperPSOPrecachingProjectSettings::UpdateProjectSetup(LoadingScreenFont, false);
	HyperPSOPrecaching::ApplyProjectSettingsToConsoleVariables();
}
#endif

TArray<FString> UHyperPSOPrecachingProjectSettings::GetTypefaceFontNameOptions() const
{
	TArray<FString> Options;
	Options.Add(TEXT("Regular"));
	Options.Add(TEXT("Bold"));
	Options.Add(TEXT("Italic"));
	Options.Add(TEXT("Light"));
	Options.Add(TEXT("Medium"));

	const UFont* Font = Cast<UFont>(LoadingScreenFont.LoadSynchronous());
	if (Font)
	{
		if (const FCompositeFont* CompositeFont = Font->GetCompositeFont())
		{
			for (const FTypefaceEntry& FontEntry : CompositeFont->DefaultTypeface.Fonts)
			{
				if (!FontEntry.Name.IsNone())
				{
					Options.AddUnique(FontEntry.Name.ToString());
				}
			}
		}
	}

	Options.Sort();
	return Options;
}

namespace HyperPSOPrecaching
{
	void ApplyProjectSettingsToConsoleVariables()
	{
		const UHyperPSOPrecachingProjectSettings* Settings = GetDefault<UHyperPSOPrecachingProjectSettings>();
		if (!Settings)
		{
			return;
		}

		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupScreen.Enabled"), Settings->bEnableLoadingScreen ? TEXT("1") : TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupScreen.AllowInEditor"), Settings->bAllowLoadingScreenInEditor ? TEXT("1") : TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupScreen.UseForMapLoads"), Settings->bUseLoadingScreenForMapLoads ? TEXT("1") : TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupResume"), Settings->bResumeBatchingOnStartup ? TEXT("1") : TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupBatchMode"), LexToString(Settings->bApplyStartupBatchMode ? HyperPSOPrecachingProjectSettings::ToStartupBatchModeValue(Settings->StartupBatchMode) : -1));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupScreen.MinDisplayTime"), FString::SanitizeFloat(Settings->MinimumDisplayTime));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupScreen.GraceTime"), FString::SanitizeFloat(Settings->NoWorkGraceTime));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.StartupScreen.MaxWaitTime"), FString::SanitizeFloat(Settings->SafetyTimeout));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.WorldPartition.SmoothProfile.Enabled"), Settings->bApplySmoothWorldPartitionStreamingProfile ? TEXT("1") : TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.WorldPartition.SpikeDetector.Enabled"), Settings->bEnableWorldPartitionSpikeDetector ? TEXT("1") : TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.WorldPartition.SpikeDetector.ThresholdMs"), FString::SanitizeFloat(Settings->WorldPartitionSpikeThresholdMs));
		HyperPSOPrecachingProjectSettings::SetCVar(TEXT("hyper.PSO.WorldPartition.DebugScreen"), Settings->bShowWorldPartitionDebugOverlay ? TEXT("1") : TEXT("0"));

		HyperPSOPrecachingProjectSettings::SetEngineDefault(TEXT("r.PSOPrecaching"), TEXT("1"));
		HyperPSOPrecachingProjectSettings::SetEngineDefault(TEXT("r.PSOPrecache.ProxyCreationStrategy"), TEXT("2"));
		HyperPSOPrecachingProjectSettings::SetEngineDefault(TEXT("r.SkipDrawOnPSOPrecaching"), TEXT("0"));
		HyperPSOPrecachingProjectSettings::SetEngineDefault(TEXT("r.ShaderPipelineCache.Enabled"), TEXT("1"));
		HyperPSOPrecachingProjectSettings::SetEngineDefault(TEXT("r.ShaderPipelineCache.StartupMode"), TEXT("1"));

		if (CVarWorldPartitionSmoothProfileEnabled.GetValueOnGameThread() != 0)
		{
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.UseBackgroundLevelStreaming"), Settings->bUseBackgroundLevelStreaming ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.AsyncLoadingUseFullTimeLimit"), Settings->bAsyncLoadingUseFullTimeLimit ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.AsyncLoadingTimeLimit"), FString::SanitizeFloat(Settings->AsyncLoadingTimeLimitMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.PriorityAsyncLoadingExtraTime"), FString::SanitizeFloat(Settings->PriorityAsyncLoadingExtraTimeMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.LevelStreamingActorsUpdateTimeLimit"), FString::SanitizeFloat(Settings->LevelStreamingActorsUpdateTimeLimitMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.PriorityLevelStreamingActorsUpdateExtraTime"), FString::SanitizeFloat(Settings->PriorityLevelStreamingActorsUpdateExtraTimeMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.UnregisterComponentsTimeLimit"), FString::SanitizeFloat(Settings->UnregisterComponentsTimeLimitMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.LevelStreamingComponentsRegistrationGranularity"), LexToString(Settings->ComponentRegistrationGranularity));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.LevelStreamingAddPrimitiveGranularity"), LexToString(Settings->AddPrimitiveGranularity));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.LevelStreamingComponentsUnregistrationGranularity"), LexToString(Settings->ComponentUnregistrationGranularity));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.LevelStreamingRouteActorInitializationGranularity"), LexToString(Settings->ActorInitializationGranularity));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.ForceRouteActorInitializeNextFrame"), Settings->bForceActorInitializationToNextFrame ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("LevelStreaming.MaximumMakingVisibleLevels"), LexToString(Settings->MaximumMakingVisibleLevels));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("LevelStreaming.MaximumMakingInvisibleLevels"), LexToString(Settings->MaximumMakingInvisibleLevels));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("LevelStreaming.AllowIncrementalPreRegisterComponents"), Settings->bAllowIncrementalComponentRegistration ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("LevelStreaming.AllowIncrementalPreUnregisterComponents"), Settings->bAllowIncrementalComponentUnregistration ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.AdaptiveAddToWorld.Enabled"), Settings->bEnableAdaptiveAddToWorld ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.AdaptiveAddToWorld.AddToWorldTimeSliceMin"), FString::SanitizeFloat(Settings->AdaptiveAddToWorldTimeSliceMinMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.AdaptiveAddToWorld.AddToWorldTimeSliceMax"), FString::SanitizeFloat(Settings->AdaptiveAddToWorldTimeSliceMaxMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.AdaptiveAddToWorld.TargetMaxTimeRemaining"), FString::SanitizeFloat(Settings->AdaptiveAddToWorldTargetMaxTimeRemainingSeconds));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.BlockOnSlowStreaming"), Settings->bBlockOnSlowWorldPartitionStreaming ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.DisplayStreamingPerformanceForNonBlockingStreaming"), Settings->bDisplayStreamingPerformanceForNonBlockingStreaming ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.UpdateStreaming.EnableOptimization"), Settings->bEnableWorldPartitionUpdateOptimization ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.UpdateStreaming.EnableAsyncUpdate"), Settings->bEnableAsyncWorldPartitionUpdate ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.UpdateStreaming.ForceUpdateFrameCount"), LexToString(Settings->WorldPartitionForceUpdateFrameCount));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.MaxLoadingStreamingCells"), LexToString(Settings->MaxLoadingStreamingCells));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.UpdateStreamingStateTimeLimit"), FString::SanitizeFloat(Settings->WorldPartitionUpdateStreamingStateTimeLimitMs));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.ForceGCAfterLevelStreamedOut"), Settings->bForceGCAfterLevelStreamedOut ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.ContinuouslyIncrementalGCWhileLevelsPendingPurge"), Settings->bContinuouslyIncrementalGCWhileLevelsPendingPurge ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("s.ContinuouslyIncrementalGCWhileActorsPendingPurge"), Settings->bContinuouslyIncrementalGCWhileActorsPendingPurge ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.LevelStreamingContinuouslyIncrementalGCWhileLevelsPendingPurgeForWP"), LexToString(Settings->WorldPartitionIncrementalGCLevelsPendingPurge));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.LevelStreamingContinuouslyIncrementalGCWhileActorsPendingPurgeForWP"), LexToString(Settings->WorldPartitionIncrementalGCActorsPendingPurge));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.HLOD.WarmupEnabled"), Settings->bEnableHLODWarmup ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.HLOD.WarmupVT"), Settings->bEnableHLODVirtualTextureWarmup ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.HLOD.WarmupNanite"), Settings->bEnableHLODNaniteWarmup ? TEXT("1") : TEXT("0"));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.HLOD.WarmupNumFrames"), LexToString(Settings->HLODWarmupFrames));
			HyperPSOPrecachingProjectSettings::SetCVar(TEXT("wp.Runtime.HLOD.WarmupDebugDraw"), Settings->bDrawHLODWarmup ? TEXT("1") : TEXT("0"));
		}
	}
}

#undef LOCTEXT_NAMESPACE
