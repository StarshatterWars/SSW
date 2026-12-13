// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Math/IntRect.h"
#include "PixelFormat.h"
#include "Playtest/Recording/PlaytestRecordingTypes.h"
#include "Playtest/Recording/PlaytestVideoBackend.h"
#include "RHIResources.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include <atomic>

class FPlaytestStillEncoder;
class FRHICommandListImmediate;
class FRHIGPUTextureReadback;
class FRHITexture;
class FSceneViewport;
class ISlateViewport;
class SViewport;
class SWindow;
struct FWorldContext;

class FPlaytestRecorder final : public TSharedFromThis<FPlaytestRecorder, ESPMode::ThreadSafe>
{
public:
	FPlaytestRecorder(const FString& Id, const FPlaytestRecordConfig& Config, const FString& OutputDir);
	~FPlaytestRecorder();

	const FString& Id() const { return Summary.Id; }
	const FPlaytestRecordConfig& Config() const { return Cfg; }
	EPlaytestRecordState State() const { return Summary.State; }
	bool IsLive() const { return Summary.State != EPlaytestRecordState::Stopped; }
	const FPlaytestRecordingSummary& GetSummary() const { return Summary; }

	void BeginArmed();
	void BeginRecording();
	void Tick();
	bool Mark(const FString& Name, const FString& Note, FPlaytestMark& OutMark);
	bool Burst(double Seconds, double Interval, double& OutUntilGameTime);
	void Stop(const FString& Reason);
	void SetVideo(TUniquePtr<IPlaytestVideoBackend>&& Backend, TUniquePtr<IPlaytestVideoSink>&& Sink);

	void OnBackBuffer_RenderThread(FRHICommandListImmediate& RHICmdList, const SWindow* Window, FRHITexture* BackBuffer);

private:
	struct FPublished
	{
		const SWindow* Window = nullptr;
		FSceneViewport* SceneViewport = nullptr;
		TWeakPtr<ISlateViewport> WeakSlateViewport;
		FIntRect Crop;
		bool bCropProven = false;
		bool bScene = false;
		FPlaytestStamp Stamp;
		double Interval = 0.25;
		double BurstUntilGameTime = 0.0;
		double BurstInterval = 0.05;
		bool bForceKeyframe = false;
		bool bStop = true;
	};

	struct FReadbackSlot
	{
		TUniquePtr<FRHIGPUTextureReadback> Readback;
		bool bInFlight = false;
		FPlaytestStamp Stamp;
		bool bBurst = false;
		int32 Index = 0;
		FIntPoint Size = FIntPoint::ZeroValue;
		EPixelFormat Format = PF_B8G8R8A8;
	};

	struct FRenderState
	{
		struct FVideoSlot
		{
			FTextureRHIRef Tex;
			double GameTime = 0.0;
			double Wall = 0.0;
			bool bKey = false;
			bool bPending = false;
		};

		FTextureRHIRef Stage;
		FIntPoint StageSize = FIntPoint::ZeroValue;
		EPixelFormat StageFormat = PF_Unknown;
		FVideoSlot VideoSlots[2];
		int32 VideoWrite = 0;
		FReadbackSlot Slots[2];
		double LastStillGameTime = -1.0e9;
		double LastVideoWall = 0.0;
		double VideoT0Wall = -1.0;
		bool bSceneLatched = false;
		int32 NextIndex = 0;
		uint64 VideoFrames = 0;
		bool bVideoOpen = false;
		bool bVideoFailed = false;
	};

	bool TryBind(FWorldContext& Context, UWorld* World);
	void PublishFrame(UWorld* World);
	void DeliverReadbacks_RenderThread(FRenderState& R);
	void FailVideo_RenderThread(FRenderState& R, const FString& Reason);
	void SubmitVideoSlot_RenderThread(FRenderState& R, FRenderState::FVideoSlot& Slot);
	void ReleaseRender_RenderThread(FRenderState& R);
	void DrainEncoder();
	void DrainVideo();
	void FinalizeStop();
	void FlushManifest();

	FPlaytestRecordConfig Cfg;
	FPlaytestRecordingSummary Summary;
	double T0 = 0.0;
	double ArmWall = 0.0;
	double BindStartWall = 0.0;
	bool bBound = false;
	TWeakObjectPtr<UWorld> BoundWorld;
	TWeakPtr<SViewport> WeakViewportWidget;
	TWeakPtr<SWindow> WeakWindow;
	int32 LastManifestStillCount = 0;
	double BurstUntilGameTime = 0.0;
	double BurstInterval = 0.05;
	bool bPendingKeyframe = false;

	TUniquePtr<FPlaytestStillEncoder> Encoder;
	TUniquePtr<IPlaytestVideoBackend> Video;
	TUniquePtr<IPlaytestVideoSink> VideoSink;
	bool bVideoSinkOpen = false;

	FCriticalSection PublishLock;
	FPublished Published;
	FRenderState Render;
	std::atomic<int32> DroppedReadbacks{0};
	std::atomic<int32> DroppedVideoFrames{0};
	std::atomic<bool> bVideoOpenFailed{false};
	std::atomic<bool> bCropFallback{false};
	FString VideoOpenError;
	FCriticalSection VideoErrorLock;
	TMap<uint64, double> VideoStamps;
	FCriticalSection VideoStampLock;
	double LastPacketGameTime = 0.0;
};
