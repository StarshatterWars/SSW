#include "FighterHUDDetails.h"
#include "FormattingUtils.h"

#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Game.h"
#include "GameFramework/PlayerController.h"
#include "Instruction.h"
#include "Rendering/DrawElements.h"
#include "SceneView.h"
#include "Ship.h"
#include "ShipActor.h"
#include "SSWRuntimeSubsystem.h"
#include "Styling/CoreStyle.h"

void SFighterHUDDetails::DrawFlightNavigation(Ship& Player, const FGeometry& Geometry,
    FSlateWindowElementList& Elements, int32 Layer) const
{
    const bool bNavigation = FlightHUDMode == EFlightHUDMode::Navigation;
    const bool bFlightPath = !ThirdPerson.Get() && Player.GetVelocity().SizeSquared() > FMath::Square(50.0);
    const auto Overlay = ExternalOverlay.Get(EExternalOverlay::None);
    const bool bExternal = ThirdPerson.Get() && Overlay != EExternalOverlay::None &&
        Player.GetFlightPhase() >= EOPSMode::ACTIVE && !Player.GetDock();
    const bool bRoute = Player.GetFlightPhase()==EOPSMode::ACTIVE && !Player.GetDock() && Player.GetNextNavPoint();
    if (!bRoute && !bNavigation && !bFlightPath && !JumpReadout.bHasEntryPoint && !bExternal) return;

    const AShipActor* Presentation = Player.GetNativePresentation();
    UWorld* World = IsValid(Presentation) ? Presentation->GetWorld() : nullptr;
    const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
    const ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
    const auto* Runtime = World && World->GetGameInstance()
        ? World->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
    SimRegion* Region = Player.GetRegion();
    FSceneViewProjectionData Projection;
    if (!Runtime || !Region || !LocalPlayer || !LocalPlayer->ViewportClient ||
        !LocalPlayer->ViewportClient->Viewport ||
        !LocalPlayer->GetProjectionData(LocalPlayer->ViewportClient->Viewport, Projection))
        return;

    int32 Width, Height;
    Controller->GetViewportSize(Width, Height);
    if (Width <= 0 || Height <= 0) return;
    const FVector2D Size = Geometry.GetLocalSize();
    const FIntRect Rect = Projection.GetConstrainedViewRect();
    const FVector2D ViewScale(Size.X / Width, Size.Y / Height);
    const FVector2D HalfView = FVector2D(Rect.Width(), Rect.Height()) * ViewScale * 0.5;
    const FVector2D Center = FVector2D(Rect.Min) * ViewScale + HalfView;
    const FMatrix Matrix = Projection.ComputeViewProjectionMatrix();
    const FLinearColor ActiveColor(0.35f, 1.0f, 0.65f, 1.0f);
    const auto Project = [&](const FVector& Position)
    {
        return Matrix.TransformFVector4(FVector4(Runtime->GetVisualLocationForRegion(Region, Position), 1.0));
    };
    const auto IsOnScreen = [](const FVector4& Clip)
    {
        return Clip.W > 1.0 && FMath::Abs(Clip.X) < Clip.W && FMath::Abs(Clip.Y) < Clip.W;
    };
    const auto DrawLine = [&](const TArray<FVector2D>& Points, const FLinearColor& Color)
    {
        FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Points,
            ESlateDrawEffect::None, Color, true, 1.25f);
    };
    if (bExternal)
    {
        const auto ScreenPoint = [&](const FVector4& Clip)
        {
            return Center + FVector2D(Clip.X, -Clip.Y) / Clip.W * HalfView;
        };
        const auto DrawSegment = [&](const FVector& From, const FVector& To, const FLinearColor& Color)
        {
            const FVector4 A = Project(From), B = Project(To);
            double Start = 0, End = 1;
            // Clip in homogeneous coordinates before dividing by depth.
            const double Distances[][2] = {{A.W - 1, B.W - 1}, {A.W + A.X, B.W + B.X},
                {A.W - A.X, B.W - B.X}, {A.W + A.Y, B.W + B.Y}, {A.W - A.Y, B.W - B.Y}};
            for (const auto& Plane : Distances)
            {
                if (Plane[0] < 0 && Plane[1] < 0) return;
                if (Plane[0] < 0) Start = FMath::Max(Start, Plane[0] / (Plane[0] - Plane[1]));
                else if (Plane[1] < 0) End = FMath::Min(End, Plane[0] / (Plane[0] - Plane[1]));
            }
            if (Start <= End)
                DrawLine({ScreenPoint(A + (B - A) * Start), ScreenPoint(A + (B - A) * End)}, Color);
        };
        const FVector Origin = Player.GetLocation();
        const double Radius = FMath::Max(25.0, Player.GetNavigationHullRadius() * 1.45);
        const FLinearColor HeadingTint(.4f, .85f, 1.f, .8f);
        const FLinearColor TurnTint(1.f, .72f, .25f, .95f);
        const auto Direction = [](double Azimuth, double Elevation)
        {
            const double Horizontal = FMath::Cos(Elevation);
            return FVector(-FMath::Sin(Azimuth) * Horizontal, FMath::Sin(Elevation),
                -FMath::Cos(Azimuth) * Horizontal);
        };
        if (!Player.IsAirborne() && (Overlay == EExternalOverlay::Tactical || Overlay == EExternalOverlay::Grid))
        {
            const double CameraDistance = FVector::Distance(Projection.ViewOrigin, Presentation->GetActorLocation());
            const double Step = FMath::Max(250.0, FMath::Pow(2.0, FMath::CeilToDouble(FMath::Log2(FMath::Max(Radius, CameraDistance / 6.0)))));
            const FVector GridCenter(FMath::GridSnap(Origin.X, Step), FMath::FloorToDouble((Origin.Y - Radius) / Step) * Step,
                FMath::GridSnap(Origin.Z, Step));
            const double Extent = Step * 8;
            for (int32 Index = -8; Index <= 8; ++Index)
            {
                const double Offset = Step * Index;
                const FLinearColor Tint(.43f, .67f, .82f, Index % 4 == 0 ? .24f : .11f);
                DrawSegment(GridCenter + FVector(Offset, 0, -Extent), GridCenter + FVector(Offset, 0, Extent), Tint);
                DrawSegment(GridCenter + FVector(-Extent, 0, Offset), GridCenter + FVector(Extent, 0, Offset), Tint);
            }
        }
        if (Overlay != EExternalOverlay::Grid)
        {
            const FVector Heading = Player.GetHeading().GetSafeNormal();
            const FVector Course = Player.GetVelocity().SizeSquared() > FMath::Square(50.0)
                ? Player.GetVelocity().GetSafeNormal() : Heading;
            const FVector Tip = Origin + Course * Radius * 2.2;
            DrawSegment(Origin + Course * Radius * .65, Tip, HeadingTint);
            const FVector4 TipClip = Project(Tip);
            if (IsOnScreen(TipClip))
            {
                const FVector2D At = ScreenPoint(TipClip);
                DrawLine({At + FVector2D(0,-4), At + FVector2D(4,0), At + FVector2D(0,4),
                    At + FVector2D(-4,0), At + FVector2D(0,-4)}, HeadingTint);
            }
            if (Overlay == EExternalOverlay::Tactical && Player.GetFLCSMode() == EFLCSMode::HELM)
            {
                const double Azimuth = Player.GetCompassHeading(), Elevation = Player.GetCompassPitch();
                const double HeadingDelta = FMath::FindDeltaAngleRadians(Azimuth, Player.GetHelmHeading());
                const double PitchDelta = Player.GetHelmPitch() - Elevation;
                const auto RingPoint = [&](double Angle, bool bPitchRing)
                {
                    return Origin + Radius * (bPitchRing ? Direction(Azimuth, Angle) : Direction(Angle, 0));
                };
                for (bool bPitchRing : {false, true})
                {
                    constexpr int32 Segments = 48;
                    for (int32 Index = 0; Index < Segments; ++Index)
                    {
                        const double Angle = 2 * PI * Index / Segments;
                        const FVector Point = RingPoint(Angle, bPitchRing);
                        DrawSegment(Point, RingPoint(Angle + 2 * PI / Segments, bPitchRing), HeadingTint.CopyWithNewOpacity(.38f));
                        DrawSegment(Point, Origin + (Point - Origin) * (Index % 6 == 0 ? .9 : .96), HeadingTint);
                    }
                    const double Start = bPitchRing ? Elevation : Azimuth;
                    const double Delta = bPitchRing ? PitchDelta : HeadingDelta;
                    if (FMath::Abs(Delta) <= FMath::DegreesToRadians(5.0)) continue;
                    for (int32 Index = 0; Index < 16; ++Index)
                        DrawSegment(RingPoint(Start + Delta * Index / 16, bPitchRing),
                            RingPoint(Start + Delta * (Index + 1) / 16, bPitchRing), TurnTint);
                    const FVector End = RingPoint(Start + Delta, bPitchRing);
                    const FVector Tail = RingPoint(Start + Delta - FMath::Sign(Delta) * .09, bPitchRing);
                    DrawSegment(End, Origin + (Tail - Origin) * .94, TurnTint);
                    DrawSegment(End, Origin + (Tail - Origin) * 1.06, TurnTint);
                }
                const FVector Ordered = Direction(Player.GetHelmHeading(), Player.GetHelmPitch());
                DrawSegment(Origin + Ordered * Radius * .64, Origin + Ordered * Radius * 1.55, TurnTint);
            }
        }
    }
    if (JumpReadout.bHasEntryPoint)
    {
        const FVector4 Clip = Project(JumpReadout.EntryPoint);
        if (IsOnScreen(Clip))
        {
            const FVector2D At = Center + FVector2D(Clip.X,-Clip.Y) / Clip.W * HalfView;
            DrawLine({At+FVector2D(0,-10),At+FVector2D(10,0),At+FVector2D(0,10),At+FVector2D(-10,0),At+FVector2D(0,-10)},ActiveColor);
            const FString Label = FString::Printf(TEXT("FARCASTER: %s\n%s"),*JumpReadout.Gate,*UFormattingUtils::FormatDistance(JumpReadout.Range));
            FSlateDrawElement::MakeText(Elements,Layer+1,Geometry.ToPaintGeometry(FVector2f(220,36),FSlateLayoutTransform(FVector2f(At+FVector2D(14,12)))),
                Label,FCoreStyle::GetDefaultFontStyle("Bold",10),ESlateDrawEffect::None,ActiveColor);
        }
    }
    if (bFlightPath)
    {
        const FVector4 Clip = Project(Player.GetLocation() + Player.GetVelocity().GetSafeNormal() * 1e8);
        if (IsOnScreen(Clip))
        {
            const FVector2D At = Center + FVector2D(Clip.X, -Clip.Y) / Clip.W * HalfView;
            TArray<FVector2D> Ring;
            for (int32 Index = 0; Index <= 16; ++Index)
            {
                const double Angle = 2.0 * PI * Index / 16.0;
                Ring.Add(At + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * 7.0);
            }
            DrawLine(Ring, ActiveColor);
            DrawLine({At+FVector2D(-15,0), At+FVector2D(-7,0)}, ActiveColor);
            DrawLine({At+FVector2D(7,0), At+FVector2D(15,0)}, ActiveColor);
            DrawLine({At+FVector2D(0,-12), At+FVector2D(0,-7)}, ActiveColor);
        }
    }

    if (!bNavigation && !bRoute) return;
    const Instruction* Next = Player.GetNextNavPoint();
    // Reserve the active cross first, even if several route legs project onto it.
    TArray<FVector2D,TInlineAllocator<8>> Occupied;
    const auto PaintLabel=[&](const Instruction* Nav, int32 Number, FVector2D Anchor, FLinearColor Tint)
    {
        if (Anchor.X+175.>Size.X) Anchor.X-=192.;
        Anchor.X=FMath::Clamp(Anchor.X,4.,FMath::Max(4.,Size.X-175.));
        Anchor.Y=FMath::Clamp(Anchor.Y,4.,FMath::Max(4.,Size.Y-40.));
        for (const auto& Other : Occupied)
            if (FMath::Abs(Other.X-Anchor.X)<168. && FMath::Abs(Other.Y-Anchor.Y)<38.) return;
        Occupied.Add(Anchor);
        const char* Action=Instruction::ActionName(Nav->GetAction());
        FString Caption=FString::Printf(TEXT("NAV %02d"),Number);
        if (Action && *Action) Caption+=TEXT("  ")+FString(UTF8_TO_TCHAR(Action)).Left(14).ToUpper();
        const FString Range=UFormattingUtils::FormatDistance(FVector::Distance(Player.GetLocation(),OtherHand(Nav->GetLocation())));
        const auto Font=FCoreStyle::GetDefaultFontStyle("Bold",10);
        auto Row=[&](const FString& Value, double Y)
        {
            for (int32 Pass=0;Pass<2;++Pass)
            {
                const FVector2D Pos=Anchor+FVector2D(1-Pass,Y+1-Pass);
                FSlateDrawElement::MakeText(Elements,Layer+1+Pass,
                    Geometry.ToPaintGeometry(FVector2f(170,18),FSlateLayoutTransform(FVector2f(Pos))),
                    Value,Font,ESlateDrawEffect::None,Pass ? Tint : FLinearColor::Black);
            }
        };
        Row(Caption,0.);
        Row(Range,17.);
    };
    if (Next && Next->GetRegion()==Region)
    {
        const FVector4 Clip=Project(OtherHand(Next->GetLocation()));
        if (IsOnScreen(Clip))
            PaintLabel(Next,Player.GetNavIndex(Next),Center+FVector2D(Clip.X,-Clip.Y)/Clip.W*HalfView+FVector2D(18,-17),ActiveColor);
    }
    ListIter<Instruction> Route = Player.GetFlightPlan();
    for (int32 Index = 1; ++Route; ++Index)
    {
        const Instruction* Point = Route.value();
        if (!Point || Point->GetRegion() != Region || (!bNavigation && Point->GetStatus()>INSTRUCTION_STATUS::ACTIVE)) continue;
        const bool bNext = Point == Next;
        const FVector4 Clip = Project(OtherHand(Point->GetLocation()));
        const FLinearColor Color = bNext ? ActiveColor : Point->GetStatus() > INSTRUCTION_STATUS::ACTIVE
            ? FLinearColor(.27f,.48f,.44f,.75f) : FLinearColor(.37f,.77f,.73f,.95f);
        const FVector2D Direction(Clip.X, -Clip.Y);
        FVector2D Label;
        if (IsOnScreen(Clip))
        {
            const FVector2D At = Center + Direction / Clip.W * HalfView;
            if (!bNext) PaintLabel(Point,Index,At+FVector2D(18,-17),Color);
            if (!bNavigation) continue;
            DrawLine({At+FVector2D(0,-6), At+FVector2D(6,0), At+FVector2D(0,6),
                At+FVector2D(-6,0), At+FVector2D(0,-6)}, Color);
            continue;
        }
        else if (bNext && bNavigation && !Player.IsAutoTrackEngaged() && !Direction.ContainsNaN())
        {
            const FVector2D Normal = Direction.IsNearlyZero() ? FVector2D(0,1) : Direction.GetSafeNormal();
            const FVector2D Edge = HalfView - FVector2D(65,36);
            const double Distance = FMath::Min(Edge.X / FMath::Max(FMath::Abs(Normal.X), 0.001),
                Edge.Y / FMath::Max(FMath::Abs(Normal.Y), 0.001));
            if (Distance <= 0) continue;
            const FVector2D At = Center + Normal * Distance;
            const FVector2D Side(-Normal.Y, Normal.X);
            DrawLine({At-Normal*11+Side*6, At, At-Normal*11-Side*6}, Color);
            Label = At-Normal*20-FVector2D(23,8);
        }
        else continue;
        FSlateDrawElement::MakeText(Elements, Layer+1,
            Geometry.ToPaintGeometry(FVector2f(100,20), FSlateLayoutTransform(FVector2f(Label))),
            FString::Printf(TEXT("NAV %02d"), Index), FCoreStyle::GetDefaultFontStyle("Bold", 10),
            ESlateDrawEffect::None, Color);
    }
}
