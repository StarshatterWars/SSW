// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatFirstUseLayout.h"
#include "Widgets/SCompoundWidget.h"

namespace NeoStackNativeChat
{
namespace
{
class SNativeFirstUseViewport final : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SNativeFirstUseViewport, SCompoundWidget)
public:
	SNativeFirstUseViewport() : MaximumWidth(*this, 520.f), TopFraction(*this, 0.f) {}
	SLATE_BEGIN_ARGS(SNativeFirstUseViewport) {} SLATE_END_ARGS()
	void Construct(const FArguments&, TSharedRef<SWidget> Scroll,
		TSharedRef<FNativeFirstUseLayout> InLayout, TAttribute<float> InMaximumWidth, TAttribute<float> InTopFraction)
	{
		SetCanTick(false); Layout = InLayout; MaximumWidth.Assign(*this, MoveTemp(InMaximumWidth));
		TopFraction.Assign(*this, MoveTemp(InTopFraction));
		SetTag(TEXT("NativeChat.FirstUse.Viewport")); ChildSlot[Scroll];
	}
	FVector2D ComputeDesiredSize(float) const override
	{
		// This viewport fills its parent's allocation. Child prose height must not
		// resize that allocation; SScrollBox owns the measured content extent.
		return FVector2D::ZeroVector;
	}
	void OnArrangeChildren(const FGeometry& Geometry, FArrangedChildren& Arranged) const override
	{
		const auto Child = ChildSlot.GetWidget();
		// Reserve a fixed scrollbar lane even for short pages: crossing the overflow
		// threshold must not narrow the text and create a wrap/scrollbar feedback.
		const float Available = static_cast<float>(Geometry.GetLocalSize().X);
		const float Cap = MaximumWidth.Get();
		if (!FMath::IsFinite(Available) || Available <= 0.f) return;
		const float Width = FMath::Max(1.f, FMath::Min(FMath::IsFinite(Cap) ? FMath::Max(1.f, Cap) : 520.f,
			Available - NativeFirstUseScrollbarLane));
		const float Scale = Geometry.GetAccumulatedLayoutTransform().GetScale();
		if (!bMeasuring && (!FMath::IsNearlyEqual(Layout->ContentWidth, Width, .01f) || !FMath::IsNearlyEqual(MeasuredScale, Scale, .001f)))
		{
			TGuardValue<bool> Guard(bMeasuring, true);
			Layout->ContentWidth = Width; MeasuredScale = Scale; ++Layout->WidthMeasures;
			// The stable scroll child is pinned across attribute evaluation. A normal
			// prepass then sees all explicit width bindings before scroll arrangement.
			// No SetContent/model events or iterative layout loop occur here.
			Child->MarkPrepassAsDirty(); Child->SlatePrepass(Scale);
		}
		// Arrange from the current allocation, never last frame's cached geometry.
		// Keep the remaining height scrollable even when the window is short.
		const float Fraction = TopFraction.Get();
		const float Inset = Geometry.GetLocalSize().Y * (FMath::IsFinite(Fraction) ? FMath::Clamp(Fraction, 0.f, .3f) : 0.f);
		SCompoundWidget::OnArrangeChildren(Geometry.MakeChild(
			FVector2D(Available, FMath::Max(0.f, Geometry.GetLocalSize().Y - Inset)),
			FSlateLayoutTransform(FVector2D(0.f, Inset))), Arranged);
	}
private:
	TSharedPtr<FNativeFirstUseLayout> Layout;
	TSlateAttribute<float> MaximumWidth;
	TSlateAttribute<float> TopFraction;
	mutable bool bMeasuring = false;
	mutable float MeasuredScale = 0;
};
SLATE_IMPLEMENT_WIDGET(SNativeFirstUseViewport)
void SNativeFirstUseViewport::PrivateRegisterAttributes(FSlateAttributeInitializer& Initializer)
{
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION(Initializer, MaximumWidth, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION(Initializer, TopFraction, EInvalidateWidgetReason::Layout);
}
}
TSharedRef<SWidget> MakeNativeFirstUseViewport(TSharedRef<SWidget> Scroll,
	TSharedRef<FNativeFirstUseLayout> Layout, TAttribute<float> MaximumWidth, TAttribute<float> TopFraction)
{
	return SNew(SNativeFirstUseViewport, MoveTemp(Scroll), MoveTemp(Layout), MoveTemp(MaximumWidth), MoveTemp(TopFraction));
}
}
