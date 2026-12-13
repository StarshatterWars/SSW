// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
namespace NeoStackNativeChat
{
// Fixed status colours rather than theme colours: "fine / getting close / nearly
// out" has to read the same in every editor theme and from across the room.
FLinearColor NativeMeterColor(double UsedPercent, double Caution, double Critical);
// Account rate limits turn yellow at 60% and red at 85%.
inline FLinearColor NativeRateLimitColor(double UsedPercent) { return NativeMeterColor(UsedPercent, 60, 85); }
// A context window turns yellow at 50% and red at 80%.
inline FLinearColor NativeContextColor(double UsedPercent) { return NativeMeterColor(UsedPercent, 50, 80); }
// No reported value yet.
FLinearColor NativeMeterIdleColor();
// A rounded track with a proportional fill. Width 0 fills the offered width.
TSharedRef<SWidget> BuildNativeMeterBar(float Height, float Width = 0);
// A circular track with a clockwise arc from twelve o'clock.
TSharedRef<SWidget> BuildNativeMeterRing(float Size);
// An unset fraction paints the empty track only; a missing value never becomes 0%.
void SetNativeMeter(const TSharedRef<SWidget>& Meter, TOptional<float> Fraction, const FLinearColor& Color);
#if WITH_DEV_AUTOMATION_TESTS
TOptional<float> NativeMeterFractionForTest(const TSharedRef<SWidget>& Meter);
FLinearColor NativeMeterColorForTest(const TSharedRef<SWidget>& Meter);
#endif
}
