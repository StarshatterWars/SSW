// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "PixelFormat.h"
#include "Playtest/Recording/PlaytestRecordingTypes.h"
#include <atomic>

class FEvent;
class IImageWrapperModule;

void PlaytestDownscaleNearest(TArray<FColor>& Pixels, int32& Width, int32& Height, int32 MaxDimension);
void PlaytestLumaStats(const TArray<FColor>& Pixels, float& OutMeanLuma, float& OutNearBlackPct);

struct FPlaytestRawFrame
{
	TArray<uint8> Bytes;
	int32 Width = 0;
	int32 Height = 0;
	EPixelFormat Format = PF_B8G8R8A8;
	FPlaytestStamp Stamp;
	int32 Index = 0;
	bool bBurst = false;
};

class FPlaytestStillEncoder final : public FRunnable
{
public:
	FPlaytestStillEncoder(const FString& InStillsDir, int32 InMaxDimension, bool bInJpeg, double InWallStart);
	virtual ~FPlaytestStillEncoder() override;

	void Enqueue(FPlaytestRawFrame&& Frame);
	void DrainCompleted(TArray<FPlaytestStillRow>& OutRows);
	int32 DroppedCount() const { return Dropped.load(); }
	void Shutdown();

	virtual uint32 Run() override;
	virtual void Stop() override;

	static constexpr int32 MaxPending = 8;

private:
	void EncodeOne(FPlaytestRawFrame& Frame);

	FString StillsDir;
	int32 MaxDimension;
	bool bJpeg;
	double WallStart;
	IImageWrapperModule* ImageWrapper = nullptr;

	FCriticalSection Lock;
	TArray<FPlaytestRawFrame> Pending;
	TArray<FPlaytestStillRow> Completed;
	std::atomic<int32> Dropped{0};
	std::atomic<bool> bStopRequested{false};
	FEvent* WakeEvent = nullptr;
	FRunnableThread* Thread = nullptr;
};
