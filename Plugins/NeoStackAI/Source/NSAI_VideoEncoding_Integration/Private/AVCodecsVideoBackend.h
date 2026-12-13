// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Playtest/Recording/PlaytestVideoBackend.h"
#include "UObject/StrongObjectPtr.h"

class USimpleVideoEncoder;

class FAVCodecsVideoBackend final : public IPlaytestVideoBackend
{
public:
	FAVCodecsVideoBackend();
	virtual ~FAVCodecsVideoBackend() override;

	virtual FString Name() const override { return BackendName; }
	virtual FString Codec() const override { return CodecName; }
	virtual bool Open(const FPlaytestVideoConfig& Config, FString& OutError) override;
	virtual bool SubmitFrame(FRHITexture* Texture, double VideoTime, bool bForceKeyframe) override;
	virtual void DrainPackets(TArray<FPlaytestVideoPacket>& OutPackets) override;
	virtual void Close() override;

	static FString DetectBackendName();

private:
	void PullPackets_RenderThread();

	TStrongObjectPtr<USimpleVideoEncoder> Encoder;
	FString BackendName;
	FString CodecName = TEXT("h264");
	FCriticalSection PacketLock;
	TArray<FPlaytestVideoPacket> Packets;
	uint64 NextIndex = 0;
	int32 FramesSent = 0;
	int32 PresentsWithoutBytes = 0;
	bool bProducedBytes = false;
};
