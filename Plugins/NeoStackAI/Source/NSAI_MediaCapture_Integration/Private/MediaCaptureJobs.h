// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// Rooted registry for UMediaOutput objects created from Lua and the UMediaCapture
// jobs started from them. UMediaCapture is not rooted by the engine and drives itself
// from FCoreDelegates::OnBeginFrame/OnEndFrame (MediaCapture.cpp), so a GC during a
// capture would free it with render-thread work pending. Every live capture and
// output is held through TStrongObjectPtr here; strong references are released once
// a capture reaches Stopped/Error and finished processing, and Shutdown() stops
// everything at module unload. Local template of the shared NeoLuaJobRegistry.h —
// same id/snapshot/Start/GetSnapshot/Cancel/List/Shutdown shape.

#pragma once

#ifndef WITH_NSAI_MEDIACAPTURE_INTEGRATION
#define WITH_NSAI_MEDIACAPTURE_INTEGRATION 0
#endif
#if WITH_NSAI_MEDIACAPTURE_INTEGRATION

#include "CoreMinimal.h"
#include "Math/Vector2D.h"

class UMediaOutput;
class UMediaCapture;
class UTextureRenderTarget2D;
class UMediaTexture;
struct FMediaCaptureOptions;

namespace NSAIMediaCaptureJobs
{
	enum class ESourceKind : uint8
	{
		RenderTarget,
		ActiveViewport,
		MediaTexture,
	};

	struct FStartSource
	{
		ESourceKind Kind = ESourceKind::RenderTarget;
		UTextureRenderTarget2D* RenderTarget = nullptr;
		UMediaTexture* MediaTexture = nullptr;
		float Rotation = 0.0f;
		FVector2f Scale = FVector2f(1.0f, 1.0f);
		/** Human-readable description stored on the job (asset path or "active_viewport"). */
		FString Description;
	};

	struct FJobSnapshot
	{
		int32 Id = 0;
		/** Error | Capturing | Preparing | StopRequested | Stopped (last known state once the capture is released) */
		FString State;
		bool bFinished = false;
		bool bHasFinishedProcessing = false;
		/** True while the registry still holds the UMediaCapture object. */
		bool bCaptureAlive = false;
		FIntPoint DesiredSize = FIntPoint::ZeroValue;
		FString PixelFormat;
		FString OutputName;
		FString OutputClass;
		int32 OutputId = 0;
		FString OutputDirectory;
		FString Source;
		double ElapsedSeconds = 0.0;
		int32 StateChanges = 0;
		/**
		 * True when NeoStack stopped the capture itself: the job was started with
		 * bAutostopOnCapture and the engine was still Capturing after NumberOfFramesToCapture
		 * end-of-frame ticks (UMediaCapture::ProcessCapture_GameThread only stops on an exact
		 * CaptureRequestCount == NumberOfFramesToCapture match, MediaCapture.cpp:1313).
		 */
		bool bAutostopFallback = false;
		FString Error;
	};

	/** True when the MediaIOFramework surface is compiled in. */
	bool IsSupported();

	// ── Outputs ──
	int32 RegisterOutput(UMediaOutput* Output);
	UMediaOutput* FindOutput(int32 OutputId);
	bool ReleaseOutput(int32 OutputId, FString& OutError);
	TArray<int32> ListOutputIds();

	// ── Captures ──
	/** Validates the output, creates its UMediaCapture and starts the source. Returns the job id (> 0) or 0 with OutError set. */
	int32 Start(int32 OutputId, const FStartSource& Source, const FMediaCaptureOptions& Options, FString& OutError);
	bool GetSnapshot(int32 JobId, FJobSnapshot& OutSnapshot);
	/** StopCapture(bAllowPendingFrameToBeProcess); false when the job is unknown or already finished. */
	bool Stop(int32 JobId, bool bAllowPendingFrame, FString& OutError);
	bool UpdateRenderTarget(int32 JobId, UTextureRenderTarget2D* RenderTarget, FString& OutError);
	UMediaCapture* FindCapture(int32 JobId);
	TArray<FJobSnapshot> List();
	/** Stops running captures, releases outputs and drops all retained state. Called at module shutdown. */
	void Shutdown();
}

#endif
