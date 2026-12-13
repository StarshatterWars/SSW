// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Playtest/Recording/Mp4/FragmentedMp4Writer.h"
#include "Playtest/Recording/PlaytestVideoBackend.h"

class FPlaytestMp4Sink final : public IPlaytestVideoSink
{
public:
	virtual bool Begin(const FPlaytestVideoConfig& Config, const FString& OutputDir, FString& OutError) override;
	virtual void Append(const FPlaytestVideoPacket& Packet) override;
	virtual bool Finalize(FString& OutVideoPath, FString& OutIndexPath, int32& OutFrameCount, FString& OutError) override;

private:
	struct FIndexEntry
	{
		int32 Sample = 0;
		double GameTime = 0.0;
		double VideoTime = 0.0;
		bool bKeyframe = false;
	};

	FFragmentedMp4Writer Writer;
	FString VideoPath;
	FString IndexPath;
	FString LastError;
	TArray<FIndexEntry> Index;
	double FirstVideoTime = 0.0;
	bool bHaveFirst = false;
};
