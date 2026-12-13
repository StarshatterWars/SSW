// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace NeoAnnexB
{
	struct FNalUnit
	{
		int64 Offset = 0;
		int64 Length = 0;
		uint8 Type = 0;
	};

	enum class ECodec : uint8
	{
		H264,
		H265,
	};

	uint8 NalType(ECodec Codec, uint8 FirstByte);
	bool IsParameterSet(ECodec Codec, uint8 Type);
	bool IsAccessUnitDelimiter(ECodec Codec, uint8 Type);

	// Splits an Annex-B byte stream on 3- and 4-byte start codes; trailing zero bytes are trimmed.
	void FindNalUnits(ECodec Codec, TConstArrayView64<uint8> Stream, TArray<FNalUnit>& OutNals);

	// Removes emulation-prevention bytes (00 00 03) so header fields can be read at fixed offsets.
	void UnescapeRbsp(TConstArrayView<uint8> Nal, TArray<uint8>& OutRbsp);

	// Appends 4-byte big-endian length-prefixed NALs, skipping parameter sets and delimiters.
	void AppendLengthPrefixed(TConstArrayView64<uint8> Stream, const TArray<FNalUnit>& Nals, ECodec Codec, TArray64<uint8>& Out);
}
