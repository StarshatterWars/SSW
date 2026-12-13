#pragma once

#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace ILSOverlay
{
    inline void PaintMarker(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
        const FVector2D& Point, const FString& Label, const FLinearColor& Color)
    {
        const TArray<FVector2D> Diamond = {Point+FVector2D(0,-6), Point+FVector2D(6,0),
            Point+FVector2D(0,6), Point+FVector2D(-6,0), Point+FVector2D(0,-6)};
        FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Diamond,
            ESlateDrawEffect::None, Color, true, 1.5f);
        FSlateDrawElement::MakeText(Elements, Layer,
            Geometry.ToPaintGeometry(FVector2D(240,20), FSlateLayoutTransform(Point+FVector2D(9,-8))),
            Label, FCoreStyle::GetDefaultFontStyle("Regular",10), ESlateDrawEffect::None, Color);
    }

    inline void PaintHoop(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
        const FVector2D (&Points)[4], const FLinearColor& Color, const FSlateBrush* Brush)
    {
        if (Brush && FSlateApplication::IsInitialized())
        {
            const FVector2f UVs[4] = {{0,1}, {1,1}, {1,0}, {0,0}};
            TArray<FSlateVertex> Vertices;
            Vertices.Reserve(4);
            for (int32 Corner = 0; Corner < UE_ARRAY_COUNT(Points); ++Corner)
                Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(
                    Geometry.GetAccumulatedRenderTransform(), FVector2f(Points[Corner]), UVs[Corner], Color.ToFColor(true)));
            const TArray<SlateIndex> Indices = {0,1,2,0,2,3};
            FSlateDrawElement::MakeCustomVerts(Elements, Layer,
                FSlateApplication::Get().GetRenderer()->GetResourceHandle(*Brush), Vertices, Indices, nullptr, 0, 0);
        }
        const TArray<FVector2D> Outline = {Points[0], Points[1], Points[2], Points[3], Points[0]};
        FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Outline,
            ESlateDrawEffect::None, Color, true, 1.5f);
    }
}
