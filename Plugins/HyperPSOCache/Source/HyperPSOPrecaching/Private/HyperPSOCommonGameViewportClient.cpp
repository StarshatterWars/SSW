// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#include "HyperPSOCommonGameViewportClient.h"

#include "HyperPSOPrecaching.h"
#include "HyperPSOPrecachingSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"
#include "SHyperPSOStartupScreen.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"

namespace
{
#if WITH_EDITOR
	bool IsEditorGameLaunch()
	{
		const TCHAR* CommandLine = FCommandLine::Get();
		return IsRunningGame()
			|| FParse::Param(CommandLine, TEXT("game"))
			|| FParse::Param(CommandLine, TEXT("PIEVIACONSOLE"))
			|| FParse::Param(CommandLine, TEXT("Multiprocess"));
	}

	bool ShouldShowEditorStartupPreview()
	{
		return IsEditorGameLaunch()
			&& !IsRunningDedicatedServer()
			&& !FParse::Param(FCommandLine::Get(), TEXT("HyperPSONoEditorStartupPreview"))
			&& HyperPSOPrecaching::CVarStartupScreenEnabled.GetValueOnAnyThread() != 0;
	}
#endif
}

TSharedRef<FSceneViewport> UHyperPSOCommonGameViewportClient::CreateViewport(TSharedPtr<SViewport> InViewportWidget)
{
#if WITH_EDITOR
	if (InViewportWidget.IsValid()
		&& !FParse::Param(FCommandLine::Get(), TEXT("HyperPSODirectEditorViewport")))
	{
		InViewportWidget->SetRenderDirectlyToWindow(false);
	}
#endif

	TSharedRef<FSceneViewport> SceneViewport = Super::CreateViewport(InViewportWidget);

#if WITH_EDITOR
	QueueEditorStartupPreviewOverlay();
#endif

	return SceneViewport;
}

void UHyperPSOCommonGameViewportClient::BeginDestroy()
{
#if WITH_EDITOR
	RemoveEditorStartupPreviewOverlay();
#endif

	Super::BeginDestroy();
}

#if WITH_EDITOR
void UHyperPSOCommonGameViewportClient::QueueEditorStartupPreviewOverlay()
{
	if (!ShouldShowEditorStartupPreview()
		|| EditorStartupPreviewTickerHandle.IsValid()
		|| EditorStartupPreviewWidget.IsValid())
	{
		return;
	}

	EditorStartupPreviewTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UHyperPSOCommonGameViewportClient::TickEditorStartupPreviewOverlay),
		0.0f);
}

bool UHyperPSOCommonGameViewportClient::TickEditorStartupPreviewOverlay(float DeltaTime)
{
	if (!ShouldShowEditorStartupPreview())
	{
		RemoveEditorStartupPreviewOverlay();
		return false;
	}

	if (!bEditorStartupPreviewAdded)
	{
		TSharedPtr<SViewport> ViewportWidget = GetGameViewportWidget();
		FSceneViewport* SceneViewport = GetGameViewport();
		if (!SceneViewport || !ViewportWidget.IsValid() || !ViewportWidget->GetContent().IsValid())
		{
			return true;
		}

		if (!SceneViewport->GetRenderTargetTexture().IsValid())
		{
			return true;
		}

		EditorStartupPreviewWidget =
			SNew(SHyperPSOStartupScreen)
			.IsStartupScreen(true)
			.ControlsMoviePlayer(false);

		AddViewportWidgetContent(EditorStartupPreviewWidget.ToSharedRef(), 10000);
		bEditorStartupPreviewAdded = true;
		return true;
	}

	if (!EditorStartupPreviewWidget.IsValid() || EditorStartupPreviewWidget->IsReadyToDismiss())
	{
		RemoveEditorStartupPreviewOverlay();
		return false;
	}

	return true;
}

void UHyperPSOCommonGameViewportClient::RemoveEditorStartupPreviewOverlay()
{
	if (EditorStartupPreviewTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(EditorStartupPreviewTickerHandle);
		EditorStartupPreviewTickerHandle.Reset();
	}

	if (bEditorStartupPreviewAdded && EditorStartupPreviewWidget.IsValid())
	{
		RemoveViewportWidgetContent(EditorStartupPreviewWidget.ToSharedRef());
	}

	EditorStartupPreviewWidget.Reset();
	bEditorStartupPreviewAdded = false;
}
#endif
