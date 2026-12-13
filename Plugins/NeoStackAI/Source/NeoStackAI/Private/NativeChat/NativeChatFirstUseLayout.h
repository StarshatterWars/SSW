// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;

namespace NeoStackNativeChat
{
inline constexpr float NativeFirstUseScrollbarThickness = 4.f;
inline constexpr float NativeFirstUseScrollbarMargin = 4.f;
inline constexpr float NativeFirstUseScrollbarLane = NativeFirstUseScrollbarThickness + 2.f * NativeFirstUseScrollbarMargin;
// Value-only width shared by one first-use viewport and its text/layout children.
// No model, IO, callbacks or widget ownership. Retained children cannot act on it.
struct FNativeFirstUseLayout
{
	float ContentWidth = 0;
	uint64 WidthMeasures = 0;
};
// The child must be a viewport-filling scroll container, not an auto-height row.
// Width is measured at this boundary before the scroll subtree is arranged.
TSharedRef<SWidget> MakeNativeFirstUseViewport(TSharedRef<SWidget> Scroll,
	TSharedRef<FNativeFirstUseLayout> Layout, TAttribute<float> MaximumWidth,
	TAttribute<float> TopFraction = 0.f);
}
