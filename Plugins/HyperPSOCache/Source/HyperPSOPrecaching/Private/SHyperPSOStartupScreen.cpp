// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "SHyperPSOStartupScreen.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/Font.h"
#include "HyperPSOPrecaching.h"
#include "HyperPSOPrecachingProjectSettings.h"
#include "HyperPSOPrecachingSettings.h"
#include "MoviePlayer.h"
#include "ShaderPipelineCache.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void SHyperPSOStartupScreen::Construct(const FArguments& InArgs)
{
	const UHyperPSOPrecachingProjectSettings* Settings = GetDefault<UHyperPSOPrecachingProjectSettings>();
	UObject* FontObject = Settings ? Settings->LoadingScreenFont.LoadSynchronous() : nullptr;
	const FName TypefaceName = Settings ? Settings->TypefaceFontName : FName(TEXT("Regular"));
	const float InterfaceScale = Settings ? FMath::Clamp(Settings->InterfaceScale, 0.5f, 2.0f) : 1.0f;
	const float ContentWidth = (Settings ? Settings->ContentWidth : 460.0f) * InterfaceScale;
	const float ProgressBarHeight = (Settings ? Settings->ProgressBarHeight : 8.0f) * InterfaceScale;
	const float ProgressBarCornerRadius = (Settings ? Settings->ProgressBarCornerRadius : 4.0f) * InterfaceScale;
	const int32 TitleFontSize = FMath::Max(8, FMath::RoundToInt((Settings ? Settings->TitleFontSize : 32) * InterfaceScale));
	const int32 StatusFontSize = FMath::Max(8, FMath::RoundToInt((Settings ? Settings->StatusFontSize : 18) * InterfaceScale));
	const FSlateFontInfo TitleFont = FontObject
		? FSlateFontInfo(FontObject, TitleFontSize, TypefaceName)
		: FCoreStyle::GetDefaultFontStyle("Bold", TitleFontSize);
	const FSlateFontInfo StatusFont = FontObject
		? FSlateFontInfo(FontObject, StatusFontSize, TypefaceName)
		: FCoreStyle::GetDefaultFontStyle("Regular", StatusFontSize);
	const FLinearColor BackgroundColor = Settings ? Settings->BackgroundColor : FLinearColor(0.005f, 0.006f, 0.008f, 1.0f);
	const FLinearColor ProgressColor = Settings ? Settings->ProgressColor : FLinearColor(0.12f, 0.58f, 1.0f, 1.0f);
	const FLinearColor TrackColor = Settings ? Settings->ProgressTrackColor : FLinearColor(1.0f, 1.0f, 1.0f, 0.08f);
	const FLinearColor TitleTextColor = Settings ? Settings->TitleTextColor : FLinearColor::White;
	const FLinearColor StatusTextColor = Settings ? Settings->StatusTextColor : FLinearColor(0.78f, 0.82f, 0.88f, 1.0f);
	const EVisibility TitleVisibility = Settings && !Settings->bShowTitleText ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
	const EVisibility StatusVisibility = Settings && !Settings->bShowStatusText ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
	const EVisibility ProgressVisibility = Settings && !Settings->bShowProgressBar ? EVisibility::Collapsed : EVisibility::HitTestInvisible;

	EVerticalAlignment ContentAlignment = VAlign_Center;
	if (Settings)
	{
		switch (Settings->ScreenPosition)
		{
		case EHyperPSOStartupScreenPosition::Top:
			ContentAlignment = VAlign_Top;
			break;
		case EHyperPSOStartupScreenPosition::Bottom:
			ContentAlignment = VAlign_Bottom;
			break;
		case EHyperPSOStartupScreenPosition::Center:
		default:
			break;
		}
	}

	StartupTitleText = Settings && !Settings->StartupTitleText.IsEmpty()
		? Settings->StartupTitleText
		: NSLOCTEXT("HyperPSOPrecaching", "StartupTitle", "Preparing shaders");
	MapLoadTitleText = Settings && !Settings->MapLoadTitleText.IsEmpty()
		? Settings->MapLoadTitleText
		: NSLOCTEXT("HyperPSOPrecaching", "MapLoadTitle", "Preparing level shaders");
	CheckingCacheText = Settings && !Settings->CheckingCacheText.IsEmpty()
		? Settings->CheckingCacheText
		: NSLOCTEXT("HyperPSOPrecaching", "CheckingShaderCache", "Checking shader cache");
	PreparingCacheText = Settings && !Settings->PreparingCacheText.IsEmpty()
		? Settings->PreparingCacheText
		: NSLOCTEXT("HyperPSOPrecaching", "OptimizingShaderCache", "Optimizing shader cache");
	StartingGameText = Settings && !Settings->StartingGameText.IsEmpty()
		? Settings->StartingGameText
		: NSLOCTEXT("HyperPSOPrecaching", "StartingGame", "Starting game");

	FLinearColor MarqueeColor = ProgressColor;
	MarqueeColor.A = FMath::Min(ProgressColor.A, 0.35f);
	ProgressBackgroundBrush = FSlateRoundedBoxBrush(TrackColor, ProgressBarCornerRadius, FVector2f(ContentWidth, ProgressBarHeight));
	ProgressFillBrush = FSlateRoundedBoxBrush(ProgressColor, ProgressBarCornerRadius, FVector2f(ContentWidth, ProgressBarHeight));
	ProgressMarqueeBrush = FSlateRoundedBoxBrush(MarqueeColor, ProgressBarCornerRadius, FVector2f(96.0f * InterfaceScale, ProgressBarHeight));
	ProgressBarStyle = FProgressBarStyle()
		.SetBackgroundImage(ProgressBackgroundBrush)
		.SetFillImage(ProgressFillBrush)
		.SetMarqueeImage(ProgressMarqueeBrush)
		.SetEnableFillAnimation(false);

	bIsStartupScreen = InArgs._IsStartupScreen;
	bControlsMoviePlayer = InArgs._ControlsMoviePlayer;
	StartTime = FPlatformTime::Seconds();
	LastRemaining = static_cast<int32>(FShaderPipelineCache::NumPrecompilesRemaining());
	PreviousRemaining = LastRemaining;
	TotalEstimate = LastRemaining;
	bHasSeenWork = LastRemaining > 0;

	ChildSlot
	[
		SNew(SBorder)
		.Visibility(bControlsMoviePlayer ? EVisibility::Visible : EVisibility::HitTestInvisible)
		.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
		.BorderBackgroundColor(BackgroundColor)
		.Padding(FMargin(64.0f * InterfaceScale, 56.0f * InterfaceScale))
		.HAlign(HAlign_Center)
		.VAlign(ContentAlignment)
		[
			SNew(SBox)
			.WidthOverride(ContentWidth)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Visibility(TitleVisibility)
					.Text(this, &SHyperPSOStartupScreen::GetTitleText)
					.Font(TitleFont)
					.ColorAndOpacity(FSlateColor(TitleTextColor))
					.Justification(ETextJustify::Center)
					.AutoWrapText(true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				.Padding(0.0f, TitleVisibility == EVisibility::Collapsed ? 0.f : 18.0f * InterfaceScale, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Visibility(StatusVisibility)
					.Text(this, &SHyperPSOStartupScreen::GetStatusText)
					.Font(StatusFont)
					.ColorAndOpacity(FSlateColor(StatusTextColor))
					.Justification(ETextJustify::Center)
					.AutoWrapText(true)
				]

				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, TitleVisibility == EVisibility::Collapsed && StatusVisibility == EVisibility::Collapsed
					? 0.f : 14.0f * InterfaceScale, 0.0f, 0.0f)
				[
					SNew(SBox)
					.Visibility(ProgressVisibility)
					.HeightOverride(ProgressBarHeight)
					[
						SNew(SProgressBar)
						.Style(&ProgressBarStyle)
						.Percent(this, &SHyperPSOStartupScreen::GetProgressPercent)
					]
				]
			]
		]
	];
}

void SHyperPSOStartupScreen::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	UpdateProgress();
	StopMoviePlayerIfReady();
}

void SHyperPSOStartupScreen::UpdateProgress()
{
	const int32 CurrentRemaining = static_cast<int32>(FShaderPipelineCache::NumPrecompilesRemaining());

	if (CurrentRemaining > PreviousRemaining)
	{
		TotalEstimate += CurrentRemaining - PreviousRemaining;
	}
	else if (CurrentRemaining < PreviousRemaining)
	{
		CompletedEstimate += PreviousRemaining - CurrentRemaining;
	}

	LastRemaining = CurrentRemaining;
	PreviousRemaining = CurrentRemaining;
	TotalEstimate = FMath::Max(TotalEstimate, CompletedEstimate + CurrentRemaining);
	CompletedEstimate = FMath::Clamp(CompletedEstimate, 0, TotalEstimate);
	bHasSeenWork = bHasSeenWork || CurrentRemaining > 0 || TotalEstimate > 0;
}

void SHyperPSOStartupScreen::StopMoviePlayerIfReady()
{
	// During asset loading Slate paints on its own thread. Completion is only
	// evaluated when UE has handed the screen back to its game-thread wait loop.
	if (!IsInGameThread())
	{
		return;
	}

	IGameMoviePlayer* MoviePlayer = bControlsMoviePlayer ? GetMoviePlayer() : nullptr;
	if (bControlsMoviePlayer && !MoviePlayer)
	{
		return;
	}

	const bool bReady = Completion.Update(FPlatformTime::Seconds(), StartTime, LastRemaining,
		!bControlsMoviePlayer || MoviePlayer->IsLoadingFinished(),
		HyperPSOPrecaching::CVarStartupScreenMinDisplayTime.GetValueOnGameThread(),
		HyperPSOPrecaching::CVarStartupScreenGraceTime.GetValueOnGameThread(),
		HyperPSOPrecaching::CVarStartupScreenMaxWaitTime.GetValueOnGameThread());
	if (bReady && Completion.bTimedOut && !bHasLoggedTimeout)
	{
		bHasLoggedTimeout = true;
		UE_LOG(LogHyperPSOPrecaching, Warning, TEXT("Releasing PSO loading screen after timeout. Remaining=%d, TotalEstimate=%d"), LastRemaining, TotalEstimate);
	}
	if (bReady && MoviePlayer && !bHasRequestedMovieStop)
	{
		bHasRequestedMovieStop = true;
		MoviePlayer->StopMovie();
	}
}

bool SHyperPSOStartupScreen::IsReadyToDismiss() const
{
	return Completion.bReady;
}

FText SHyperPSOStartupScreen::GetTitleText() const
{
	return bIsStartupScreen ? StartupTitleText : MapLoadTitleText;
}

FText SHyperPSOStartupScreen::GetStatusText() const
{
	if (!bHasSeenWork && LastRemaining == 0)
	{
		return CheckingCacheText;
	}

	if (LastRemaining == 0)
	{
		return StartingGameText;
	}

	return PreparingCacheText;
}

TOptional<float> SHyperPSOStartupScreen::GetProgressPercent() const
{
	const int32 DisplayTotal = FMath::Max(TotalEstimate, CompletedEstimate + LastRemaining);
	if (DisplayTotal <= 0)
	{
		return 0.0f;
	}

	const float Progress = static_cast<float>(DisplayTotal - LastRemaining) / static_cast<float>(DisplayTotal);
	return FMath::Clamp(Progress, 0.0f, 1.0f);
}
