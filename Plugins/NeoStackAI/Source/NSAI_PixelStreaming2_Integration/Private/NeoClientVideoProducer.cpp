// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef NSAI_PS2_MULTISTREAM
#define NSAI_PS2_MULTISTREAM 0
#endif
#if NSAI_PS2_MULTISTREAM

#include "NeoClientVideoProducer.h"

#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

TSharedPtr<FNeoClientVideoProducer> FNeoClientVideoProducer::Create(
	TSharedPtr<SViewport> InViewport,
	TSharedPtr<SWindow> InWindow)
{
	check(IsInGameThread());
	TSharedPtr<FNeoClientVideoProducer> Producer =
		TSharedPtr<FNeoClientVideoProducer>(new FNeoClientVideoProducer());
	Producer->TargetViewport = InViewport;
	Producer->TargetWindow = InWindow;
	if (InViewport.IsValid() && InWindow.IsValid())
	{
		Producer->CalculateCaptureRegion(InViewport.ToSharedRef(), InWindow.ToSharedRef());
	}
	// Same delegate pair the stock PIE producer binds (VideoProducerPIEViewport.cpp):
	// the base's OnBackBufferReadyToPresent does the crop + frame push and
	// filters on our pinned TargetWindow. AddSP unbinds when we die.
	if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
	{
		Renderer->OnBackBufferReadyToPresent().AddSP(
			Producer.ToSharedRef(), &FNeoClientVideoProducer::OnBackBufferReadyToPresent);
	}
	FSlateApplication::Get().OnPreTick().AddSP(
		Producer.ToSharedRef(), &FNeoClientVideoProducer::OnPreTick);
	return Producer;
}

FString FNeoClientVideoProducer::ToString()
{
	return TEXT("FNeoClientVideoProducer");
}

bool FNeoClientVideoProducer::ShouldCaptureViewport()
{
	return TargetViewport.IsValid() && TargetWindow.IsValid();
}

void FNeoClientVideoProducer::OnPreTick(float DeltaTime)
{
	TSharedPtr<SViewport> Viewport = TargetViewport.Pin();
	TSharedPtr<SWindow> Window = TargetWindow.Pin();
	if (Viewport.IsValid() && Window.IsValid())
	{
		CalculateCaptureRegion(Viewport.ToSharedRef(), Window.ToSharedRef());
	}
}

#endif // NSAI_PS2_MULTISTREAM
