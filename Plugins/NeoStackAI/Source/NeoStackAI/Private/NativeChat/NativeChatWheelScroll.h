// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

namespace NeoStackNativeChat
{
// Layout stamp is supplied once by the owner. Presentation changes are versioned
// centrally, including same-count appends; width/fonts are read at input time.
struct FNativeWheelLayoutStamp
{
	uint64 PresentationRevision = 0;
	float WrapWidth = 0.0f;
	int32 ReadingTextSize = 0, CodeTextSize = 0;
	uint64 DisplayedRevision = 0;
	bool operator==(const FNativeWheelLayoutStamp& Other) const
	{
		return PresentationRevision == Other.PresentationRevision && WrapWidth == Other.WrapWidth
			&& ReadingTextSize == Other.ReadingTextSize && CodeTextSize == Other.CodeTextSize
			&& DisplayedRevision == Other.DisplayedRevision;
	}
};
DECLARE_DELEGATE_RetVal(FNativeWheelLayoutStamp, FNativeWheelLayoutStampGetter);

constexpr int32 NativeWheelTailRowLimit = 64;
// Reads only an already-generated contiguous source suffix. Missing/invalid
// heights or the finite row quota leave the upper bound unknown, never guessed.
TOptional<double> FindNativeWheelTailOffset(int32 ItemCount, double ViewportHeight,
	TFunctionRef<TOptional<double>(int32)> ExistingHeight);

struct FNativeWheelScrollResult
{
	double Offset = 0.0;
	int32 MeasuredRows = 0;
};

// Converts a distance in Slate units to a logical item offset. Height lookup may
// materialize an actual Slate row. Visits move strictly in one direction and
// never exceed ItemCount; this is not a constant per-event work guarantee.
FNativeWheelScrollResult MapNativeWheelDistance(double DesiredOffset, int32 ItemCount,
	double Distance, TFunctionRef<double(int32)> MeasureHeight);
}
