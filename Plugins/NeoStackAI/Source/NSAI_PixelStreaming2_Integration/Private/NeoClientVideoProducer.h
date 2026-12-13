// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#ifndef NSAI_PS2_MULTISTREAM
#define NSAI_PS2_MULTISTREAM 0
#endif
#if NSAI_PS2_MULTISTREAM

#include "CoreMinimal.h"
#include "VideoProducerViewportBase.h" // PixelStreaming2/Internal via PrivateIncludePaths
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

/**
 * Video producer pinned to ONE PIE client's viewport + window. The engine's
 * FVideoProducerViewportBase already crops the target window's back buffer to
 * the viewport rect and filters frames by TargetWindow — this subclass only
 * pins the targets (the stock FVideoProducerPIEViewport re-resolves "the"
 * game viewport globally every tick, which cannot address N client windows).
 */
class FNeoClientVideoProducer : public UE::PixelStreaming2::FVideoProducerViewportBase
{
public:
	static TSharedPtr<FNeoClientVideoProducer> Create(
		TSharedPtr<SViewport> InViewport,
		TSharedPtr<SWindow> InWindow);

	virtual ~FNeoClientVideoProducer() = default;

	virtual FString ToString() override;

protected:
	// Targets are pinned for the producer's whole life; capture whenever the
	// bound window presents. Delegates bound with AddSP die with us.
	virtual bool ShouldCaptureViewport() override;

private:
	FNeoClientVideoProducer() = default;

	/** Re-measure the viewport rect within its window (layout can change). */
	void OnPreTick(float DeltaTime);
};

#endif // NSAI_PS2_MULTISTREAM
