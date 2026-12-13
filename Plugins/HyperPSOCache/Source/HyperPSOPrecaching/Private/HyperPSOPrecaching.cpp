// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOPrecaching.h"

#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HyperPSOPrecachingProjectSettings.h"
#include "HyperPSOCommonGameViewportClient.h"
#include "HyperPSOPrecachingSettings.h"
#include "HyperPSOWorldPartitionSupport.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"
#include "MoviePlayer.h"
#include "SHyperPSOStartupScreen.h"
#include "ShaderPipelineCache.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Layout/SBorder.h"

DEFINE_LOG_CATEGORY(LogHyperPSOPrecaching);

namespace
{
	bool IsRealEditorSession()
	{
#if WITH_EDITOR
		return GIsEditor && !IsRunningGame();
#else
		return false;
#endif
	}

	bool IsEditorStandaloneGameLaunch()
	{
#if WITH_EDITOR
		const TCHAR* CommandLine = FCommandLine::Get();
		return IsRunningGame()
			|| FParse::Param(CommandLine, TEXT("game"))
			|| FParse::Param(CommandLine, TEXT("PIEVIACONSOLE"))
			|| FParse::Param(CommandLine, TEXT("Multiprocess"));
#else
		return false;
#endif
	}
}

void FHyperPSOPrecachingModule::StartupModule()
{
#if WITH_EDITOR
	// Runs before commandlets/cooking too. Packaged games never write project ini files.
	GetMutableDefault<UHyperPSOPrecachingProjectSettings>()->EnsureRecommendedProjectSetup();
#endif
	HyperPSOPrecaching::ApplyProjectSettingsToConsoleVariables();
	RegisterConsoleCommands();

	// UGameInstance::InitializeStandalone creates its initial world after engine
	// class references are loaded and before UGameEngine creates its viewport.
	WorldInitializationHandle = FWorldDelegates::OnPreWorldInitialization.AddLambda(
		[this](UWorld* World, const UWorld::InitializationValues)
		{
			if (World && World->IsGameWorld())
			{
				ApplyDefaultGameViewportClient();
				RegisterSafeEditorStandaloneStreamingPause();
			}
		});

	if (!ModulesChangedHandle.IsValid())
	{
		ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddRaw(this, &FHyperPSOPrecachingModule::HandleModulesChanged);
	}

	if (CanUseMoviePlayerLoadingScreen())
	{
		GetMoviePlayer()->OnPrepareLoadingScreen().AddRaw(this, &FHyperPSOPrecachingModule::PrepareMapLoadPSOLoadingScreen);
		GetMoviePlayer()->OnMoviePlaybackFinished().AddRaw(this, &FHyperPSOPrecachingModule::HandleMoviePlaybackFinished);
		SetupPSOLoadingScreen(true);
	}

	FCoreDelegates::OnFEngineLoopInitComplete.AddRaw(this, &FHyperPSOPrecachingModule::HandleEngineLoopInitComplete);

}

void FHyperPSOPrecachingModule::ShutdownModule()
{
	FCoreDelegates::OnFEngineLoopInitComplete.RemoveAll(this);
	if (WorldInitializationHandle.IsValid())
	{
		FWorldDelegates::OnPreWorldInitialization.Remove(WorldInitializationHandle);
		WorldInitializationHandle.Reset();
	}

	if (ModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
		ModulesChangedHandle.Reset();
	}

	if (bRegisteredSafeStreamingPauseDelegates && GEngine)
	{
		if (GEngine->BeginStreamingPauseDelegate == &SafeBeginStreamingPauseDelegate)
		{
			GEngine->RegisterBeginStreamingPauseRenderingDelegate(PreviousBeginStreamingPauseDelegate);
		}
		if (GEngine->EndStreamingPauseDelegate == &SafeEndStreamingPauseDelegate)
		{
			GEngine->RegisterEndStreamingPauseRenderingDelegate(PreviousEndStreamingPauseDelegate);
		}
		bRegisteredSafeStreamingPauseDelegates = false;
	}

	if (IsMoviePlayerEnabled() && GetMoviePlayer())
	{
		GetMoviePlayer()->OnPrepareLoadingScreen().RemoveAll(this);
		GetMoviePlayer()->OnMoviePlaybackFinished().RemoveAll(this);
	}

	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	UnregisterConsoleCommands();
}

void FHyperPSOPrecachingModule::HandleEngineLoopInitComplete()
{
	// Prepare the editor's default class before its first PIE viewport is created.
	ApplyDefaultGameViewportClient();
	RegisterSafeEditorStandaloneStreamingPause();

	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::Tick), 0.0f);
	}
}

bool FHyperPSOPrecachingModule::Tick(float DeltaTime)
{
	HyperPSOPrecaching::RecordWorldPartitionFrameTiming(DeltaTime);

	const uint32 RemainingPrecompiles = FShaderPipelineCache::NumPrecompilesRemaining();

	if (HyperPSOPrecaching::CVarDebugScreen.GetValueOnGameThread() != 0 && GEngine)
	{
		const FString Message = FString::Printf(
			TEXT("Hyper PSO: Remaining=%u  Precompiling=%s  Paused=%s"),
			RemainingPrecompiles,
			HyperPSOPrecaching::BoolToText(FShaderPipelineCache::IsPrecompiling()),
			HyperPSOPrecaching::BoolToText(FShaderPipelineCache::IsBatchingPaused()));

		GEngine->AddOnScreenDebugMessage(51923001, 0.35f, FColor::Cyan, Message, false);
	}

	if (HyperPSOPrecaching::CVarWorldPartitionDebugScreen.GetValueOnGameThread() != 0 && GEngine)
	{
		const FHyperPSOWorldPartitionStatus WPStatus = HyperPSOPrecaching::GetWorldPartitionStatus();
		const FString Message = FString::Printf(
			TEXT("Hyper WP: Frame=%.1fms  LastSpike=%.1fms  Spikes=%d  MaxCells=%d  BlockSlow=%s  PSO=%d"),
			WPStatus.LastFrameTimeMs,
			WPStatus.LastSpikeFrameTimeMs,
			WPStatus.SpikeCount,
			WPStatus.MaxLoadingStreamingCells,
			HyperPSOPrecaching::BoolToText(WPStatus.bBlockOnSlowStreaming),
			WPStatus.RemainingPrecompiles);

		GEngine->AddOnScreenDebugMessage(51923002, 0.05f, FColor::Orange, Message, false);
	}

	const float DebugLogInterval = HyperPSOPrecaching::CVarDebugLogInterval.GetValueOnGameThread();
	if (DebugLogInterval > 0.0f)
	{
		const double CurrentTime = FPlatformTime::Seconds();
		if (CurrentTime - LastDebugLogTime >= DebugLogInterval)
		{
			LastDebugLogTime = CurrentTime;
			LogStatus();
		}
	}

	return true;
}

void FHyperPSOPrecachingModule::RegisterConsoleCommands()
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.Status"),
		TEXT("Logs current PSO precaching and shader pipeline cache status."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::LogStatus),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.BatchBackground"),
		TEXT("Sets shader pipeline cache precompile batching to Background mode."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::SetBatchModeFromInt, 0),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.BatchFast"),
		TEXT("Sets shader pipeline cache precompile batching to Fast mode."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::SetBatchModeFromInt, 1),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.BatchPrecompile"),
		TEXT("Sets shader pipeline cache precompile batching to Precompile mode."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::SetBatchModeFromInt, 2),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.Pause"),
		TEXT("Pauses shader pipeline cache precompile batching."),
		FConsoleCommandDelegate::CreateStatic(&FShaderPipelineCache::PauseBatching),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.Resume"),
		TEXT("Resumes shader pipeline cache precompile batching."),
		FConsoleCommandDelegate::CreateStatic(&FShaderPipelineCache::ResumeBatching),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.TestLoadingScreen"),
		TEXT("Shows the Hyper PSO loading screen in a game executable. Editor standalone uses an automatic viewport preview."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::ShowTestLoadingScreen),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.StopLoadingScreen"),
		TEXT("Force-stops the Hyper PSO MoviePlayer loading screen."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::StopLoadingScreen),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.WP.Status"),
		TEXT("Logs World Partition streaming cvars, spike counter, and PSO context."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::LogWorldPartitionStatus),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.WP.ApplySmoothProfile"),
		TEXT("Applies the Hyper smooth World Partition streaming profile from Project Settings at runtime."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::ApplyWorldPartitionSmoothProfile),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.WP.Dump"),
		TEXT("Runs World Partition streaming source and partition dump commands."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::DumpWorldPartitionStreaming),
		ECVF_Default));

	ConsoleObjects.Add(ConsoleManager.RegisterConsoleCommand(
		TEXT("HyperPSO.WP.ToggleDebugDraw"),
		TEXT("Toggles useful World Partition runtime debug draw overlays."),
		FConsoleCommandDelegate::CreateRaw(this, &FHyperPSOPrecachingModule::ToggleWorldPartitionDebugDraw),
		ECVF_Default));
}

void FHyperPSOPrecachingModule::UnregisterConsoleCommands()
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();

	for (IConsoleObject* ConsoleObject : ConsoleObjects)
	{
		if (ConsoleObject)
		{
			ConsoleManager.UnregisterConsoleObject(ConsoleObject, false);
		}
	}

	ConsoleObjects.Reset();
}

bool FHyperPSOPrecachingModule::CanUseMoviePlayerLoadingScreen() const
{
#if WITH_EDITOR
	if (IsRealEditorSession() || IsEditorStandaloneGameLaunch())
	{
		return false;
	}
#endif

	return !IsRunningDedicatedServer() && IsMoviePlayerEnabled() && GetMoviePlayer();
}

void FHyperPSOPrecachingModule::ApplyDefaultGameViewportClient()
{
	if (!GEngine
		|| GEngine->GameViewport
		|| IsRunningDedicatedServer()
		|| IsRunningCommandlet())
	{
		return;
	}

	UClass* ConfiguredViewportClientClass = GEngine->GameViewportClientClass;
	if (!ConfiguredViewportClientClass
		|| (ConfiguredViewportClientClass != UGameViewportClient::StaticClass()
		&& ConfiguredViewportClientClass != UCommonGameViewportClient::StaticClass()
		&& ConfiguredViewportClientClass != UHyperPSOCommonGameViewportClient::StaticClass()))
	{
		// Preserve project-specific viewport clients. PSO preparation still runs; only the
		// optional editor startup preview is skipped for this launch.
		return;
	}

	// GameViewportClientClass is transient. Never modify GameViewportClientClassName:
	// it is globalconfig and can be persisted by an unrelated GEngine->SaveConfig(),
	// leaving a broken class reference after the plugin is removed.
#if WITH_EDITOR
	if (IsEditorStandaloneGameLaunch()
		&& HyperPSOPrecaching::CVarStartupScreenEnabled.GetValueOnGameThread() != 0
		&& !FParse::Param(FCommandLine::Get(), TEXT("HyperPSONoViewportClientOverride")))
	{
		GEngine->GameViewportClientClass = UHyperPSOCommonGameViewportClient::StaticClass();
		return;
	}
#endif
	if (ConfiguredViewportClientClass == UGameViewportClient::StaticClass())
	{
		// CommonUI is a dependency; its input subsystem requires this engine
		// base class even when the PSO screen is disabled. Never persist it.
		GEngine->GameViewportClientClass = UCommonGameViewportClient::StaticClass();
	}
}

void FHyperPSOPrecachingModule::SetupPSOLoadingScreen(bool bIsStartupScreen)
{
	HyperPSOPrecaching::ApplyProjectSettingsToConsoleVariables();

	if (HyperPSOPrecaching::CVarStartupScreenEnabled.GetValueOnGameThread() == 0)
	{
		return;
	}

	if (IsRealEditorSession() && HyperPSOPrecaching::CVarStartupScreenAllowInEditor.GetValueOnGameThread() == 0)
	{
		return;
	}

	if (!CanUseMoviePlayerLoadingScreen())
	{
		return;
	}

	// Existing intro movies and loading systems keep ownership of MoviePlayer.
	if (GetMoviePlayer()->LoadingScreenIsPrepared() || GetMoviePlayer()->IsMovieCurrentlyPlaying())
	{
		return;
	}
	ApplyStartupBatchSettings();

	FLoadingScreenAttributes LoadingScreen;
	// With a negative engine minimum UE marks IsLoadingFinished before its wait
	// loop. Our widget enforces its own minimum, idle grace and hard PSO timeout.
	LoadingScreen.MinimumLoadingScreenDisplayTime = -1.0f;
	LoadingScreen.bAutoCompleteWhenLoadingCompletes = false;
	LoadingScreen.bMoviesAreSkippable = false;
	LoadingScreen.bWaitForManualStop = true;
	LoadingScreen.bAllowInEarlyStartup = false;
	LoadingScreen.bAllowEngineTick = false;
	LoadingScreen.PlaybackType = MT_Normal;
	TSharedRef<SHyperPSOStartupScreen> Screen =
		SNew(SHyperPSOStartupScreen)
		.IsStartupScreen(bIsStartupScreen)
		.ControlsMoviePlayer(true);
	ActiveLoadingScreen = Screen;
	bOwnsLoadingScreen = true;
	LoadingScreen.WidgetLoadingScreen = Screen;

	GetMoviePlayer()->SetupLoadingScreen(LoadingScreen);
}

void FHyperPSOPrecachingModule::PrepareMapLoadPSOLoadingScreen()
{
	if (HyperPSOPrecaching::CVarStartupScreenUseForMapLoads.GetValueOnGameThread() != 0)
	{
		SetupPSOLoadingScreen(false);
	}
}

void FHyperPSOPrecachingModule::HandleMoviePlaybackFinished()
{
	if (bOwnsLoadingScreen
		&& HyperPSOPrecaching::CVarStartupBatchMode.GetValueOnGameThread() >= 0)
	{
		SetBatchModeFromInt(0);
	}
	ActiveLoadingScreen.Reset();
	bOwnsLoadingScreen = false;
}

void FHyperPSOPrecachingModule::ShowTestLoadingScreen()
{
	if (!CanUseMoviePlayerLoadingScreen())
	{
		UE_LOG(LogHyperPSOPrecaching, Warning, TEXT("Cannot show PSO loading screen because MoviePlayer startup screens are disabled in editor executables and unavailable on dedicated servers."));
		return;
	}

	SetupPSOLoadingScreen(false);

	if (ActiveLoadingScreen.IsValid() && GetMoviePlayer()->PlayMovie())
	{
		GetMoviePlayer()->WaitForMovieToFinish(false);
	}
}

void FHyperPSOPrecachingModule::StopLoadingScreen()
{
	if (CanUseMoviePlayerLoadingScreen() && ActiveLoadingScreen.IsValid())
	{
		GetMoviePlayer()->StopMovie();
	}
}

void FHyperPSOPrecachingModule::RegisterSafeEditorStandaloneStreamingPause(bool bEngineModuleJustLoaded)
{
	if (!GEngine || !IsEditorStandaloneGameLaunch() || IsRunningDedicatedServer() || IsRunningCommandlet())
	{
		return;
	}
	if (bRegisteredSafeStreamingPauseDelegates && !bEngineModuleJustLoaded)
	{
		// A game may install its own handlers after us. Do not take them back.
		return;
	}

	if (!SafeBeginStreamingPauseDelegate.IsBound())
	{
		SafeBeginStreamingPauseDelegate.BindRaw(this, &FHyperPSOPrecachingModule::BeginSafeEditorStandaloneStreamingPause);
	}

	if (!SafeEndStreamingPauseDelegate.IsBound())
	{
		SafeEndStreamingPauseDelegate.BindRaw(this, &FHyperPSOPrecachingModule::EndSafeEditorStandaloneStreamingPause);
	}

	if (GEngine->BeginStreamingPauseDelegate != &SafeBeginStreamingPauseDelegate)
	{
		PreviousBeginStreamingPauseDelegate = GEngine->BeginStreamingPauseDelegate;
		GEngine->RegisterBeginStreamingPauseRenderingDelegate(&SafeBeginStreamingPauseDelegate);
	}
	if (GEngine->EndStreamingPauseDelegate != &SafeEndStreamingPauseDelegate)
	{
		PreviousEndStreamingPauseDelegate = GEngine->EndStreamingPauseDelegate;
		GEngine->RegisterEndStreamingPauseRenderingDelegate(&SafeEndStreamingPauseDelegate);
	}

	if (!bRegisteredSafeStreamingPauseDelegates)
	{
		bRegisteredSafeStreamingPauseDelegates = true;
	}
}

void FHyperPSOPrecachingModule::BeginSafeEditorStandaloneStreamingPause(FViewport* GameViewport)
{
#if WITH_EDITOR
	if (IsEditorStandaloneGameLaunch())
	{
		return;
	}
#endif

	if (!IsMoviePlayerEnabled() || !GetMoviePlayer() || !GetMoviePlayer()->IsInitialized() || GetMoviePlayer()->IsMovieCurrentlyPlaying())
	{
		return;
	}

	SafeStreamingPauseWidget =
		SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(0.005f, 0.006f, 0.008f, 1.0f))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SThrobber)
		];

	FLoadingScreenAttributes LoadingScreen;
	LoadingScreen.bAutoCompleteWhenLoadingCompletes = true;
	LoadingScreen.WidgetLoadingScreen = SafeStreamingPauseWidget;

	GetMoviePlayer()->SetupLoadingScreen(LoadingScreen);
	bSafeStreamingPauseMovieWasStarted = GetMoviePlayer()->PlayMovie();
}

void FHyperPSOPrecachingModule::EndSafeEditorStandaloneStreamingPause()
{
	if (bSafeStreamingPauseMovieWasStarted && IsMoviePlayerEnabled() && GetMoviePlayer())
	{
		GetMoviePlayer()->WaitForMovieToFinish();
	}

	SafeStreamingPauseWidget.Reset();
	bSafeStreamingPauseMovieWasStarted = false;
}

void FHyperPSOPrecachingModule::HandleModulesChanged(FName ModuleName, EModuleChangeReason Reason)
{
	if (Reason == EModuleChangeReason::ModuleLoaded && ModuleName == TEXT("StreamingPauseRendering"))
	{
		RegisterSafeEditorStandaloneStreamingPause(true);
	}
	else if (Reason == EModuleChangeReason::ModuleUnloaded && ModuleName == TEXT("StreamingPauseRendering"))
	{
		PreviousBeginStreamingPauseDelegate = nullptr;
		PreviousEndStreamingPauseDelegate = nullptr;
	}
}

void FHyperPSOPrecachingModule::ApplyStartupBatchSettings()
{
	const int32 StartupBatchMode = HyperPSOPrecaching::CVarStartupBatchMode.GetValueOnGameThread();

	if (StartupBatchMode >= 0)
	{
		SetBatchModeFromInt(StartupBatchMode);
	}

	if (HyperPSOPrecaching::CVarStartupResume.GetValueOnGameThread() != 0 && FShaderPipelineCache::IsBatchingPaused())
	{
		FShaderPipelineCache::ResumeBatching();
	}

}

void FHyperPSOPrecachingModule::SetBatchModeFromInt(int32 BatchModeValue)
{
	switch (BatchModeValue)
	{
	case 0:
		FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Background);
		break;
	case 1:
		FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Fast);
		break;
	case 2:
	default:
		FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Precompile);
		break;
	}
}

void FHyperPSOPrecachingModule::LogStatus() const
{
	const uint32 RemainingPrecompiles = FShaderPipelineCache::NumPrecompilesRemaining();

	UE_LOG(
		LogHyperPSOPrecaching,
		Display,
		TEXT("PSO status: Remaining=%u, Complete=%s, Precompiling=%s, BatchingPaused=%s, r.ShaderPipelineCache.Enabled=%s, r.PSOPrecaching=%s, Viewport=%s"),
		RemainingPrecompiles,
		HyperPSOPrecaching::BoolToText(RemainingPrecompiles == 0),
		HyperPSOPrecaching::BoolToText(FShaderPipelineCache::IsPrecompiling()),
		HyperPSOPrecaching::BoolToText(FShaderPipelineCache::IsBatchingPaused()),
		HyperPSOPrecaching::BoolToText(HyperPSOPrecaching::GetBoolCVar(TEXT("r.ShaderPipelineCache.Enabled"))),
		HyperPSOPrecaching::BoolToText(HyperPSOPrecaching::GetBoolCVar(TEXT("r.PSOPrecaching"))),
		GEngine && GEngine->GameViewport ? *GEngine->GameViewport->GetClass()->GetPathName() : TEXT("None"));
}

void FHyperPSOPrecachingModule::LogWorldPartitionStatus() const
{
	HyperPSOPrecaching::LogWorldPartitionStatus();
}

void FHyperPSOPrecachingModule::ApplyWorldPartitionSmoothProfile() const
{
	if (UHyperPSOPrecachingProjectSettings* Settings = GetMutableDefault<UHyperPSOPrecachingProjectSettings>())
	{
		Settings->bApplySmoothWorldPartitionStreamingProfile = true;
	}

	HyperPSOPrecaching::ApplyWorldPartitionSmoothProfileRuntime();
}

void FHyperPSOPrecachingModule::DumpWorldPartitionStreaming() const
{
	HyperPSOPrecaching::DumpWorldPartitionStreaming(nullptr);
}

void FHyperPSOPrecachingModule::ToggleWorldPartitionDebugDraw() const
{
	HyperPSOPrecaching::ToggleWorldPartitionDebugDraw(nullptr);
}

IMPLEMENT_MODULE(FHyperPSOPrecachingModule, HyperPSOPrecaching)
