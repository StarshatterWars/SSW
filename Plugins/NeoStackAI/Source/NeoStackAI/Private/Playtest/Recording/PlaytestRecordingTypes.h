// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

enum class EPlaytestRecordCapture : uint8
{
	PlayerView,
	Scene,
};

enum class EPlaytestRecordState : uint8
{
	Armed,
	Recording,
	Stopped,
};

struct FPlaytestRecordConfig
{
	TOptional<int32> PIEInstance;
	double StillInterval = 0.25;
	int32 MaxDimension = 1024;
	bool bJpeg = true;
	EPlaytestRecordCapture Capture = EPlaytestRecordCapture::PlayerView;
	bool bVideo = true;
	int32 Framerate = 30;
	FString Codec = TEXT("h264");
	int32 Bitrate = 0;
	double MaxDuration = 120.0;
	int32 MaxStills = 600;
	bool bArm = false;
	FString Label;
};

struct FPlaytestStamp
{
	double GameTime = 0.0;
	uint64 Frame = 0;
	double Wall = 0.0;
};

struct FPlaytestStillRow
{
	int32 Index = 0;
	FString File;
	double GameTime = 0.0;
	uint64 Frame = 0;
	double WallDelta = 0.0;
	int32 Width = 0;
	int32 Height = 0;
	float MeanLuma = 0.0f;
	float NearBlackPct = 0.0f;
	bool bBurst = false;
};

struct FPlaytestMark
{
	FString Name;
	FString Note;
	double GameTime = 0.0;
	uint64 Frame = 0;
	double WallDelta = 0.0;
	int32 NearestStill = INDEX_NONE;
};

struct FPlaytestVideoInfo
{
	FString Backend = TEXT("none");
	FString Codec;
	FString Path;
	FString IndexPath;
	FString FallbackReason;
	int32 FrameCount = 0;
	int32 Framerate = 0;
	int32 Width = 0;
	int32 Height = 0;
	bool bActive = false;
};

struct FPlaytestRecordStats
{
	double MeanLumaSum = 0.0;
	int32 NearBlackFrames = 0;
	int32 DroppedReadbacks = 0;
	int32 DroppedStills = 0;
	int32 DroppedVideoFrames = 0;
};

struct FPlaytestRecordingSummary
{
	FString Id;
	FString Label;
	int32 PIEInstance = 0;
	EPlaytestRecordState State = EPlaytestRecordState::Armed;
	FString StoppedReason;
	FString Map;
	FString NetMode;
	FString CaptureMode;
	FPlaytestStamp Started;
	FPlaytestStamp Stopped;
	double DurationGame = 0.0;
	double DurationWall = 0.0;
	FString OutputDir;
	FString StillsDir;
	FString ManifestPath;
	FString StillFormat;
	double StillInterval = 0.0;
	int32 MaxDimension = 0;
	TArray<FPlaytestStillRow> Stills;
	TArray<FPlaytestMark> Marks;
	FPlaytestVideoInfo Video;
	FPlaytestRecordStats Stats;
};

inline const TCHAR* PlaytestRecordStateName(EPlaytestRecordState State)
{
	switch (State)
	{
	case EPlaytestRecordState::Armed:     return TEXT("armed");
	case EPlaytestRecordState::Recording: return TEXT("recording");
	default:                              return TEXT("stopped");
	}
}

inline const TCHAR* PlaytestRecordCaptureName(EPlaytestRecordCapture Capture)
{
	return Capture == EPlaytestRecordCapture::Scene ? TEXT("scene") : TEXT("player_view");
}
