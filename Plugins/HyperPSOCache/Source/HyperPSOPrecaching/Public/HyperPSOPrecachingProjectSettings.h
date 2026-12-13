// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "HyperPSOPrecachingTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "HyperPSOPrecachingProjectSettings.generated.h"

class UFont;

UENUM(BlueprintType)
enum class EHyperPSOPrecacheProxyCreationStrategy : uint8
{
	AlwaysCreate = 0 UMETA(DisplayName = "Always Create"),
	DelayUntilPSOPrecached = 1 UMETA(DisplayName = "Delay Until PSO Precached"),
	UseFallbackMaterialUntilPSOPrecached = 2 UMETA(DisplayName = "Use Fallback Material Until PSO Precached")
};

UENUM(BlueprintType)
enum class EHyperPSOPrecacheValidationMode : uint8
{
	Disabled = 0 UMETA(DisplayName = "Disabled"),
	Lightweight = 1 UMETA(DisplayName = "Lightweight Counters"),
	Full = 2 UMETA(DisplayName = "Full Tracking And Logs")
};

UENUM(BlueprintType)
enum class EHyperPSOStartupScreenPosition : uint8
{
	Top UMETA(DisplayName = "Top"),
	Center UMETA(DisplayName = "Center"),
	Bottom UMETA(DisplayName = "Bottom")
};

UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "Hyper PSO Precaching"))
class HYPERPSOPRECACHING_API UHyperPSOPrecachingProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UHyperPSOPrecachingProjectSettings();

	virtual FName GetContainerName() const override;
	virtual FName GetCategoryName() const override;
	virtual FName GetSectionName() const override;

#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	// Defaults are installed automatically. This optional action restores them
	// after a developer has intentionally customized the project configuration.
	UFUNCTION(CallInEditor, Category = "Setup", meta = (DisplayName = "Restore Recommended Setup", ToolTip = "Setup runs automatically when the plugin loads in the editor. Use this only to restore recommended PSO and shader-library settings after changing them."))
	void ApplyRecommendedProjectSetup();
	void EnsureRecommendedProjectSetup();
#endif

	UFUNCTION()
	TArray<FString> GetTypefaceFontNameOptions() const;

public:
	UPROPERTY(Config, EditAnywhere, Category = "Setup", meta = (DisplayName = "Show Startup Screen", ToolTip = "Shows the preparing-shaders screen while the game starts."))
	bool bEnableLoadingScreen = true;

	UPROPERTY(Config, EditAnywhere, Category = "Setup", meta = (DisplayName = "Also Show During Map Loads", ToolTip = "Uses the same screen for later map loads that use Unreal's MoviePlayer loading flow."))
	bool bUseLoadingScreenForMapLoads = true;

	UPROPERTY(Config, EditAnywhere, Category = "Text", meta = (DisplayName = "Startup Title"))
	FText StartupTitleText;

	UPROPERTY(Config, EditAnywhere, Category = "Text", meta = (DisplayName = "Map Loading Title"))
	FText MapLoadTitleText;

	UPROPERTY(Config, EditAnywhere, Category = "Text", meta = (DisplayName = "Checking Text"))
	FText CheckingCacheText;

	UPROPERTY(Config, EditAnywhere, Category = "Text", meta = (DisplayName = "Preparing Text"))
	FText PreparingCacheText;

	UPROPERTY(Config, EditAnywhere, Category = "Text", meta = (DisplayName = "Ready Text"))
	FText StartingGameText;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Show Title Text"))
	bool bShowTitleText = true;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Show Status Text"))
	bool bShowStatusText = true;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Show Progress Bar"))
	bool bShowProgressBar = true;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Font", AllowedClasses = "/Script/Engine.Font", ToolTip = "Optional. Leave empty to use Unreal's built-in font."))
	TSoftObjectPtr<UFont> LoadingScreenFont;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Interface Scale", ClampMin = "0.5", ClampMax = "2.0", UIMin = "0.5", UIMax = "2.0"))
	float InterfaceScale = 1.0f;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Screen Position"))
	EHyperPSOStartupScreenPosition ScreenPosition = EHyperPSOStartupScreenPosition::Center;

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Background Color"))
	FLinearColor BackgroundColor = FLinearColor(0.005f, 0.006f, 0.008f, 1.0f);

	UPROPERTY(Config, EditAnywhere, Category = "Style", meta = (DisplayName = "Accent Color"))
	FLinearColor ProgressColor = FLinearColor(0.12f, 0.58f, 1.0f, 1.0f);

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Typeface", GetOptions = "GetTypefaceFontNameOptions", ToolTip = "Typeface from the selected font. Regular is used when this name is not available."))
	FName TypefaceFontName = TEXT("Regular");

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Content Width", ClampMin = "240.0", ClampMax = "960.0", UIMin = "240.0", UIMax = "960.0"))
	float ContentWidth = 460.0f;

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Title Size", ClampMin = "8", ClampMax = "96", UIMin = "8", UIMax = "96"))
	int32 TitleFontSize = 32;

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Status Size", ClampMin = "8", ClampMax = "72", UIMin = "8", UIMax = "72"))
	int32 StatusFontSize = 18;

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Progress Bar Height", ClampMin = "2.0", ClampMax = "32.0", UIMin = "2.0", UIMax = "32.0"))
	float ProgressBarHeight = 8.0f;

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Progress Bar Roundness", ClampMin = "0.0", ClampMax = "16.0", UIMin = "0.0", UIMax = "16.0"))
	float ProgressBarCornerRadius = 4.0f;

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Progress Track Color"))
	FLinearColor ProgressTrackColor = FLinearColor(1.0f, 1.0f, 1.0f, 0.08f);

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Title Color"))
	FLinearColor TitleTextColor = FLinearColor::White;

	UPROPERTY(Config, EditAnywhere, AdvancedDisplay, Category = "Style", meta = (DisplayName = "Status Color"))
	FLinearColor StatusTextColor = FLinearColor(0.78f, 0.82f, 0.88f, 1.0f);

	// Internal defaults. These remain configurable through .ini/CVars for advanced teams,
	// but are intentionally hidden from the beginner-facing Project Settings page.
	UPROPERTY(Config)
	bool bAllowLoadingScreenInEditor = false;

	UPROPERTY(Config)
	bool bResumeBatchingOnStartup = true;

	UPROPERTY(Config)
	bool bApplyStartupBatchMode = true;

	UPROPERTY(Config)
	EHyperPSOPrecachingBatchMode StartupBatchMode = EHyperPSOPrecachingBatchMode::Precompile;

	UPROPERTY(Config)
	float MinimumDisplayTime = 0.75f;

	UPROPERTY(Config)
	float NoWorkGraceTime = 1.0f;

	UPROPERTY(Config)
	float SafetyTimeout = 180.0f;

	UPROPERTY(Config)
	bool bEnableWorldPartitionSpikeDetector = false;

	UPROPERTY(Config)
	float WorldPartitionSpikeThresholdMs = 40.0f;

	UPROPERTY(Config)
	bool bShowWorldPartitionDebugOverlay = false;

	UPROPERTY(Config)
	EHyperPSOPrecacheValidationMode PSOPrecacheValidationMode = EHyperPSOPrecacheValidationMode::Disabled;

	UPROPERTY(Config)
	bool bApplySmoothWorldPartitionStreamingProfile = true;

	UPROPERTY(Config)
	bool bUseBackgroundLevelStreaming = true;

	UPROPERTY(Config)
	bool bAsyncLoadingUseFullTimeLimit = false;

	UPROPERTY(Config)
	float AsyncLoadingTimeLimitMs = 2.0f;

	UPROPERTY(Config)
	float PriorityAsyncLoadingExtraTimeMs = 1.0f;

	UPROPERTY(Config)
	float LevelStreamingActorsUpdateTimeLimitMs = 2.0f;

	UPROPERTY(Config)
	float PriorityLevelStreamingActorsUpdateExtraTimeMs = 1.0f;

	UPROPERTY(Config)
	float UnregisterComponentsTimeLimitMs = 1.0f;

	UPROPERTY(Config)
	int32 ComponentRegistrationGranularity = 5;

	UPROPERTY(Config)
	int32 AddPrimitiveGranularity = 40;

	UPROPERTY(Config)
	int32 ComponentUnregistrationGranularity = 5;

	UPROPERTY(Config)
	int32 ActorInitializationGranularity = 5;

	UPROPERTY(Config)
	bool bForceActorInitializationToNextFrame = true;

	UPROPERTY(Config)
	int32 MaximumMakingVisibleLevels = 1;

	UPROPERTY(Config)
	int32 MaximumMakingInvisibleLevels = 1;

	UPROPERTY(Config)
	bool bAllowIncrementalComponentRegistration = true;

	UPROPERTY(Config)
	bool bAllowIncrementalComponentUnregistration = true;

	UPROPERTY(Config)
	bool bEnableAdaptiveAddToWorld = true;

	UPROPERTY(Config)
	float AdaptiveAddToWorldTimeSliceMinMs = 0.75f;

	UPROPERTY(Config)
	float AdaptiveAddToWorldTimeSliceMaxMs = 2.5f;

	UPROPERTY(Config)
	float AdaptiveAddToWorldTargetMaxTimeRemainingSeconds = 6.0f;

	UPROPERTY(Config)
	bool bBlockOnSlowWorldPartitionStreaming = false;

	UPROPERTY(Config)
	bool bDisplayStreamingPerformanceForNonBlockingStreaming = false;

	UPROPERTY(Config)
	bool bEnableWorldPartitionUpdateOptimization = true;

	UPROPERTY(Config)
	bool bEnableAsyncWorldPartitionUpdate = true;

	UPROPERTY(Config)
	int32 WorldPartitionForceUpdateFrameCount = 0;

	UPROPERTY(Config)
	int32 MaxLoadingStreamingCells = 2;

	UPROPERTY(Config)
	float WorldPartitionUpdateStreamingStateTimeLimitMs = 1.5f;

	UPROPERTY(Config)
	bool bForceGCAfterLevelStreamedOut = false;

	UPROPERTY(Config)
	bool bContinuouslyIncrementalGCWhileLevelsPendingPurge = true;

	UPROPERTY(Config)
	bool bContinuouslyIncrementalGCWhileActorsPendingPurge = false;

	UPROPERTY(Config)
	int32 WorldPartitionIncrementalGCLevelsPendingPurge = 64;

	UPROPERTY(Config)
	int32 WorldPartitionIncrementalGCActorsPendingPurge = 0;

	UPROPERTY(Config)
	bool bEnableHLODWarmup = true;

	UPROPERTY(Config)
	bool bEnableHLODVirtualTextureWarmup = true;

	UPROPERTY(Config)
	bool bEnableHLODNaniteWarmup = true;

	UPROPERTY(Config)
	int32 HLODWarmupFrames = 8;

	UPROPERTY(Config)
	bool bDrawHLODWarmup = false;
};
