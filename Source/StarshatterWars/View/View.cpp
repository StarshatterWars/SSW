/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025-2026.

    ORIGINAL AUTHOR AND STUDIO
    ==========================
    John DiCamillo / Destroyer Studios LLC

    SUBSYSTEM:    nGenEx.lib
    FILE:         View.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Combined View implementation (Window + View).
*/

#include "View.h"

#include "Bitmap.h"
#include "Fix.h"
#include "SystemFont.h"
#include "Polygon.h"
#include "Screen.h"
#include "Video.h"
#include "GameStructs.h"

#include "CoreMinimal.h"
#include "Math/Color.h"
#include "Math/Vector.h"

#include "HUDView.h"
#include "Engine/Texture2D.h"
#include "Rendering/DrawElements.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"

// +--------------------------------------------------------------------+

View::View(Screen* s, int ax, int ay, int aw, int ah)
    : rect(ax, ay, aw, ah)
    , screen(s)
    , window(nullptr)
    , parent(nullptr)
    , shown(true)
    , font(nullptr)
    , children(nullptr)
{
    // If your Screen can provide a Window, bind it here.
    // If not, leave it null and set it later via SetWindow(...)
    //
    // window = (screen ? screen->GetWindow() : nullptr);   // <-- only if this exists
}

View::View(View* inParent, int ax, int ay, int aw, int ah)
    : rect(ax, ay, aw, ah)
    , screen(inParent ? inParent->GetScreen() : nullptr)
    , window(inParent ? inParent->GetWindow() : nullptr)   // inherit window from parent
    , parent(inParent)
    , shown(true)
    , font(nullptr)
    , children(nullptr)
{
    if (parent)
        parent->AddView(this);
}

View::View(Screen* InScreen, View* InParent, int ax, int ay, int aw, int ah)
    : rect(ax, ay, aw, ah)
    , ViewRectPx(ax, ay, aw, ah)
    , screen(InScreen)
    , window(nullptr)
    , parent(InParent)
    , shown(true)
{
    // Inherit render context from parent if present:
    if (parent)
    {
        window = parent->GetWindow();   // your View stores window as View*
        screen = parent->GetScreen();   // parent already knows screen
        parent->AddView(this);
    }
    else
    {
        // Root view: render context will be resolved by Screen in your existing ctor,
        // or you can leave window null and set it later.
        // If your Screen has a root window/view, bind it here if you want.
    }
}

View::~View()
{
    // IMPORTANT:
    // Destroy whatever you actually own.
    // If you are now using the opaque children holder, delete it here.
    if (children)
    {
        //delete children;
        //children = nullptr;
    }

    // If you still truly use view_list and it needs explicit destroy:
    // view_list.destroy();
}

// +--------------------------------------------------------------------+

bool View::AddView(View* v)
{
    if (!v) return false;

    if (!view_list.contains(v))
        view_list.append(v);

    v->parent = this;
    if (!v->screen)
        v->screen = screen;

    return true;
}

bool View::DelView(View* v)
{
    if (!v) return false;

    View* removed = view_list.remove(v);
    if (removed == v)
    {
        v->parent = nullptr;
        return true;
    }

    return false;
}

// +--------------------------------------------------------------------+

void View::MoveTo(const Rect& r)
{
    if (rect.x == r.x &&
        rect.y == r.y &&
        rect.w == r.w &&
        rect.h == r.h)
        return;

    rect = r;

    // Notify self + children (legacy expectation)
    OnWindowMove();

    ListIter<View> v = view_list;
    while (++v)
        v->OnWindowMove();
}

// +--------------------------------------------------------------------+

void View::Paint()
{
    if (!shown)
        return;

    // This replaces Window::Paint iterating views:
    // a view paints itself, then its children.
    Refresh();

    ListIter<View> v = view_list;
    while (++v)
        v->Paint();
}

// +--------------------------------------------------------------------+

static inline void swap(int& a, int& b) { int tmp = a; a = b; b = tmp; }
static inline void sort(int& a, int& b) { if (a > b) swap(a, b); }
static inline void swap(double& a, double& b) { double tmp = a; a = b; b = tmp; }
static inline void sort(double& a, double& b) { if (a > b) swap(a, b); }

// UE helper: FColor -> Starshatter DWORD ARGB (matches Color packing in your Color.h)
static inline DWORD ToStarColorARGB(const FColor& C)
{
    return ((DWORD)C.R << 16) | ((DWORD)C.G << 8) | ((DWORD)C.B) | ((DWORD)C.A << 24);
}

// +--------------------------------------------------------------------+

Rect View::ClipRect(const Rect& r)
{
    Rect clip_rect = r;

    clip_rect.x += rect.x;
    clip_rect.y += rect.y;

    if (clip_rect.x < rect.x) {
        clip_rect.w -= rect.x - clip_rect.x;
        clip_rect.x = rect.x;
    }

    if (clip_rect.y < rect.y) {
        clip_rect.h -= rect.y - clip_rect.y;
        clip_rect.y = rect.y;
    }

    if (clip_rect.x + clip_rect.w > rect.x + rect.w)
        clip_rect.w = rect.x + rect.w - clip_rect.x;

    if (clip_rect.y + clip_rect.h > rect.y + rect.h)
        clip_rect.h = rect.y + rect.h - clip_rect.y;

    return clip_rect;
}

// +--------------------------------------------------------------------+

bool View::ClipLine(int& x1, int& y1, int& x2, int& y2)
{
    // vertical lines:
    if (x1 == x2) {
    clip_vertical:
        sort(y1, y2);
        if (x1 < 0 || x1 >= rect.w) return false;
        if (y1 < 0) y1 = 0;
        if (y2 >= rect.h) y2 = rect.h;
        return true;
    }

    // horizontal lines:
    if (y1 == y2) {
    clip_horizontal:
        sort(x1, x2);
        if (y1 < 0 || y1 >= rect.h) return false;
        if (x1 < 0) x1 = 0;
        if (x2 > rect.w) x2 = rect.w;
        return true;
    }

    // sort left to right:
    if (x1 > x2) {
        swap(x1, x2);
        swap(y1, y2);
    }

    double m = (double)(y2 - y1) / (double)(x2 - x1);
    double b = (double)y1 - (m * x1);

    // clip:
    if (x1 < 0) { x1 = 0; y1 = (int)b; }
    if (x1 >= rect.w)  return false;
    if (x2 < 0)        return false;
    if (x2 > rect.w - 1) { x2 = rect.w - 1; y2 = (int)(m * x2 + b); }

    if (y1 < 0 && y2 < 0)             return false;
    if (y1 >= rect.h && y2 >= rect.h) return false;

    if (y1 < 0) { y1 = 0; x1 = (int)(-b / m); }
    if (y1 >= rect.h) { y1 = rect.h - 1; x1 = (int)((y1 - b) / m); }
    if (y2 < 0) { y2 = 0; x2 = (int)(-b / m); }
    if (y2 >= rect.h) { y2 = rect.h - 1; x2 = (int)((y2 - b) / m); }

    if (x1 == x2) goto clip_vertical;
    if (y1 == y2) goto clip_horizontal;

    return true;
}

// +--------------------------------------------------------------------+

bool View::ClipLine(double& x1, double& y1, double& x2, double& y2)
{
    // vertical lines:
    if (x1 == x2) {
    clip_vertical:
        sort(y1, y2);
        if (x1 < 0 || x1 >= rect.w) return false;
        if (y1 < 0) y1 = 0;
        if (y2 >= rect.h) y2 = rect.h;
        return true;
    }

    // horizontal lines:
    if (y1 == y2) {
    clip_horizontal:
        sort(x1, x2);
        if (y1 < 0 || y1 >= rect.h) return false;
        if (x1 < 0) x1 = 0;
        if (x2 > rect.w) x2 = rect.w;
        return true;
    }

    // sort left to right:
    if (x1 > x2) {
        swap(x1, x2);
        swap(y1, y2);
    }

    double m = (y2 - y1) / (x2 - x1);
    double b = y1 - (m * x1);

    // clip:
    if (x1 < 0) { x1 = 0; y1 = b; }
    if (x1 >= rect.w)  return false;
    if (x2 < 0)        return false;
    if (x2 > rect.w - 1) { x2 = rect.w - 1; y2 = (m * x2 + b); }

    if (y1 < 0 && y2 < 0)             return false;
    if (y1 >= rect.h && y2 >= rect.h) return false;

    if (y1 < 0) { y1 = 0; x1 = (-b / m); }
    if (y1 >= rect.h) { y1 = rect.h - 1; x1 = ((y1 - b) / m); }
    if (y2 < 0) { y2 = 0; x2 = (-b / m); }
    if (y2 >= rect.h) { y2 = rect.h - 1; x2 = ((y2 - b) / m); }

    if (x1 == x2) goto clip_vertical;
    if (y1 == y2) goto clip_horizontal;

    return true;
}

namespace
{
HUDView* ActiveViewPaint()
{
    HUDView* Hud = HUDView::GetInstance();
    return Hud && Hud->HasPaint() ? Hud : nullptr;
}

void PaintViewBox(const Rect& Bounds, int X1, int Y1, int X2, int Y2,
                  const FSlateBrush& Brush, FColor Color)
{
    auto* Hud = ActiveViewPaint();
    if (!Hud || X1 == X2 || Y1 == Y2) return;
    const FVector2f Origin(Bounds.x + FMath::Min(X1,X2), Bounds.y + FMath::Min(Y1,Y2));
    const FVector2f Size(FMath::Abs(X2-X1), FMath::Abs(Y2-Y1));
    FSlateDrawElement::MakeBox(Hud->GetPaintContext()->OutDrawElements, Hud->GetPaintLayer(),
        Hud->GetPaintGeometry()->ToPaintGeometry(Size,FSlateLayoutTransform(Origin)),
        &Brush, ESlateDrawEffect::None, FLinearColor(Color));
}
}

void View::DrawLine(int X1,int Y1,int X2,int Y2,const FColor& Color,int Blend)
{
    if (!ActiveViewPaint() || !ClipLine(X1,Y1,X2,Y2)) return;
    const FVector Points[] = {FVector(X1,Y1,0),FVector(X2,Y2,0)};
    DrawLines(2,Points,Color,Blend);
}

void View::DrawRect(int X1,int Y1,int X2,int Y2,const FColor& Color,int Blend)
{
    const FVector Points[] = {FVector(X1,Y1,0),FVector(X2,Y1,0),FVector(X2,Y2,0),FVector(X1,Y2,0)};
    DrawPoly(4,Points,Color,Blend);
}

void View::DrawRect(const Rect& R,const FColor& Color,int Blend)
{
    DrawRect(R.x,R.y,R.x+R.w,R.y+R.h,Color,Blend);
}

void View::FillRect(int X1,int Y1,int X2,int Y2,const FColor& Color,int)
{
    if (ActiveViewPaint()) PaintViewBox(rect,X1,Y1,X2,Y2,*FCoreStyle::Get().GetBrush("WhiteBrush"),Color);
}

void View::FillRect(const Rect& R,const FColor& Color,int Blend)
{
    FillRect(R.x,R.y,R.x+R.w,R.y+R.h,Color,Blend);
}

void View::DrawLines(int Count,const FVector* Points,const FColor& Color,int)
{
    auto* Hud = ActiveViewPaint();
    if (!Hud || !Points || Count < 2) return;
    TArray<FVector2D> Path;
    Path.Reserve(Count);
    for (int I=0; I<Count; ++I) Path.Emplace(rect.x+Points[I].X,rect.y+Points[I].Y);
    FSlateDrawElement::MakeLines(Hud->GetPaintContext()->OutDrawElements, Hud->GetPaintLayer(),
        Hud->GetPaintGeometry()->ToPaintGeometry(), Path, ESlateDrawEffect::None, FLinearColor(Color), true, 1.f);
}

void View::DrawPoly(int Count,const FVector* Points,const FColor& Color,int Blend)
{
    if (!ActiveViewPaint() || !Points || Count < 2) return;
    TArray<FVector> Closed(Points,Count);
    Closed.Add(Points[0]);
    DrawLines(Closed.Num(),Closed.GetData(),Color,Blend);
}

void View::FillPoly(int Count,const FVector* Points,const FColor& Color,int)
{
    auto* Hud = ActiveViewPaint();
    if (!Hud || !Points || Count < 3 || Count > MAX_uint16) return;
    const auto Transform = Hud->GetPaintGeometry()->GetAccumulatedRenderTransform();
    const auto Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
    TArray<FSlateVertex> Vertices;
    TArray<SlateIndex> Indices;
    Vertices.Reserve(Count);
    Indices.Reserve((Count-2)*3);
    for (int I=0; I<Count; ++I)
    {
        const FVector2f Pos(rect.x+Points[I].X,rect.y+Points[I].Y);
        Vertices.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform,Pos,FVector2f(.5f,.5f),Color));
        if (I>=2) { Indices.Add(0); Indices.Add(I-1); Indices.Add(I); }
    }
    FSlateDrawElement::MakeCustomVerts(Hud->GetPaintContext()->OutDrawElements,Hud->GetPaintLayer(),Handle,Vertices,Indices,nullptr,0,0);
}

void View::DrawTextureRect(int X1,int Y1,int X2,int Y2,UTexture2D* Texture,FColor Tint,float Radians)
{
    if (!Texture || !ActiveViewPaint()) return;
    FSlateBrush Brush;
    Brush.SetResourceObject(Texture);
    if (FMath::IsNearlyZero(Radians))
    {
        PaintViewBox(rect,X1,Y1,X2,Y2,Brush,Tint);
        return;
    }
    auto* Hud = ActiveViewPaint();
    const FVector2f Origin(rect.x + X1, rect.y + Y1);
    const FVector2f Size(X2-X1, Y2-Y1);
    FSlateDrawElement::MakeRotatedBox(Hud->GetPaintContext()->OutDrawElements, Hud->GetPaintLayer(),
        Hud->GetPaintGeometry()->ToPaintGeometry(Size, FSlateLayoutTransform(Origin)),
        &Brush, ESlateDrawEffect::None, Radians, TOptional<FVector2D>(),
        FSlateDrawElement::RelativeToElement, FLinearColor(Tint));
}

void View::DrawBitmap(int X1,int Y1,int X2,int Y2,Bitmap* Image,int)
{
    if (Image) DrawTextureRect(X1,Y1,X2,Y2,Image->GetTexture(),FColor::White);
}

void View::FadeBitmap(int X1,int Y1,int X2,int Y2,Bitmap* Image,const FColor& Tint,int)
{
    if (Image) DrawTextureRect(X1,Y1,X2,Y2,Image->GetTexture(),Tint);
}

void View::ClipBitmap(int X1,int Y1,int X2,int Y2,Bitmap* Image,const FColor& Tint,int Blend,const Rect& Clip)
{
    auto* Hud = ActiveViewPaint();
    if (!Hud || !Image) return;
    auto& Elements = Hud->GetPaintContext()->OutDrawElements;
    const Rect R = ClipRect(Clip);
    Elements.PushClip(FSlateClippingZone(Hud->GetPaintGeometry()->ToPaintGeometry(
        FVector2f(R.w,R.h),FSlateLayoutTransform(FVector2f(R.x,R.y)))));
    FadeBitmap(X1,Y1,X2,Y2,Image,Tint,Blend);
    Elements.PopClip();
}

void View::TileBitmap(int X1,int Y1,int X2,int Y2,Bitmap* Image,int)
{
    if (!ActiveViewPaint() || !Image || !Image->GetTexture()) return;
    FSlateBrush Brush;
    Brush.SetResourceObject(Image->GetTexture());
    Brush.ImageSize = FVector2D(Image->Width(),Image->Height());
    Brush.Tiling = ESlateBrushTileType::Both;
    PaintViewBox(rect,X1,Y1,X2,Y2,Brush,FColor::White);
}

namespace
{
void ViewEllipsePoints(FVector (&Points)[48],int X1,int Y1,int X2,int Y2)
{
    for (int I=0; I<48; ++I)
    {
        const double Angle = I * UE_TWO_PI / 48;
        Points[I] = FVector(.5*(X1+X2+(X2-X1)*FMath::Cos(Angle)),.5*(Y1+Y2+(Y2-Y1)*FMath::Sin(Angle)),0);
    }
}
}
void View::DrawEllipse(int X1,int Y1,int X2,int Y2,const FColor& Color,int Blend)
{
    if (!ActiveViewPaint()) return;
    FVector Points[48];
    ViewEllipsePoints(Points,X1,Y1,X2,Y2);
    DrawPoly(48,Points,Color,Blend);
}
void View::FillEllipse(int X1,int Y1,int X2,int Y2,const FColor& Color,int Blend)
{
    if (!ActiveViewPaint()) return;
    FVector Points[48];
    ViewEllipsePoints(Points,X1,Y1,X2,Y2);
    FillPoly(48,Points,Color,Blend);
}

void View::ExecFrame()
{ 
    // usually overridden
}

void View::DrawTextRect(const char* txt, int count, Rect& txt_rect, DWORD flags)
{
    if (!font)
        return;

    if (!txt)
        return;

    if (count <= 0)
        count = (int)strlen(txt);

    // Clip the rect to this view:
    Rect clip_rect = txt_rect;

    if (clip_rect.x < 0) {
        const int dx = -clip_rect.x;
        clip_rect.x += dx;
        clip_rect.w -= dx;
    }

    if (clip_rect.y < 0) {
        const int dy = -clip_rect.y;
        clip_rect.y += dy;
        clip_rect.h -= dy;
    }

    if (clip_rect.w < 1 || clip_rect.h < 1)
        return;

    if (clip_rect.x + clip_rect.w > rect.w)
        clip_rect.w = rect.w - clip_rect.x;

    if (clip_rect.y + clip_rect.h > rect.h)
        clip_rect.h = rect.h - clip_rect.y;

    // Convert to window space:
    clip_rect.x += rect.x;
    clip_rect.y += rect.y;

    // Draw:
    font->DrawText(txt, count, clip_rect, flags);
    font->SetAlpha(1.0);

    // If calc-only, return measured rect back to caller:
    if (flags & DT_CALCRECT) {
        txt_rect.w = clip_rect.w;
        txt_rect.h = clip_rect.h;
    }
}

void
View::SetStatusColor(SYSTEM_STATUS status)
{
    switch (status) {
    default:
    case SYSTEM_STATUS::NOMINAL:     StatusColor = TextColor;			break;
    case SYSTEM_STATUS::DEGRADED:    StatusColor = FColor(255, 255, 0); break;
    case SYSTEM_STATUS::CRITICAL:    StatusColor = FColor(255, 0, 0);	break;
    case SYSTEM_STATUS::DESTROYED:   StatusColor = FColor(0, 0, 0);		break;
    }
}

void
View::SetTextColor(FColor TColor)
{
    TextColor = TColor;
}

void 
View::SetHUDColor(FColor HColor)
{
    HudColor = HColor;
}

void View::DrawTextRect(const FString& Text, int Count, Rect& TxtRect, DWORD Flags)
{
    if (Text.IsEmpty())
        return;

    FTCHARToUTF8 Conv(*Text);
    DrawTextRect(Conv.Get(), Count, TxtRect, Flags);
}

void View::Print(int x1, int y1, const char* fmt, ...)
{
    if (!font || !fmt)
        return;

    if (x1 < 0 || y1 < 0 || x1 >= rect.w || y1 >= rect.h)
        return;

    x1 += rect.x;
    y1 += rect.y;

    char msgbuf[512];

    va_list args;
    va_start(args, fmt);

#if PLATFORM_WINDOWS
    vsnprintf_s(msgbuf, sizeof(msgbuf), _TRUNCATE, fmt, args);
#else
    vsnprintf(msgbuf, sizeof(msgbuf), fmt, args);
#endif

    va_end(args);

    font->DrawString(msgbuf, (int)strlen(msgbuf), x1, y1, rect);
}

// ------------------------------------------------------------
// Unreal-friendly FString Print
// ------------------------------------------------------------
void View::Print(int x1, int y1, const FString& InText)
{
    if (InText.IsEmpty())
        return;

    FTCHARToUTF8 Conv(*InText);
    Print(x1, y1, "%s", Conv.Get());
}

bool View::OnMouseButtonDown(int32 Button, const FVector2D& Pos) { return false; }
bool View::OnMouseButtonUp(int32 Button, const FVector2D& Pos) { return false; }
bool View::OnMouseMove(const FVector2D& Pos) { return false; }
bool View::OnKeyDown(int32 Key, bool bRepeat) { return false; }

void View::Show() {}
void View::Hide() {}

bool View::OnMouseDown(int32 Button, int32 x, int32 y)
{
    return OnMouseButtonDown(Button, FVector2D((float)x, (float)y));
}

bool View::OnMouseUp(int32 Button, int32 x, int32 y)
{
    return OnMouseButtonUp(Button, FVector2D((float)x, (float)y));
}

bool View::OnMouseMove(int32 x, int32 y)
{
    return OnMouseMove(FVector2D((float)x, (float)y));
}

bool View::OnKeyDown(int32 Key)
{
    return OnKeyDown(Key, false);
}

bool View::OnKeyUp(int32 Key)
{
    return false;
}

