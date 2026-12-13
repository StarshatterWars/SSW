// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/Mp4/FragmentedMp4Writer.h"

#include "HAL/FileManager.h"
#include "Serialization/Archive.h"

namespace
{
	class FNeoMp4BoxWriter
	{
	public:
		explicit FNeoMp4BoxWriter(TArray<uint8>& InOut) : Out(InOut) {}

		void Put8(uint8 V) { Out.Add(V); }
		void Put16(uint16 V) { Put8(static_cast<uint8>(V >> 8)); Put8(static_cast<uint8>(V)); }
		void Put24(uint32 V) { Put8(static_cast<uint8>(V >> 16)); Put8(static_cast<uint8>(V >> 8)); Put8(static_cast<uint8>(V)); }
		void Put32(uint32 V) { Put16(static_cast<uint16>(V >> 16)); Put16(static_cast<uint16>(V)); }
		void Put64(uint64 V) { Put32(static_cast<uint32>(V >> 32)); Put32(static_cast<uint32>(V)); }
		void Tag(const char* FourCC) { for (int32 I = 0; I < 4; ++I) Put8(static_cast<uint8>(FourCC[I])); }
		void Bytes(const uint8* Data, int64 Num) { Out.Append(Data, Num); }
		void Zero(int32 Num) { Out.AddZeroed(Num); }

		int32 Open(const char* FourCC)
		{
			const int32 Start = Out.Num();
			Put32(0);
			Tag(FourCC);
			return Start;
		}
		int32 OpenFull(const char* FourCC, uint8 Version, uint32 Flags)
		{
			const int32 Start = Open(FourCC);
			Put8(Version);
			Put24(Flags);
			return Start;
		}
		void Close(int32 Start)
		{
			const uint32 Size = static_cast<uint32>(Out.Num() - Start);
			Out[Start] = static_cast<uint8>(Size >> 24);
			Out[Start + 1] = static_cast<uint8>(Size >> 16);
			Out[Start + 2] = static_cast<uint8>(Size >> 8);
			Out[Start + 3] = static_cast<uint8>(Size);
		}

	private:
		TArray<uint8>& Out;
	};

	constexpr uint32 Mp4SyncSampleFlags = 0x02000000;
	constexpr uint32 Mp4NonSyncSampleFlags = 0x01010000;
	constexpr uint32 Mp4TfhdDefaultBaseIsMoof = 0x020000;
	constexpr uint32 Mp4TrunFlags = 0x000001 | 0x000100 | 0x000200 | 0x000400;

	void Mp4WriteVisualSampleEntryHeader(FNeoMp4BoxWriter& B, int32 Width, int32 Height)
	{
		B.Zero(6);
		B.Put16(1);
		B.Zero(16);
		B.Put16(static_cast<uint16>(Width));
		B.Put16(static_cast<uint16>(Height));
		B.Put32(0x00480000);
		B.Put32(0x00480000);
		B.Put32(0);
		B.Put16(1);
		B.Zero(32);
		B.Put16(0x0018);
		B.Put16(0xFFFF);
	}

	void Mp4WriteAvcC(FNeoMp4BoxWriter& B, const TArray<uint8>& Sps, const TArray<uint8>& Pps)
	{
		const int32 Box = B.Open("avcC");
		B.Put8(1);
		B.Put8(Sps.Num() > 3 ? Sps[1] : 0x42);
		B.Put8(Sps.Num() > 3 ? Sps[2] : 0x00);
		B.Put8(Sps.Num() > 3 ? Sps[3] : 0x1E);
		B.Put8(0xFF);
		B.Put8(0xE1);
		B.Put16(static_cast<uint16>(Sps.Num()));
		B.Bytes(Sps.GetData(), Sps.Num());
		B.Put8(1);
		B.Put16(static_cast<uint16>(Pps.Num()));
		B.Bytes(Pps.GetData(), Pps.Num());
		B.Close(Box);
	}

	void Mp4WriteHvcC(FNeoMp4BoxWriter& B, const TArray<uint8>& Vps, const TArray<uint8>& Sps, const TArray<uint8>& Pps)
	{
		const int32 Box = B.Open("hvcC");
		B.Put8(1);
		// profile_tier_level sits at RBSP bytes 3..14 (after the 2-byte NAL header and one byte of ids).
		TArray<uint8> Rbsp;
		NeoAnnexB::UnescapeRbsp(Sps, Rbsp);
		if (Rbsp.Num() >= 15)
		{
			B.Bytes(Rbsp.GetData() + 3, 12);
		}
		else
		{
			B.Put8(0x01);
			B.Put32(0x60000000);
			B.Zero(6);
			B.Put8(0x5D);
		}
		B.Put16(0xF000);
		B.Put8(0xFC);
		B.Put8(0xFD);
		B.Put8(0xF8);
		B.Put8(0xF8);
		B.Put16(0);
		B.Put8(0x0F);
		B.Put8(3);
		const TArray<uint8>* Sets[3] = { &Vps, &Sps, &Pps };
		const uint8 Types[3] = { 32, 33, 34 };
		for (int32 I = 0; I < 3; ++I)
		{
			B.Put8(0x80 | Types[I]);
			B.Put16(1);
			B.Put16(static_cast<uint16>(Sets[I]->Num()));
			B.Bytes(Sets[I]->GetData(), Sets[I]->Num());
		}
		B.Close(Box);
	}
}

FFragmentedMp4Writer::FFragmentedMp4Writer() = default;

FFragmentedMp4Writer::~FFragmentedMp4Writer()
{
	if (Archive.IsValid())
	{
		FString Ignored;
		Finalize(Ignored);
	}
}

bool FFragmentedMp4Writer::Begin(const FString& Path, NeoAnnexB::ECodec InCodec, int32 InWidth, int32 InHeight, int32 Framerate, FString& OutError)
{
	if (Archive.IsValid())
	{
		OutError = TEXT("Writer already open.");
		return false;
	}
	if (InWidth <= 0 || InHeight <= 0)
	{
		OutError = TEXT("Invalid video dimensions.");
		return false;
	}
	Archive.Reset(IFileManager::Get().CreateFileWriter(*Path));
	if (!Archive.IsValid())
	{
		OutError = FString::Printf(TEXT("Could not create %s"), *Path);
		return false;
	}
	Codec = InCodec;
	Width = InWidth;
	Height = InHeight;
	DefaultDuration = Timescale / static_cast<uint32>(FMath::Clamp(Framerate, 1, 240));
	bInitWritten = false;
	Vps.Reset();
	Sps.Reset();
	Pps.Reset();
	Pending.Reset();
	bHavePts = false;
	SequenceNumber = 0;
	WrittenSamples = 0;
	return true;
}

bool FFragmentedMp4Writer::CaptureParameterSets(TConstArrayView64<uint8> AnnexB, const TArray<NeoAnnexB::FNalUnit>& Nals)
{
	for (const NeoAnnexB::FNalUnit& Nal : Nals)
	{
		TArray<uint8>* Target = nullptr;
		if (Codec == NeoAnnexB::ECodec::H264)
		{
			Target = Nal.Type == 7 ? &Sps : Nal.Type == 8 ? &Pps : nullptr;
		}
		else
		{
			Target = Nal.Type == 32 ? &Vps : Nal.Type == 33 ? &Sps : Nal.Type == 34 ? &Pps : nullptr;
		}
		if (Target && Target->Num() == 0)
		{
			Target->Append(AnnexB.GetData() + Nal.Offset, static_cast<int32>(Nal.Length));
		}
	}
	const bool bNeedVps = Codec == NeoAnnexB::ECodec::H265;
	return Sps.Num() > 0 && Pps.Num() > 0 && (!bNeedVps || Vps.Num() > 0);
}

bool FFragmentedMp4Writer::WriteInitSegment(FString& OutError)
{
	TArray<uint8> Buf;
	FNeoMp4BoxWriter B(Buf);

	int32 Box = B.Open("ftyp");
	B.Tag("iso5");
	B.Put32(0x200);
	B.Tag("iso5");
	B.Tag("iso6");
	B.Tag("mp41");
	B.Close(Box);

	const int32 Moov = B.Open("moov");
	{
		Box = B.OpenFull("mvhd", 0, 0);
		B.Put32(0); B.Put32(0);
		B.Put32(Timescale);
		B.Put32(0);
		B.Put32(0x00010000);
		B.Put16(0x0100);
		B.Zero(10);
		const uint32 Matrix[9] = { 0x00010000, 0, 0, 0, 0x00010000, 0, 0, 0, 0x40000000 };
		for (uint32 M : Matrix) B.Put32(M);
		B.Zero(24);
		B.Put32(2);
		B.Close(Box);

		const int32 Trak = B.Open("trak");
		{
			Box = B.OpenFull("tkhd", 0, 3);
			B.Put32(0); B.Put32(0);
			B.Put32(1);
			B.Put32(0);
			B.Put32(0);
			B.Zero(8);
			B.Put16(0); B.Put16(0); B.Put16(0); B.Put16(0);
			for (uint32 M : Matrix) B.Put32(M);
			B.Put32(static_cast<uint32>(Width) << 16);
			B.Put32(static_cast<uint32>(Height) << 16);
			B.Close(Box);

			const int32 Mdia = B.Open("mdia");
			{
				Box = B.OpenFull("mdhd", 0, 0);
				B.Put32(0); B.Put32(0);
				B.Put32(Timescale);
				B.Put32(0);
				B.Put16(0x55C4);
				B.Put16(0);
				B.Close(Box);

				Box = B.OpenFull("hdlr", 0, 0);
				B.Put32(0);
				B.Tag("vide");
				B.Zero(12);
				const char* Name = "VideoHandler";
				B.Bytes(reinterpret_cast<const uint8*>(Name), 13);
				B.Close(Box);

				const int32 Minf = B.Open("minf");
				{
					Box = B.OpenFull("vmhd", 0, 1);
					B.Zero(8);
					B.Close(Box);

					const int32 Dinf = B.Open("dinf");
					Box = B.OpenFull("dref", 0, 0);
					B.Put32(1);
					const int32 Url = B.OpenFull("url ", 0, 1);
					B.Close(Url);
					B.Close(Box);
					B.Close(Dinf);

					const int32 Stbl = B.Open("stbl");
					{
						Box = B.OpenFull("stsd", 0, 0);
						B.Put32(1);
						const int32 Entry = B.Open(Codec == NeoAnnexB::ECodec::H264 ? "avc1" : "hvc1");
						Mp4WriteVisualSampleEntryHeader(B, Width, Height);
						if (Codec == NeoAnnexB::ECodec::H264)
						{
							Mp4WriteAvcC(B, Sps, Pps);
						}
						else
						{
							Mp4WriteHvcC(B, Vps, Sps, Pps);
						}
						B.Close(Entry);
						B.Close(Box);

						Box = B.OpenFull("stts", 0, 0); B.Put32(0); B.Close(Box);
						Box = B.OpenFull("stsc", 0, 0); B.Put32(0); B.Close(Box);
						Box = B.OpenFull("stsz", 0, 0); B.Put32(0); B.Put32(0); B.Close(Box);
						Box = B.OpenFull("stco", 0, 0); B.Put32(0); B.Close(Box);
					}
					B.Close(Stbl);
				}
				B.Close(Minf);
			}
			B.Close(Mdia);
		}
		B.Close(Trak);

		const int32 Mvex = B.Open("mvex");
		Box = B.OpenFull("trex", 0, 0);
		B.Put32(1);
		B.Put32(1);
		B.Put32(static_cast<uint32>(DefaultDuration));
		B.Put32(0);
		B.Put32(0);
		B.Close(Box);
		B.Close(Mvex);
	}
	B.Close(Moov);

	Archive->Serialize(Buf.GetData(), Buf.Num());
	if (Archive->IsError())
	{
		OutError = TEXT("Failed to write MP4 init segment.");
		return false;
	}
	bInitWritten = true;
	return true;
}

bool FFragmentedMp4Writer::AppendSample(TConstArrayView64<uint8> AnnexB, double PtsSeconds, bool bKeyframe, FString& OutError)
{
	if (!Archive.IsValid())
	{
		OutError = TEXT("Writer is not open.");
		return false;
	}
	TArray<NeoAnnexB::FNalUnit> Nals;
	NeoAnnexB::FindNalUnits(Codec, AnnexB, Nals);
	if (Nals.Num() == 0)
	{
		return true;
	}
	if (!bInitWritten)
	{
		if (!CaptureParameterSets(AnnexB, Nals))
		{
			return true;
		}
		if (!WriteInitSegment(OutError))
		{
			return false;
		}
	}

	FPendingSample Sample;
	NeoAnnexB::AppendLengthPrefixed(AnnexB, Nals, Codec, Sample.Data);
	if (Sample.Data.Num() == 0)
	{
		return true;
	}
	uint64 Pts = static_cast<uint64>(FMath::RoundToDouble(FMath::Max(0.0, PtsSeconds) * Timescale));
	if (bHavePts && Pts <= LastPts)
	{
		Pts = LastPts + 1;
	}
	LastPts = Pts;
	bHavePts = true;
	Sample.Pts = Pts;
	Sample.bKeyframe = bKeyframe;
	Pending.Add(MoveTemp(Sample));
	if (Pending.Num() > SamplesPerFragment)
	{
		return FlushFragment(false, OutError);
	}
	return true;
}

bool FFragmentedMp4Writer::FlushFragment(bool bFinal, FString& OutError)
{
	// The last pending sample's duration needs its successor, so keep one back unless finalizing.
	const int32 Count = bFinal ? Pending.Num() : Pending.Num() - 1;
	if (Count <= 0)
	{
		return true;
	}

	TArray<uint8> Buf;
	FNeoMp4BoxWriter B(Buf);
	const int32 Moof = B.Open("moof");
	int32 Box = B.OpenFull("mfhd", 0, 0);
	B.Put32(++SequenceNumber);
	B.Close(Box);
	const int32 Traf = B.Open("traf");
	Box = B.OpenFull("tfhd", 0, Mp4TfhdDefaultBaseIsMoof);
	B.Put32(1);
	B.Close(Box);
	Box = B.OpenFull("tfdt", 1, 0);
	B.Put64(Pending[0].Pts);
	B.Close(Box);
	Box = B.OpenFull("trun", 0, Mp4TrunFlags);
	B.Put32(static_cast<uint32>(Count));
	const int32 DataOffsetPos = Buf.Num();
	B.Put32(0);
	int64 MdatPayload = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		const uint64 Next = I + 1 < Pending.Num() ? Pending[I + 1].Pts : Pending[I].Pts + DefaultDuration;
		const uint64 Duration = FMath::Max<uint64>(1, Next - Pending[I].Pts);
		B.Put32(static_cast<uint32>(Duration));
		B.Put32(static_cast<uint32>(Pending[I].Data.Num()));
		B.Put32(Pending[I].bKeyframe ? Mp4SyncSampleFlags : Mp4NonSyncSampleFlags);
		MdatPayload += Pending[I].Data.Num();
	}
	B.Close(Box);
	B.Close(Traf);
	B.Close(Moof);

	const uint32 DataOffset = static_cast<uint32>(Buf.Num() + 8);
	Buf[DataOffsetPos] = static_cast<uint8>(DataOffset >> 24);
	Buf[DataOffsetPos + 1] = static_cast<uint8>(DataOffset >> 16);
	Buf[DataOffsetPos + 2] = static_cast<uint8>(DataOffset >> 8);
	Buf[DataOffsetPos + 3] = static_cast<uint8>(DataOffset);

	B.Open("mdat");
	const int64 MdatPos = Archive->Tell() + Buf.Num() - 8;
	Archive->Serialize(Buf.GetData(), Buf.Num());
	for (int32 I = 0; I < Count; ++I)
	{
		Archive->Serialize(Pending[I].Data.GetData(), Pending[I].Data.Num());
	}
	const int64 End = Archive->Tell();
	const uint32 MdatSize = static_cast<uint32>(8 + MdatPayload);
	uint8 SizeBytes[4] = {
		static_cast<uint8>(MdatSize >> 24), static_cast<uint8>(MdatSize >> 16),
		static_cast<uint8>(MdatSize >> 8), static_cast<uint8>(MdatSize) };
	Archive->Seek(MdatPos);
	Archive->Serialize(SizeBytes, 4);
	Archive->Seek(End);

	if (Archive->IsError())
	{
		OutError = TEXT("Failed to write MP4 fragment.");
		return false;
	}
	WrittenSamples += Count;
	Pending.RemoveAt(0, Count);
	return true;
}

bool FFragmentedMp4Writer::Finalize(FString& OutError)
{
	if (!Archive.IsValid())
	{
		return true;
	}
	bool bOk = true;
	if (bInitWritten)
	{
		bOk = FlushFragment(true, OutError);
	}
	else if (Pending.Num() > 0 || WrittenSamples > 0)
	{
		OutError = TEXT("No parameter sets were seen; nothing playable was written.");
		bOk = false;
	}
	Archive->Flush();
	Archive->Close();
	Archive.Reset();
	return bOk;
}
