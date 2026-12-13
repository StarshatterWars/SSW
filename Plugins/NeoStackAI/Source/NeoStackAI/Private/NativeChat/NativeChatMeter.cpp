// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatMeter.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"

namespace NeoStackNativeChat
{
FLinearColor NativeMeterColor(double UsedPercent, double Caution, double Critical)
{
	if (UsedPercent < Caution) return FLinearColor(FColor(0x22, 0xc5, 0x5e));
	if (UsedPercent < Critical) return FLinearColor(FColor(0xea, 0xb3, 0x08));
	return FLinearColor(FColor(0xef, 0x44, 0x44));
}
FLinearColor NativeMeterIdleColor() { return FLinearColor(FColor(0x71, 0x71, 0x7a)); }

class SNativeMeter final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeMeter) {} SLATE_END_ARGS()
	void Construct(const FArguments&, bool bInRing, FVector2D InSize)
	{
		bRing = bInRing; Size = InSize; Color = NativeMeterIdleColor();
		Pill = FSlateRoundedBoxBrush(FLinearColor::White, float(Size.Y) * 0.5f);
		SetCanTick(false);
	}
	void Set(TOptional<float> InFraction, const FLinearColor& InColor)
	{
		if (InFraction) InFraction = FMath::IsFinite(*InFraction) ? FMath::Clamp(*InFraction, 0.0f, 1.0f) : 0.0f;
		if (Fraction == InFraction && Color == InColor) return;
		Fraction = InFraction; Color = InColor;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	TOptional<float> GetFraction() const { return Fraction; }
	FLinearColor GetColor() const { return Color; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(Size.X > 0 ? Size.X : 24.0, Size.Y); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& WidgetStyle, bool bParentEnabled) const override
	{
		const FLinearColor Tint = WidgetStyle.GetColorAndOpacityTint();
		const FLinearColor Track = WidgetStyle.GetForegroundColor().CopyWithNewOpacity(0.15f) * Tint;
		const FLinearColor Fill = Color * Tint;
		const FVector2D Local = Geometry.GetLocalSize();
		const ESlateDrawEffect Effect = bParentEnabled && IsEnabled() ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
		if (!bRing)
		{
			FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), &Pill, Effect, Track);
			if (Fraction && *Fraction > 0)
			{
				// Below one cap width a rounded fill would collapse into a sliver.
				const double Width = FMath::Clamp(Local.X * *Fraction, FMath::Min(Local.Y, Local.X), Local.X);
				FSlateDrawElement::MakeBox(Elements, Layer + 1, Geometry.ToPaintGeometry(FVector2D(Width, Local.Y), FSlateLayoutTransform()), &Pill, Effect, Fill);
			}
			return Layer + 1;
		}
		const float Stroke = float(FMath::Min(Local.X, Local.Y)) * 0.14f;
		const FVector2f Center(float(Local.X) * 0.5f, float(Local.Y) * 0.5f);
		const float Radius = float(FMath::Min(Local.X, Local.Y)) * 0.5f - Stroke * 0.5f;
		auto Arc = [&](float Sweep)
		{
			const int32 Segments = FMath::Max(2, FMath::CeilToInt32(48.0f * Sweep));
			TArray<FVector2f> Points; Points.Reserve(Segments + 1);
			for (int32 Index = 0; Index <= Segments; ++Index)
			{
				// Twelve o'clock, clockwise; Slate's Y axis points down.
				const float Angle = -HALF_PI + (2.0f * PI * Sweep) * float(Index) / float(Segments);
				Points.Add(Center + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
			}
			return Points;
		};
		// Line thickness is in screen pixels, unlike the geometry it is drawn in.
		const float Thickness = Stroke * Geometry.Scale;
		FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Arc(1.0f), Effect, Track, true, Thickness);
		if (Fraction && *Fraction > 0)
			FSlateDrawElement::MakeLines(Elements, Layer + 1, Geometry.ToPaintGeometry(), Arc(*Fraction), Effect, Fill, true, Thickness);
		return Layer + 1;
	}
private:
	FSlateRoundedBoxBrush Pill{FLinearColor::White, 3.0f};
	FVector2D Size = FVector2D::ZeroVector;
	TOptional<float> Fraction;
	FLinearColor Color;
	bool bRing = false;
};

TSharedRef<SWidget> BuildNativeMeterBar(float Height, float Width) { return SNew(SNativeMeter, false, FVector2D(Width, Height)); }
TSharedRef<SWidget> BuildNativeMeterRing(float Size) { return SNew(SNativeMeter, true, FVector2D(Size, Size)); }
void SetNativeMeter(const TSharedRef<SWidget>& Meter, TOptional<float> Fraction, const FLinearColor& Color)
{ StaticCastSharedRef<SNativeMeter>(Meter)->Set(Fraction, Color); }
#if WITH_DEV_AUTOMATION_TESTS
TOptional<float> NativeMeterFractionForTest(const TSharedRef<SWidget>& Meter) { return StaticCastSharedRef<SNativeMeter>(Meter)->GetFraction(); }
FLinearColor NativeMeterColorForTest(const TSharedRef<SWidget>& Meter) { return StaticCastSharedRef<SNativeMeter>(Meter)->GetColor(); }
#endif
}
