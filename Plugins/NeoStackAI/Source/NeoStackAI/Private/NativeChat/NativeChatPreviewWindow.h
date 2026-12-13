// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
namespace NeoStackNativeChat
{
inline FVector2D NativePreviewWindowPosition(const FVector2D& Center, const FVector2D& Size, const FSlateRect& Area)
{
 FVector2D Position = Center - Size * 0.5;
 Position.X = FMath::Clamp(Position.X, double(Area.Left), FMath::Max(double(Area.Left), double(Area.Right) - Size.X));
 Position.Y = FMath::Clamp(Position.Y, double(Area.Top), FMath::Max(double(Area.Top), double(Area.Bottom) - Size.Y));
 return Position;
}
// Fixed-size modeless previews must be positioned before show. Native-child
// ownership alone does not center a window over the chat that opened it.
inline void ShowNativePreviewWindow(const TSharedRef<SWindow>& Window, const TSharedPtr<SWidget>& Parent, bool bBringToFront = true)
{
 auto& App = FSlateApplication::Get();
 const auto ParentWindow = Parent ? App.FindWidgetWindow(Parent.ToSharedRef()) : App.GetActiveTopLevelWindow();
 if (!ParentWindow) { App.AddWindow(Window); return; }
 App.AddWindowAsNativeChild(Window, ParentWindow.ToSharedRef(), false);
 const FVector2D Size = Window->GetSizeInScreen();
 const FVector2D Center = FVector2D(ParentWindow->GetPositionInScreen()) + FVector2D(ParentWindow->GetSizeInScreen()) * 0.5;
 const FSlateRect Area = App.GetWorkArea(FSlateRect(Center, Center + FVector2D(1, 1)));
 const FVector2D Position = NativePreviewWindowPosition(Center, Size, Area);
 Window->ReshapeWindow(Position, Size); Window->ShowWindow(); if (bBringToFront) Window->BringToFront();
}
}
