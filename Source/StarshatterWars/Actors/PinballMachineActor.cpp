#include "PinballMachineActor.h"

#include "Engine/GameViewportClient.h"
#include "Components/SceneComponent.h"
#include "Components/WidgetComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Camera/CameraTypes.h"
#include "Engine/World.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Texture2D.h"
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

    void Construct(const FArguments&, APinballMachineActor* Actor, bool bOnTable)
    {
        Machine = Actor;
        bSurface = bOnTable;
        Board.SetResourceObject(Actor->ActiveBoard.Get());
        Board.DrawAs = ESlateBrushDrawType::Image;
    }
    FVector2D ComputeDesiredSize(float) const override { return bSurface ? FVector2D(420, 1000) : FVector2D(780, 660); }
    bool SupportsKeyboardFocus() const override { return !bSurface; }
    void OnFocusLost(const FFocusEvent&) override
    {
        if (bSurface) return;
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
        if (!Actor || (!bSurface && !Actor->bZoomed))
            return Layer;

        const auto& Style = FCoreStyle::Get();
        const FSlateBrush* White = Style.GetBrush("WhiteBrush");
        const FVector2D Size = Geometry.GetLocalSize();
        const FVector2D Design = ComputeDesiredSize(1.f);
        const double Scale = FMath::Min(Size.X / Design.X, Size.Y / Design.Y);
        const FVector2D Offset = (Size - Design * Scale) * .5;
        const FVector2D FieldOffset = bSurface ? FVector2D(0, 182) : FVector2D(20, 20);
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
        FSlateDrawElement::MakeBox(Output, Layer + 1, At({0, 0}, Design), White, ESlateDrawEffect::None, FLinearColor(.028f, .062f, .094f));
        FSlateDrawElement::MakeBox(Output, Layer + 1, At(FieldOffset, FieldSize), White, ESlateDrawEffect::None, FLinearColor(.016f, .12f, .15f));
        if (Actor->ActiveBoard)
            FSlateDrawElement::MakeBox(Output, Layer + 1, At(FieldOffset, FieldSize), &Board,
                ESlateDrawEffect::None, FLinearColor::White);
        const FLinearColor Shadow(.003f,.009f,.025f);
        for (const auto& Rail : Rails)
        {
            Line({FVector2f(Rail.Start), FVector2f(Rail.End)}, Shadow, 7.f);
            Line({FVector2f(Rail.Start), FVector2f(Rail.End)}, Ink, 2.5f);
        }
        for (int32 I = 0; I < UE_ARRAY_COUNT(Targets); ++I)
        {
            Ring(Targets[I], 22, Shadow, 10.f);
            Ring(Targets[I], 22, Actor->bTargetHit[I] ? Ink : Active, 4.f);
            Ring(Targets[I], 14, Actor->bTargetHit[I] ? Ink : Active, 2.f);
        }
        for (FVector2D Kicker : Kickers)
        {
            Ring(Kicker,19,Shadow,9.f);
            Ring(Kicker,19,Ink,3.f);
        }
        const bool bGateLit = Actor->bTargetHit[0] && Actor->bTargetHit[1] && Actor->bTargetHit[2];
        Ring(LaunchGate,26,Shadow,9.f);
        Ring(LaunchGate, 26, bGateLit ? Active : Ink * .56f, 4.f);
        for (int32 Side = 0; Side < 2; ++Side)
            Line({FVector2f(Pivots[Side]), FVector2f(Actor->FlipperTip(Side))}, Active, 10.f);
        if (Actor->Balls > 0)
        {
            Ring(Actor->Ball, PinballBallRadius, Shadow, 5.f);
            Ring(Actor->Ball, 3.5, FLinearColor::White, 7.f);
        }
        if (Actor->bCharging)
            Line({{388.f, 600.f}, {388.f, 600.f - static_cast<float>(Actor->Charge) * 38.f}}, Active, 6.f);

        if (bSurface)
        {
            Label({30, 20}, TEXT("QUANTUM DRIVE"), 27, Ink);
            Label({30, 74}, FString::Printf(TEXT("%07d    BALLS %d"), Actor->Score, Actor->Balls), 20, FLinearColor::White);
            Label({30, 126}, Actor->Balls == 0 ? TEXT("GAME OVER    F2 REPLAY") :
                (Actor->bPaused ? TEXT("PAUSED    F3 RESUME") : Actor->bTilted ? TEXT("TILT") :
                 Actor->NudgeHeat > 1. ? TEXT("TILT WARNING") :
                 bGateLit ? TEXT("SHOOT THE LAUNCH GATE") : TEXT("HIT ALL THREE BEACONS")), 16, Active);
            Label({30, 798}, Actor->BallStatus(), 13, Active);
            Label({30, 822}, TEXT("SPACE   HOLD TO LAUNCH"), 16, Ink);
            Label({30, 862}, TEXT("Z   /      FLIPPERS"), 16, Ink);
            Label({30, 902}, TEXT("X   .   UP      NUDGE"), 16, Ink);
            Label({30, 942}, TEXT("TAB   ZOOM      ESC   EXIT"), 16, Active);
            return Layer + 3;
        }
        Label({464, 48}, TEXT("QUANTUM DRIVE"), 23, Ink);
        Label({466, 119}, FString::Printf(TEXT("SCORE  %07d"), Actor->Score), 21, FLinearColor::White);
        Label({466, 164}, FString::Printf(TEXT("BEST   %07d"), Actor->BestScore), 16, Ink);
        Label({466, 217}, FString::Printf(TEXT("BALLS %d    SORTIES %d"), Actor->Balls, Actor->Sorties), 16, Ink);
        Label({466, 288}, bGateLit ? TEXT("SHOOT THE LAUNCH GATE") : TEXT("HIT ALL THREE BEACONS"), 15, Active);
        if (Actor->Balls == 0)
            Label({466, 338}, TEXT("GAME OVER  •  ENTER TO REPLAY"), 13, Active);
        Label({466, 251}, Actor->BallStatus(), 13, Ink);
        if (Actor->Balls>0 && !Actor->bAce)
            Label({466, 320}, FString::Printf(TEXT("ACE RUN   %d / 6"),Actor->CleanSorties), 13, Ink);
        Label({466, 409}, Actor->bExtraBall ? TEXT("EXTRA BALL EARNED") : TEXT("3 SORTIES   /   EXTRA BALL"), 13, Active);
        Label({466, 452}, TEXT("HOLD SPACE TO CHARGE"), 14, Ink);
        Label({466, 482}, TEXT("RELEASE TO LAUNCH"), 14, Ink);
        Label({466, 526}, TEXT("Z / SLASH   OR   A / D    FLIPPERS"), 12, Ink);
        Label({466, 550}, TEXT("X   .   UP    NUDGE      F3   PAUSE"), 12, Ink);
        if (Actor->Balls > 0 && (Actor->bTilted || Actor->bPaused || Actor->NudgeHeat > 1.))
            Label({466, 365}, Actor->bPaused ? TEXT("PAUSED") :
                (Actor->bTilted ? TEXT("TILT") : TEXT("TILT WARNING")), 17, Active);
        Label({466, 610}, TEXT("TAB   TABLE VIEW"), 13, Ink);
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
        else if (Button == EKeys::Tab || Button == EKeys::Gamepad_FaceButton_Left)
        {
            if (bDown && !Event.IsRepeat())
                Actor->ToggleZoom();
        }
        else if (Button == EKeys::F2)
        {
            if (bDown && !Event.IsRepeat())
                Actor->StartGame();
        }
        else if (Button == EKeys::F3)
        {
            if (bDown && !Event.IsRepeat() && Actor->Balls > 0)
            {
                Actor->bPaused = !Actor->bPaused;
                Actor->bFlipper[0] = Actor->bFlipper[1] = Actor->bCharging = false;
                Actor->Charge = 0.;
            }
        }
        else if (Actor->bPaused || Actor->bTilted)
            return FReply::Handled();
        else if (Button == EKeys::X || Button == EKeys::Period || Button == EKeys::Up)
        {
            if (bDown && !Event.IsRepeat())
                Actor->Nudge(Button == EKeys::Up ? FVector2D(0.,-135.) :
                    FVector2D(Button == EKeys::X ? 105. : -105.,0.));
        }
        else if (Button == EKeys::Z || Button == EKeys::A || Button == EKeys::Left || Button == EKeys::Gamepad_LeftShoulder)
            Actor->bFlipper[0] = bDown;
        else if (Button == EKeys::Slash || Button == EKeys::D || Button == EKeys::Right || Button == EKeys::Gamepad_RightShoulder)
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

    bool bSurface = false;
    FSlateBrush Board;
    TWeakObjectPtr<APinballMachineActor> Machine;
};

APinballMachineActor::APinballMachineActor()
{
    BoardTexture = TSoftObjectPtr<UTexture2D>(FSoftObjectPath(TEXT(
        "/Game/ThirdPerson/OrionRecreation/T_QuantumDriveBoard.T_QuantumDriveBoard")));
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("CabinetOrigin"));
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    ResetBall();
}

bool APinballMachineActor::SelectTable(APlayerController& Player)
{
    FVector View;
    FRotator Facing;
    Player.GetPlayerViewPoint(View, Facing);
    FHitResult Hit;
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(QuantumDrive), false, Player.GetPawn());
    if (!GetWorld()->LineTraceSingleByChannel(Hit, View, View + Facing.Vector() * 550., ECC_Visibility, Params))
        return false;
    auto* Component = Cast<UStaticMeshComponent>(Hit.GetComponent());
    if (!Component || !Component->GetStaticMesh() ||
        Component->GetStaticMesh()->GetFName() != TEXT("SM_Pinball_Machine"))
        return false;

    // Orion batches identical furnishings. The actor origin is the whole lounge.
    FTransform Cabinet = Component->GetComponentTransform();
    if (auto* Instances = Cast<UInstancedStaticMeshComponent>(Component))
        if (!Instances->GetInstanceTransform(Hit.Item, Cabinet, true))
            return false;
    MountPlayfield(Cabinet);
    AttachToComponent(Component, FAttachmentTransformRules::KeepWorldTransform);
    return true;
}

void APinballMachineActor::MountPlayfield(const FTransform& Transform)
{
    SetActorTransform(Transform);
    // Glass endpoints in SM_Pinball_Machine local centimetres.
    const FVector Front(68.45, 0., 88.64);
    const FVector Back(-59.39, 0., 106.02);
    const FVector Slope = Back - Front;
    TableScreen = NewObject<UWidgetComponent>(this);
    TableScreen->SetupAttachment(RootComponent);
    TableScreen->SetRelativeLocation((Front + Back) * .5 + FVector(0., 0., .65));
    TableScreen->SetRelativeRotation(FRotator(FMath::RadiansToDegrees(FMath::Atan2(-Slope.X, Slope.Z)), 0., 0.));
    TableScreen->SetDrawSize(FVector2D(840., 2000.));
    TableScreen->SetRelativeScale3D(FVector(1., 52.4 / 840., (Slope.Size() - 1.) / 2000.));
    TableScreen->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    TableScreen->SetGenerateOverlapEvents(false);
    TableScreen->SetCastShadow(false);
    TableScreen->SetWindowFocusable(false);
    TableScreen->SetSlateWidget(SNew(SOrionPinballPlayfield, this, true));
    TableScreen->RegisterComponent();
    TableScreen->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void APinballMachineActor::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
    const FTransform Table = GetActorTransform();
    const FVector Focus = Table.TransformPosition(FVector(5., 0., 97.));
    OutResult.Location = Table.TransformPosition(FVector(81., 0., 255.));
    OutResult.Rotation = FRotationMatrix::MakeFromXZ(Focus - OutResult.Location, Table.GetUnitAxis(EAxis::Z)).Rotator();
    int32 Width = 0, Height = 0;
    if (Controller.IsValid())
        Controller->GetViewportSize(Width, Height);
    const double Aspect = Height > 0 ? double(Width) / Height : 16. / 9.;
    OutResult.FOV = FMath::RadiansToDegrees(2. * FMath::Atan(.444 * Aspect));
    OutResult.bConstrainAspectRatio = false;
}

void APinballMachineActor::ToggleZoom()
{
    if (!TableScreen)
        return;
    bZoomed = !bZoomed;
    TableScreen->SetVisibility(!bZoomed);
    TableScreen->SetComponentTickEnabled(!bZoomed);
    if (Screen.IsValid())
        Screen->Invalidate(EInvalidateWidgetReason::Paint);
}

bool APinballMachineActor::Open(APlayerController* Player)
{
    ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
    if (!Local || !Local->ViewportClient || Screen.IsValid())
        return false;

    Controller = Player;
    Viewport = Local->ViewportClient;
    bPreviousCursor = Player->bShowMouseCursor;
    ActiveBoard = BoardTexture.LoadSynchronous();
    PreviousView = Player->GetViewTarget();
    bZoomed = !SelectTable(*Player);
    if (!bZoomed)
        Player->SetViewTarget(this);
    Screen = SNew(SOrionPinballPlayfield, this, false);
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
        if (Player->GetViewTarget() == this)
            Player->SetViewTarget(PreviousView.IsValid() ? PreviousView.Get() : Player->GetPawn());
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor = bPreviousCursor;
    }
    PreviousView.Reset();
    if (TableScreen)
    {
        TableScreen->SetSlateWidget(nullptr);
        TableScreen->DestroyComponent();
        TableScreen = nullptr;
        DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    }
    ActiveBoard = nullptr;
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
    bPaused = bFlipper[0] = bFlipper[1] = false;
    FlipperTravel[0] = FlipperTravel[1] = Accumulator = 0.;
    Score = Sorties = Bonus = LastBonus = 0;
    Multiplier=1;
    bSaved=bExtraBall=bAce=false;
    CleanSorties=0;
    AceSeconds=0.;
    Balls = 3;
    for (bool& Hit : bTargetHit)
        Hit = false;
    ResetBall();
}

void APinballMachineActor::ResetBall()
{
    bTilted = false;
    SaveSeconds=SkillSeconds=0.;
    NudgeHeat = 0.;
    Ball = Plunger;
    Velocity = FVector2D::ZeroVector;
    bInPlay = bCharging = bEnteredField = false;
    Charge = 0;
}

void APinballMachineActor::Nudge(FVector2D Impulse)
{
    if (!bEnteredField || !bInPlay || bTilted || bPaused)
        return;
    NudgeHeat += 1.;
    if (NudgeHeat > 2.25)
    {
        bTilted = true;
        SaveSeconds=SkillSeconds=0.;
        Bonus=0;
        Multiplier=1;
        bFlipper[0] = bFlipper[1] = false;
        return;
    }
    Velocity += Impulse;
}

void APinballMachineActor::Launch()
{
    if (bInPlay || Balls<=0 || bPaused) return;
    LastBonus=0;
    Velocity = {0, -FMath::Lerp(890., 1500., Charge)};
    bInPlay = true;
    bCharging = false;
}

FVector2D APinballMachineActor::FlipperTip(int32 Side) const
{
    const double Angle = FMath::Lerp(.32, -.58, FlipperTravel[Side]);
    const double Direction = Side == 0 ? 1. : -1.;
    return Pivots[Side] + 51. * FVector2D(Direction * FMath::Cos(Angle), FMath::Sin(Angle));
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
    if (bZoomed && Screen.IsValid())
        Screen->Invalidate(EInvalidateWidgetReason::Paint);
    else if (TableScreen && TableScreen->GetSlateWidget().IsValid())
        TableScreen->GetSlateWidget()->Invalidate(EInvalidateWidgetReason::Paint);
}

void APinballMachineActor::HitTarget(int32 Index)
{
    if (bTilted) return;
    if (SkillSeconds>0. && Index==1)
    {
        Score+=2500;
        Bonus+=500;
    }
    SkillSeconds=0.;
    if (!bTargetHit[Index])
    {
        bTargetHit[Index] = true;
        Score += 500;
        Bonus += 100;
        if (CleanSorties==5 && !bAce && bTargetHit[0] && bTargetHit[1] && bTargetHit[2])
            AceSeconds=4.;
    }
    else
        Score += 60;
}

FString APinballMachineActor::BallStatus() const
{
    if (bAce) return TEXT("ORION ACE   +100000");
    if (AceSeconds>0.) return FString::Printf(TEXT("ACE GATE    %.1f s"),AceSeconds);
    if (!bInPlay && LastBonus) return FString::Printf(TEXT("DRAIN BONUS   +%d"),LastBonus);
    if (!bInPlay && bSaved) return TEXT("BALL SAVED   /   RELAUNCH");
    if (bTilted) return TEXT("BONUS LOST");
    if (SkillSeconds>0.) return TEXT("SKILL SHOT   /   CENTER BEACON");
    if (SaveSeconds>0.) return FString::Printf(TEXT("BALL SAVE    %.1f s"),SaveSeconds);
    return FString::Printf(TEXT("BONUS   %d x %d"),Bonus,Multiplier);
}

void APinballMachineActor::Drain()
{
    if (!bEnteredField) { ResetBall(); return; }
    if (AceSeconds>0.) for (bool& Hit:bTargetHit) Hit=false;
    CleanSorties=0;
    AceSeconds=0.;
    if (SaveSeconds>0. && !bTilted && !bSaved)
    {
        bSaved=true;
        ResetBall();
        return;
    }
    LastBonus=bTilted ? 0 : Bonus*Multiplier;
    Score+=LastBonus;
    Bonus=0;
    Multiplier=1;
    bSaved=false;
    --Balls;
    ResetBall();
}

void APinballMachineActor::Step(double Dt)
{
    if (bPaused)
        return;
    NudgeHeat = FMath::Max(0., NudgeHeat - Dt * .85);
    for (int32 Side = 0; Side < 2; ++Side)
        FlipperTravel[Side] = FMath::FInterpConstantTo(FlipperTravel[Side], bFlipper[Side] ? 1. : 0., Dt, 18.);
    if (bCharging)
        Charge = FMath::Min(Charge + Dt * 1.3, 1.);
    if (!bInPlay)
        return;

    if (AceSeconds>0. && (AceSeconds-=Dt)<=0.)
    {
        CleanSorties=0;
        AceSeconds=0.;
        for (bool& Hit:bTargetHit) Hit=false;
    }
    SaveSeconds=FMath::Max(0.,SaveSeconds-Dt);
    SkillSeconds=FMath::Max(0.,SkillSeconds-Dt);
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
            if (!bTilted) HitTarget(I);
    for (const FVector2D Kicker : Kickers)
        if (Deflect(Ball, Velocity, Kicker, PinballBallRadius + 19., 1.18))
        {
            Velocity += (Ball - Kicker).GetSafeNormal() * 210.;
            if (!bTilted) { Score += 160; Bonus+=25; }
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
    if (!bTilted && bGateLit && bEnteredField && FVector2D::DistSquared(Ball, LaunchGate) < FMath::Square(26.))
    {
        Score += 3000 + Sorties * 750;
        ++Sorties;
        ++CleanSorties;
        if (!bAce && CleanSorties==6 && AceSeconds>0.)
        {
            bAce=true;
            Score+=100000;
            AceSeconds=0.;
        }
        Multiplier=FMath::Min(5,Multiplier+1);
        if (Sorties==3 && !bExtraBall)
        {
            bExtraBall=true;
            ++Balls;
        }
        for (bool& Hit : bTargetHit)
            Hit = false;
    }
    if (!bEnteredField && Ball.X < 350.)
    {
        bEnteredField=true;
        if (!bSaved)
        {
            SaveSeconds=5.;
            SkillSeconds=2.5;
        }
    }
    if (Ball.Y > FieldSize.Y + 20.) Drain();
    BestScore = FMath::Max(BestScore, Score);
}
