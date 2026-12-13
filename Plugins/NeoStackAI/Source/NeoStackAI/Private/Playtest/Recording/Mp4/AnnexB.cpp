// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/Mp4/AnnexB.h"

namespace
{
	constexpr uint8 AnnexBH264Sps = 7;
	constexpr uint8 AnnexBH264Pps = 8;
	constexpr uint8 AnnexBH264Aud = 9;
	constexpr uint8 AnnexBH265Vps = 32;
	constexpr uint8 AnnexBH265Sps = 33;
	constexpr uint8 AnnexBH265Pps = 34;
	constexpr uint8 AnnexBH265Aud = 35;

	int64 AnnexBFindStartCode(TConstArrayView64<uint8> Stream, int64 From, int64& OutCodeLength)
	{
		const int64 Num = Stream.Num();
		for (int64 I = From; I + 2 < Num; ++I)
		{
			if (Stream[I] == 0 && Stream[I + 1] == 0)
			{
				if (Stream[I + 2] == 1)
				{
					OutCodeLength = 3;
					return I;
				}
				if (Stream[I + 2] == 0 && I + 3 < Num && Stream[I + 3] == 1)
				{
					OutCodeLength = 4;
					return I;
				}
			}
		}
		return INDEX_NONE;
	}
}

uint8 NeoAnnexB::NalType(ECodec Codec, uint8 FirstByte)
{
	return Codec == ECodec::H264 ? (FirstByte & 0x1F) : ((FirstByte >> 1) & 0x3F);
}

bool NeoAnnexB::IsParameterSet(ECodec Codec, uint8 Type)
{
	return Codec == ECodec::H264
		? (Type == AnnexBH264Sps || Type == AnnexBH264Pps)
		: (Type == AnnexBH265Vps || Type == AnnexBH265Sps || Type == AnnexBH265Pps);
}

bool NeoAnnexB::IsAccessUnitDelimiter(ECodec Codec, uint8 Type)
{
	return Codec == ECodec::H264 ? Type == AnnexBH264Aud : Type == AnnexBH265Aud;
}

void NeoAnnexB::FindNalUnits(ECodec Codec, TConstArrayView64<uint8> Stream, TArray<FNalUnit>& OutNals)
{
	OutNals.Reset();
	int64 CodeLength = 0;
	int64 Start = AnnexBFindStartCode(Stream, 0, CodeLength);
	while (Start != INDEX_NONE)
	{
		const int64 PayloadStart = Start + CodeLength;
		int64 NextCodeLength = 0;
		const int64 Next = AnnexBFindStartCode(Stream, PayloadStart, NextCodeLength);
		int64 PayloadEnd = Next == INDEX_NONE ? Stream.Num() : Next;
		while (PayloadEnd > PayloadStart && Stream[PayloadEnd - 1] == 0)
		{
			--PayloadEnd;
		}
		if (PayloadEnd > PayloadStart)
		{
			FNalUnit Nal;
			Nal.Offset = PayloadStart;
			Nal.Length = PayloadEnd - PayloadStart;
			Nal.Type = NalType(Codec, Stream[PayloadStart]);
			OutNals.Add(Nal);
		}
		Start = Next;
		CodeLength = NextCodeLength;
	}
}

void NeoAnnexB::AppendLengthPrefixed(TConstArrayView64<uint8> Stream, const TArray<FNalUnit>& Nals, ECodec Codec, TArray64<uint8>& Out)
{
	for (const FNalUnit& Nal : Nals)
	{
		if (IsParameterSet(Codec, Nal.Type) || IsAccessUnitDelimiter(Codec, Nal.Type))
		{
			continue;
		}
		const uint32 Length = static_cast<uint32>(Nal.Length);
		Out.Add(static_cast<uint8>(Length >> 24));
		Out.Add(static_cast<uint8>(Length >> 16));
		Out.Add(static_cast<uint8>(Length >> 8));
		Out.Add(static_cast<uint8>(Length));
		Out.Append(Stream.GetData() + Nal.Offset, Nal.Length);
	}
}

void NeoAnnexB::UnescapeRbsp(TConstArrayView<uint8> Nal, TArray<uint8>& OutRbsp)
{
	OutRbsp.Reset(Nal.Num());
	int32 Zeros = 0;
	for (int32 I = 0; I < Nal.Num(); ++I)
	{
		const uint8 Byte = Nal[I];
		if (Zeros >= 2 && Byte == 0x03 && (I + 1 >= Nal.Num() || Nal[I + 1] <= 0x03))
		{
			Zeros = 0;
			continue;
		}
		OutRbsp.Add(Byte);
		Zeros = Byte == 0 ? Zeros + 1 : 0;
	}
}
