#include "PinballMachineActor.h"

#include "Engine/GameViewportClient.h"
#include "Components/SceneComponent.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

namespace
{
    const FVector2D FieldSize(420, 620);
    constexpr double PinballBallRadius = 7;
    constexpr double StepSeconds = 1.0 / 240.0;
    const FVector2D Plunger(388, 554);
    const FVector2D Pivots[] = {{125, 528}, {258, 528}};
    const FVector2D Targets[] = {{96, 208}, {203, 133}, {304, 205}};
    const FVector2D Kickers[] = {{127, 363}, {287, 343}};
    const FVector2D LaunchGate(286, 80);

    struct FRail { FVector2D Start, End; };
    const FRail Rails[] = {
        {{35, 23}, {403, 23}}, {{403, 23}, {403, 602}},
        {{35, 23}, {17, 80}}, {{17, 80}, {17, 465}},
        {{17, 465}, {111, 548}}, {{364, 146}, {364, 470}},
        {{364, 470}, {271, 548}}, {{364, 470}, {364, 602}},
        {{17, 272}, {75, 299}}, {{364, 271}, {321, 300}},
        {{403, 34}, {359, 75}},
    };

    bool Deflect(FVector2D& Ball, FVector2D& Velocity, FVector2D Nearest, double ContactRadius, double Rebound)
    {
        const FVector2D Delta = Ball - Nearest;
        const double Distance = Delta.Size();
        if (Distance >= ContactRadius || Distance < UE_SMALL_NUMBER)
            return false;

        const FVector2D Normal = Delta / Distance;
        Ball = Nearest + Normal * ContactRadius;
        const double Approach = FVector2D::DotProduct(Velocity, Normal);
        if (Approach >= 0)
            return false;
        Velocity -= (1 + Rebound) * Approach * Normal;
        return true;
    }

    FVector2D NearestOnRail(FVector2D Point, FVector2D Start, FVector2D End)
    {
        const FVector2D Edge = End - Start;
        return Start + Edge * FMath::Clamp(FVector2D::DotProduct(Point - Start, Edge) / Edge.SizeSquared(), 0., 1.);
    }
}

class SOrionPinballPlayfield : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionPinballPlayfield) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&, APinballMachineActor* Actor) { Machine = Actor; }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(780, 660); }
    bool SupportsKeyboardFocus() const override { return true; }
    void OnFocusLost(const FFocusEvent&) override
    {
        if (APinballMachineActor* Actor = Machine.Get())
        {
            Actor->bFlipper[0] = Actor->bFlipper[1] = false;
            Actor->bCharging = false;
            Actor->Charge = 0;
        }
    }

    FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override { return Key(Event, true); }
    FReply OnKeyUp(const FGeometry&, const FKeyEvent& Event) override { return Key(Event, false); }

    int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
        FSlateWindowElementList& Output, int32 Layer, const FWidgetStyle&, bool) const override
    {
        const APinballMachineActor* Actor = Machine.Get();
        if (!Actor)
            return Layer;

        const auto& Style = FCoreStyle::Get();
        const FSlateBrush* White = Style.GetBrush("WhiteBrush");
        const FVector2D Size = Geometry.GetLocalSize();
        const double Scale = FMath::Min(Size.X / 780., Size.Y / 660.);
        const FVector2D Offset = (Size - FVector2D(780, 660) * Scale) * .5;
        const FVector2D FieldOffset(20, 20);
        const FLinearColor Ink(.54f, .88f, .92f);
        const FLinearColor Active(1.f, .57f, .18f);
        const auto At = [&](FVector2D Pos, FVector2D Extent)
        {
            return Geometry.ToPaintGeometry(FVector2f(Extent), FSlateLayoutTransform(static_cast<float>(Scale), FVector2f(Offset + Pos * Scale)));
        };
        const auto Line = [&](const TArray<FVector2f>& Vertices, FLinearColor Color, float Width)
        {
            FSlateDrawElement::MakeLines(Output, Layer + 2, At(FieldOffset, FieldSize), Vertices, ESlateDrawEffect::None, Color, true, Width);
        };
        const auto Ring = [&](FVector2D Center, double R, FLinearColor Color, float Width)
        {
            TArray<FVector2f> Vertices;
            for (int32 Index = 0; Index <= 24; ++Index)
            {
                const double Angle = Index * UE_TWO_PI / 24.;
                Vertices.Emplace(Center + R * FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)));
            }
            Line(Vertices, Color, Width);
        };
        const auto Label = [&](FVector2D Position, const FString& Text, int32 Points, FLinearColor Color)
        {
            FSlateDrawElement::MakeText(Output, Layer + 3, At(Position, {300, 36}), Text,
                FCoreStyle::GetDefaultFontStyle("Bold", Points),
                ESlateDrawEffect::None, Color);
        };

        FSlateDrawElement::MakeBox(Output, Layer, Geometry.ToPaintGeometry(), White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, .92f));
        FSlateDrawElement::MakeBox(Output, Layer + 1, At({0, 0}, {780, 660}), White, ESlateDrawEffect::None, FLinearColor(.028f, .062f, .094f));
        FSlateDrawElement::MakeBox(Output, Layer + 1, At(FieldOffset, FieldSize), White, ESlateDrawEffect::None, FLinearColor(.016f, .12f, .15f));
        for (const auto& Rail : Rails)
            Line({FVector2f(Rail.Start), FVector2f(Rail.End)}, Ink, 3.f);
        for (int32 I = 0; I < UE_ARRAY_COUNT(Targets); ++I)
            Ring(Targets[I], 22, Actor->bTargetHit[I] ? Ink : Active, 4.f);
        for (FVector2D Kicker : Kickers)
            Ring(Kicker, 19, Ink, 3.f);
        const bool bGateLit = Actor->bTargetHit[0] && Actor->bTargetHit[1] && Actor->bTargetHit[2];
        Ring(LaunchGate, 26, bGateLit ? Active : Ink * .56f, 4.f);
        for (int32 Side = 0; Side < 2; ++Side)
            Line({FVector2f(Pivots[Side]), FVector2f(Actor->FlipperTip(Side))}, Active, 10.f);
        if (Actor->Balls > 0)
            Ring(Actor->Ball, PinballBallRadius, FLinearColor::White, 4.f);
        if (Actor->bCharging)
            Line({{388.f, 600.f}, {388.f, 600.f - static_cast<float>(Actor->Charge) * 38.f}}, Active, 6.f);

        Label({464, 48}, TEXT("ORION SORTIE"), 28, Ink);
        Label({466, 119}, FString::Printf(TEXT("SCORE  %07d"), Actor->Score), 21, FLinearColor::White);
        Label({466, 164}, FString::Printf(TEXT("BEST   %07d"), Actor->BestScore), 16, Ink);
        Label({466, 217}, FString::Printf(TEXT("BALLS %d    SORTIES %d"), Actor->Balls, Actor->Sorties), 16, Ink);
        Label({466, 288}, bGateLit ? TEXT("SHOOT THE LAUNCH GATE") : TEXT("HIT ALL THREE BEACONS"), 15, Active);
        if (Actor->Balls == 0)
            Label({466, 338}, TEXT("GAME OVER  •  ENTER TO REPLAY"), 13, Active);
        Label({466, 452}, TEXT("HOLD SPACE TO CHARGE"), 14, Ink);
        Label({466, 482}, TEXT("RELEASE TO LAUNCH"), 14, Ink);
        Label({466, 526}, TEXT("A / D OR LEFT / RIGHT  •  FLIPPERS"), 12, Ink);
        Label({466, 573}, TEXT("ESC  •  LEAVE CABINET"), 14, Ink);
        return Layer + 3;
    }

private:
    FReply Key(const FKeyEvent& Event, bool bDown)
    {
        APinballMachineActor* Actor = Machine.Get();
        if (!Actor)
            return FReply::Unhandled();

        const FKey Button = Event.GetKey();
        if (Button == EKeys::Escape || Button == EKeys::Gamepad_FaceButton_Right)
        {
            if (bDown)
                Actor->Close();
        }
        else if (Button == EKeys::A || Button == EKeys::Left || Button == EKeys::Gamepad_LeftShoulder)
            Actor->bFlipper[0] = bDown;
        else if (Button == EKeys::D || Button == EKeys::Right || Button == EKeys::Gamepad_RightShoulder)
            Actor->bFlipper[1] = bDown;
        else if (Button == EKeys::SpaceBar || Button == EKeys::Gamepad_FaceButton_Bottom)
        {
            if (bDown)
                Actor->bCharging = !Actor->bInPlay && Actor->Balls > 0;
            else if (Actor->bCharging)
                Actor->Launch();
        }
        else if ((Button == EKeys::Enter || Button == EKeys::Gamepad_FaceButton_Top) && Actor->Balls == 0)
        {
            if (bDown)
                Actor->StartGame();
        }
        else
            return FReply::Unhandled();
        return FReply::Handled();
    }

    TWeakObjectPtr<APinballMachineActor> Machine;
};

APinballMachineActor::APinballMachineActor()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("CabinetOrigin"));
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    ResetBall();
}

bool APinballMachineActor::Open(APlayerController* Player)
{
    ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
    if (!Local || !Local->ViewportClient || Screen.IsValid())
        return false;

    Controller = Player;
    Viewport = Local->ViewportClient;
    bPreviousCursor = Player->bShowMouseCursor;
    Screen = SNew(SOrionPinballPlayfield, this);
    Viewport->AddViewportWidgetContent(Screen.ToSharedRef(), 1100);
    FInputModeUIOnly Mode;
    Mode.SetWidgetToFocus(Screen);
    Player->SetInputMode(Mode);
    Player->bShowMouseCursor = false;
    SetActorTickEnabled(true);
    return true;
}

void APinballMachineActor::Close()
{
    TSharedPtr<SWidget> Closing = MoveTemp(Screen);
    if (!Closing)
        return;
    SetActorTickEnabled(false);
    if (UGameViewportClient* Client = Viewport.Get())
        Client->RemoveViewportWidgetContent(Closing.ToSharedRef());
    if (APlayerController* Player = Controller.Get())
    {
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor = bPreviousCursor;
    }
    Controller.Reset();
    Viewport.Reset();
    bFlipper[0] = bFlipper[1] = bCharging = false;
    Charge = Accumulator = 0;
}

void APinballMachineActor::EndPlay(const EEndPlayReason::Type Reason)
{
    Close();
    Super::EndPlay(Reason);
}

void APinballMachineActor::StartGame()
{
    Score = Sorties = 0;
    Balls = 3;
    for (bool& Hit : bTargetHit)
        Hit = false;
    ResetBall();
}

void APinballMachineActor::ResetBall()
{
    Ball = Plunger;
    Velocity = FVector2D::ZeroVector;
    bInPlay = bCharging = bEnteredField = false;
    Charge = 0;
}

void APinballMachineActor::Launch()
{
    Velocity = {0, -FMath::Lerp(890., 1500., Charge)};
    bInPlay = true;
    bCharging = false;
}

FVector2D APinballMachineActor::FlipperTip(int32 Side) const
{
    const double Angle = FMath::Lerp(.32, -.58, FlipperTravel[Side]);
    const double Direction = Side == 0 ? 1. : -1.;
    return Pivots[Side] + 65. * FVector2D(Direction * FMath::Cos(Angle), FMath::Sin(Angle));
}

void APinballMachineActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    Accumulator += FMath::Min(static_cast<double>(DeltaSeconds), .05);
    while (Accumulator >= StepSeconds)
    {
        Step(StepSeconds);
        Accumulator -= StepSeconds;
    }
    if (Screen.IsValid())
        Screen->Invalidate(EInvalidateWidgetReason::Paint);
}

void APinballMachineActor::HitTarget(int32 Index)
{
    if (!bTargetHit[Index])
    {
        bTargetHit[Index] = true;
        Score += 500;
    }
    else
        Score += 60;
}

void APinballMachineActor::Step(double Dt)
{
    for (int32 Side = 0; Side < 2; ++Side)
        FlipperTravel[Side] = FMath::FInterpConstantTo(FlipperTravel[Side], bFlipper[Side] ? 1. : 0., Dt, 18.);
    if (bCharging)
        Charge = FMath::Min(Charge + Dt * 1.3, 1.);
    if (!bInPlay)
        return;

    Velocity.Y += 720. * Dt;
    Velocity *= FMath::Pow(.985, Dt);
    if (Velocity.SizeSquared() > FMath::Square(1600.))
        Velocity = Velocity.GetSafeNormal() * 1600.;
    Ball += Velocity * Dt;
    // The guide bends the ball out of the plunger lane and into the upper playfield.
    if (!bEnteredField && Ball.Y <= 118. && Ball.X > 364. && Velocity.Y < 0. && Velocity.X >= 0.)
    {
        Velocity.X = -515. - 570. * Charge;
        Velocity.Y *= .46;
    }
    for (const auto& Rail : Rails)
        Deflect(Ball, Velocity, NearestOnRail(Ball, Rail.Start, Rail.End), PinballBallRadius + 2., .84);
    for (int32 I = 0; I < UE_ARRAY_COUNT(Targets); ++I)
        if (Deflect(Ball, Velocity, Targets[I], PinballBallRadius + 22., 1.12))
            HitTarget(I);
    for (const FVector2D Kicker : Kickers)
        if (Deflect(Ball, Velocity, Kicker, PinballBallRadius + 19., 1.18))
        {
            Velocity += (Ball - Kicker).GetSafeNormal() * 210.;
            Score += 160;
        }
    for (int32 Side = 0; Side < 2; ++Side)
    {
        FVector2D Contact = NearestOnRail(Ball, Pivots[Side], FlipperTip(Side));
        if (Deflect(Ball, Velocity, Contact, PinballBallRadius + 7., .82) && bFlipper[Side])
        {
            Velocity.Y = FMath::Min(Velocity.Y - 580., -620.);
            Velocity.X += Side == 0 ? 125. : -125.;
        }
    }

    const bool bGateLit = bTargetHit[0] && bTargetHit[1] && bTargetHit[2];
    if (bGateLit && bEnteredField && FVector2D::DistSquared(Ball, LaunchGate) < FMath::Square(26.))
    {
        Score += 3000 + Sorties * 750;
        ++Sorties;
        for (bool& Hit : bTargetHit)
            Hit = false;
    }
    if (Ball.X < 350.)
        bEnteredField = true;
    if (Ball.Y > FieldSize.Y + 20.)
    {
        if (bEnteredField)
            --Balls;
        ResetBall();
    }
    BestScore = FMath::Max(BestScore, Score);
}
