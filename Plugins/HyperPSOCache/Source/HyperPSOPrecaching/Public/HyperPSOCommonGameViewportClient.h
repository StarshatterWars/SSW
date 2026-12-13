// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CommonGameViewportClient.h"
#include "Containers/Ticker.h"
#include "HyperPSOCommonGameViewportClient.generated.h"

class SHyperPSOStartupScreen;

UCLASS(Within = Engine, transient, config = Engine)
class HYPERPSOPRECACHING_API UHyperPSOCommonGameViewportClient : public UCommonGameViewportClient
{
	GENERATED_BODY()

public:
	virtual TSharedRef<FSceneViewport> CreateViewport(TSharedPtr<SViewport> InViewportWidget) override;
	virtual void BeginDestroy() override;

private:
#if WITH_EDITOR
	void QueueEditorStartupPreviewOverlay();
	bool TickEditorStartupPreviewOverlay(float DeltaTime);
	void RemoveEditorStartupPreviewOverlay();

private:
	TSharedPtr<SHyperPSOStartupScreen> EditorStartupPreviewWidget;
	FTSTicker::FDelegateHandle EditorStartupPreviewTickerHandle;
	bool bEditorStartupPreviewAdded = false;
#endif
};
