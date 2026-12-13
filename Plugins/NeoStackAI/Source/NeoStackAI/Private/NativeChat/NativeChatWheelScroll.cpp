// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatWheelScroll.h"

namespace NeoStackNativeChat
{

TOptional<double> FindNativeWheelTailOffset(int32 ItemCount, double ViewportHeight,
	TFunctionRef<TOptional<double>(int32)> ExistingHeight)
{
	if (ItemCount <= 0 || !FMath::IsFinite(ViewportHeight) || ViewportHeight <= 0.0) return {};
	double Remaining = ViewportHeight;
	for (int32 Visit = 0, Index = ItemCount - 1; Visit < NativeWheelTailRowLimit && Index >= 0; ++Visit, --Index)
	{
		const auto Height = ExistingHeight(Index);
		if (!Height.IsSet() || !FMath::IsFinite(Height.GetValue()) || Height.GetValue() <= 0.0) return {};
		if (Remaining <= Height.GetValue()) return double(Index) + 1.0 - Remaining / Height.GetValue();
		Remaining -= Height.GetValue();
		if (Index == 0) return 0.0; // The complete list fits in its viewport.
	}
	return {};
}
FNativeWheelScrollResult MapNativeWheelDistance(double DesiredOffset, int32 ItemCount,
	double Distance, TFunctionRef<double(int32)> MeasureHeight)
{
	FNativeWheelScrollResult Result;
	Result.Offset = FMath::IsFinite(DesiredOffset) ? FMath::Clamp(DesiredOffset, 0.0, double(FMath::Max(0, ItemCount))) : 0.0;
	if (ItemCount <= 0 || !FMath::IsFinite(Distance) || Distance == 0.0) return Result;
	const bool bForward = Distance > 0.0;
	double Remaining = FMath::Abs(Distance);
	int32 Index = FMath::FloorToInt(Result.Offset);
	// At an exact upward boundary, the preceding row supplies all the pixels.
	// Do not snap a nearly-integer offset: tiny real fractions still have height.
	if (!bForward && Result.Offset == double(Index)) --Index;
	double Fraction = Result.Offset - double(Index);
	while (Remaining > 0.0 && Index >= 0 && Index < ItemCount)
	{
		++Result.MeasuredRows;
		const double Height = MeasureHeight(Index);
		const double Available = FMath::IsFinite(Height) && Height > 0.0
			? Height * (bForward ? 1.0 - Fraction : Fraction) : 0.0;
		if (Remaining < Available)
		{
			Result.Offset = double(Index) + Fraction + (bForward ? Remaining / Height : -Remaining / Height);
			break;
		}
		Remaining -= Available;
		Result.Offset = double(Index) + (bForward ? 1.0 : 0.0);
		Index += bForward ? 1 : -1;
		Fraction = bForward ? 0.0 : 1.0;
	}
	return Result;
}
}
