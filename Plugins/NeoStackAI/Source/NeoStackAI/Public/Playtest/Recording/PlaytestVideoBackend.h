// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PixelFormat.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FRHITexture;

struct FPlaytestVideoConfig
{
	int32 Width = 0;
	int32 Height = 0;
	int32 Framerate = 30;
	int32 Bitrate = 0;
	FString Codec = TEXT("h264");
	EPixelFormat Format = PF_B8G8R8A8;
};

struct FPlaytestVideoPacket
{
	TArray64<uint8> AnnexB;
	double VideoTime = 0.0;
	double GameTime = 0.0;
	uint64 Index = 0;
	bool bKeyframe = false;
};

// Open/SubmitFrame/Close run on the render thread; DrainPackets on the game thread.
class IPlaytestVideoBackend
{
public:
	virtual ~IPlaytestVideoBackend() = default;
	virtual FString Name() const = 0;
	virtual FString Codec() const = 0;
	virtual bool Open(const FPlaytestVideoConfig& Config, FString& OutError) = 0;
	virtual bool SubmitFrame(FRHITexture* Texture, double VideoTime, bool bForceKeyframe) = 0;
	virtual void DrainPackets(TArray<FPlaytestVideoPacket>& OutPackets) = 0;
	virtual void Close() = 0;
};

using FPlaytestVideoBackendFactory = TFunction<TUniquePtr<IPlaytestVideoBackend>()>;

class IPlaytestVideoSink
{
public:
	virtual ~IPlaytestVideoSink() = default;
	virtual bool Begin(const FPlaytestVideoConfig& Config, const FString& OutputDir, FString& OutError) = 0;
	virtual void Append(const FPlaytestVideoPacket& Packet) = 0;
	virtual bool Finalize(FString& OutVideoPath, FString& OutIndexPath, int32& OutFrameCount, FString& OutError) = 0;
};

using FPlaytestVideoSinkFactory = TFunction<TUniquePtr<IPlaytestVideoSink>()>;

namespace NeoPlaytestVideo
{
	NEOSTACKAI_API void RegisterBackend(const FString& Name, FPlaytestVideoBackendFactory Factory, int32 Priority);
	NEOSTACKAI_API void UnregisterBackend(const FString& Name);
}
