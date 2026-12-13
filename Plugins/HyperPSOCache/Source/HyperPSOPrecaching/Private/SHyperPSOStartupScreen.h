// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"
#include "HyperPSOStartupCompletion.h"
#include "Styling/SlateBrush.h"
#include "Styling/SlateTypes.h"
#include "Widgets/SCompoundWidget.h"

class SHyperPSOStartupScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SHyperPSOStartupScreen)
		{
		}
		SLATE_ARGUMENT(bool, IsStartupScreen)
		SLATE_ARGUMENT(bool, ControlsMoviePlayer)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	bool IsReadyToDismiss() const;

private:
	void UpdateProgress();
	void StopMoviePlayerIfReady();

	FText GetTitleText() const;
	FText GetStatusText() const;
	TOptional<float> GetProgressPercent() const;

private:
	double StartTime = 0.0;
	int32 LastRemaining = 0;
	int32 PreviousRemaining = 0;
	int32 TotalEstimate = 0;
	int32 CompletedEstimate = 0;
	FSlateBrush ProgressBackgroundBrush;
	FSlateBrush ProgressFillBrush;
	FSlateBrush ProgressMarqueeBrush;
	FProgressBarStyle ProgressBarStyle;
	FText StartupTitleText;
	FText MapLoadTitleText;
	FText CheckingCacheText;
	FText PreparingCacheText;
	FText StartingGameText;
	FHyperPSOStartupCompletion Completion;
	bool bHasSeenWork = false;
	bool bHasLoggedTimeout = false;
	bool bHasRequestedMovieStop = false;
	bool bIsStartupScreen = true;
	bool bControlsMoviePlayer = true;
};
