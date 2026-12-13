// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogHyperPSOPrecaching, Log, All);

class IConsoleObject;
class SWidget;
class SHyperPSOStartupScreen;

class FHyperPSOPrecachingModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void HandleEngineLoopInitComplete();
	bool Tick(float DeltaTime);

	void RegisterConsoleCommands();
	void UnregisterConsoleCommands();

	void ApplyDefaultGameViewportClient();
	bool CanUseMoviePlayerLoadingScreen() const;
	void SetupPSOLoadingScreen(bool bIsStartupScreen);
	void PrepareMapLoadPSOLoadingScreen();
	void HandleMoviePlaybackFinished();
	void ShowTestLoadingScreen();
	void StopLoadingScreen();
	void RegisterSafeEditorStandaloneStreamingPause(bool bEngineModuleJustLoaded = false);
	void BeginSafeEditorStandaloneStreamingPause(FViewport* GameViewport);
	void EndSafeEditorStandaloneStreamingPause();
	void HandleModulesChanged(FName ModuleName, EModuleChangeReason Reason);

	void ApplyStartupBatchSettings();
	void SetBatchModeFromInt(int32 BatchModeValue);
	void LogStatus() const;
	void LogWorldPartitionStatus() const;
	void ApplyWorldPartitionSmoothProfile() const;
	void DumpWorldPartitionStreaming() const;
	void ToggleWorldPartitionDebugDraw() const;

private:
	TArray<IConsoleObject*> ConsoleObjects;
	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle ModulesChangedHandle;
	FDelegateHandle WorldInitializationHandle;
	FBeginStreamingPauseDelegate SafeBeginStreamingPauseDelegate;
	FEndStreamingPauseDelegate SafeEndStreamingPauseDelegate;
	FBeginStreamingPauseDelegate* PreviousBeginStreamingPauseDelegate = nullptr;
	FEndStreamingPauseDelegate* PreviousEndStreamingPauseDelegate = nullptr;
	TSharedPtr<SWidget> SafeStreamingPauseWidget;
	TWeakPtr<SHyperPSOStartupScreen> ActiveLoadingScreen;
	bool bOwnsLoadingScreen = false;
	double LastDebugLogTime = 0.0;
	bool bRegisteredSafeStreamingPauseDelegates = false;
	bool bSafeStreamingPauseMovieWasStarted = false;
};
