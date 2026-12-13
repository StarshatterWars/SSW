#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace FlightPanelStyle
{
    inline constexpr double CenterPanelWidth = 326;
    inline constexpr float RightPanelTop = 16.f;
    inline constexpr float RightPanelBottom = .67f;
    inline constexpr float RightPanelInset = 16.f;
    bool IsMarakan();

    inline FLinearColor DividerColor()
    {
        return IsMarakan() ? FLinearColor(.62f, .22f, .13f, .82f)
            : FLinearColor(.18f, .45f, .63f, .65f);
    }

    const FSlateBrush& Glass();
    const FSlateBrush& Window();
    const FSlateBrush& TitleBar();

    inline void PaintGlass(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
        FVector2D Origin, FVector2D Size)
    {
        const auto& Brush = Glass();
        FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(FVector2f(Size),
            FSlateLayoutTransform(FVector2f(Origin))), &Brush, ESlateDrawEffect::None,
            Brush.TintColor.GetSpecifiedColor());
    }

    inline void PaintHeader(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
        FVector2D Origin, double Width, float Scale, const FString& Caption, FLinearColor Tint)
    {
        FSlateDrawElement::MakeText(Elements, Layer, Geometry.ToPaintGeometry(FVector2f(1, 1),
            FSlateLayoutTransform(FVector2f(Origin + FVector2D(12, 8) * Scale))), Caption,
            FCoreStyle::GetDefaultFontStyle("Bold", FMath::Max(6, int32(11 * Scale))), ESlateDrawEffect::None, Tint);
        FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(FVector2f((Width - 24) * Scale, Scale),
            FSlateLayoutTransform(FVector2f(Origin + FVector2D(12, 24) * Scale))),
            FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, DividerColor());
    }
}
