// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Playtest/Recording/Mp4/AnnexB.h"
#include "Templates/UniquePtr.h"

class FArchive;

// Fragmented MP4 (ISO BMFF) writer for one H.264/H.265 video track fed with Annex-B access units.
class FFragmentedMp4Writer
{
public:
	FFragmentedMp4Writer();
	~FFragmentedMp4Writer();

	bool Begin(const FString& Path, NeoAnnexB::ECodec Codec, int32 Width, int32 Height, int32 Framerate, FString& OutError);
	bool AppendSample(TConstArrayView64<uint8> AnnexB, double PtsSeconds, bool bKeyframe, FString& OutError);
	bool Finalize(FString& OutError);

	int32 SampleCount() const { return WrittenSamples + Pending.Num(); }
	bool IsOpen() const { return Archive.IsValid(); }

	static constexpr uint32 Timescale = 90000;
	static constexpr int32 SamplesPerFragment = 30;

private:
	struct FPendingSample
	{
		TArray64<uint8> Data;
		uint64 Pts = 0;
		bool bKeyframe = false;
	};

	bool CaptureParameterSets(TConstArrayView64<uint8> AnnexB, const TArray<NeoAnnexB::FNalUnit>& Nals);
	bool WriteInitSegment(FString& OutError);
	bool FlushFragment(bool bFinal, FString& OutError);

	TUniquePtr<FArchive> Archive;
	NeoAnnexB::ECodec Codec = NeoAnnexB::ECodec::H264;
	int32 Width = 0;
	int32 Height = 0;
	uint64 DefaultDuration = 3000;
	bool bInitWritten = false;
	TArray<uint8> Vps;
	TArray<uint8> Sps;
	TArray<uint8> Pps;
	TArray<FPendingSample> Pending;
	uint64 LastPts = 0;
	bool bHavePts = false;
	uint32 SequenceNumber = 0;
	int32 WrittenSamples = 0;
};
