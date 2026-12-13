#include "OrionLiftActor.h"
#include "../StarshatterWarsCharacter.h"

#include "Components/StaticMeshComponent.h"
#include "Components/InputComponent.h"
#include "Components/TextRenderComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Brushes/SlateColorBrush.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

UOrionLiftControlWidget::UOrionLiftControlWidget()
{
    SetWidgetSpace(EWidgetSpace::World);
    SetBlendMode(EWidgetBlendMode::Opaque);
    SetTintColorAndOpacity(FLinearColor(12.f, 12.f, 12.f, 1.f));
    SetDrawSize(FVector2D(520, 180));
    SetTickWhenOffscreen(false);
    SetManuallyRedraw(true);
    SetTickMode(ETickMode::Disabled);
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
}

void UOrionLiftPanelPointer::ClickAt(const FHitResult& Hit)
{
    SetCustomHitResult(Hit);
    SimulatePointerMovement();
    PressPointerKey(EKeys::LeftMouseButton);
    ReleasePointerKey(EKeys::LeftMouseButton);
    SetCustomHitResult(FHitResult());
    SimulatePointerMovement();
}

void AOrionLiftActor::BeginPlay()
{
    for (int32 Index = 1; Index < Stops.Num() - 1; ++Index)
    {
        auto* Gate = NewObject<UStaticMeshComponent>(this);
        Gate->SetupAttachment(GetRootComponent());
        Gate->SetMobility(EComponentMobility::Movable);
        Gate->SetStaticMesh(LowerGate->GetStaticMesh());
        Gate->SetMaterial(0, LowerGate->GetMaterial(0));
        Gate->SetRelativeLocation(FVector(200.0, 0.0, Stops[Index].Height + 138.0));
        Gate->SetRelativeScale3D(FVector(.10, 3.4, 2.55));
        Gate->SetCollisionResponseToAllChannels(ECR_Block);
        Gate->RegisterComponent();
        IntermediateGates.Add(Gate);

    }
    for (const FOrionLiftStop& Stop : Stops)
    {
        AddControlPanel(GetRootComponent(), FVector(208, 0, Stop.Height + 286), FVector2D(305, 34));
        BoardingSigns.Add(AddLabel(GetRootComponent(), FVector(215, 0, Stop.Height + 286),
                                  FRotator::ZeroRotator, FText::GetEmpty(), 14.f));
    }
    Super::BeginPlay();
    if (!Stops.IsEmpty())
    {
        LowerCallLabel->SetVisibility(false);
        UpperCallLabel->SetVisibility(false);
        InstallDeckPanel();
        GetWorldTimerManager().SetTimer(PanelInputTimer, this, &AOrionLiftActor::RefreshPanelInput, .15f, true);
    }
}

UTextRenderComponent* AOrionLiftActor::AddLabel(USceneComponent* Parent, FVector Position, FRotator Rotation,
                             const FText& Caption, float Size)
{
    auto* Label = NewObject<UTextRenderComponent>(this);
    Label->SetupAttachment(Parent);
    Label->SetAbsolute(false, false, true);
    Label->SetRelativeLocation(Position);
    Label->SetRelativeRotation(Rotation);
    Label->SetText(Caption);
    Label->SetWorldSize(Size);
    Label->SetHorizontalAlignment(EHTA_Center);
    Label->SetVerticalAlignment(EVRTA_TextCenter);
    Label->SetTextRenderColor(FColor(144, 221, 255));
    Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Label->SetCastShadow(false);
    Label->RegisterComponent();
    return Label;
}

bool AOrionLiftActor::CallFromLanding(const ACharacter& Character, bool bExecute)
{
    if (Stops.IsEmpty())
        return Super::CallFromLanding(Character, bExecute);

    if (IsCabPassenger(&Character))
        return false;

    const FVector Local = GetActorTransform().InverseTransformPosition(Character.GetActorLocation());
    if (Local.X < 200 || Local.X > 470 || FMath::Abs(Local.Y) > 170)
        return false;

    const int32 RequestedIndex = Stops.IndexOfByPredicate([&Local](const FOrionLiftStop& Stop)
    {
        return FMath::Abs(Local.Z - Stop.Height - 110) <= 110;
    });
    if (RequestedIndex == INDEX_NONE)
        return false;
    if (bExecute && IsIdle() && DestinationIndex != RequestedIndex)
        MoveToDeck(RequestedIndex);
    return true;
}

bool AOrionLiftActor::SelectDeck(const ACharacter* Passenger, int32 Deck)
{
    if (!IsCabPassenger(Passenger) || !IsIdle())
        return false;

    const int32 Index = Stops.IndexOfByPredicate([Deck](const FOrionLiftStop& Stop) { return Stop.Deck == Deck; });
    if (Index == INDEX_NONE || Index == DestinationIndex)
        return false;

    MoveToDeck(Index);
    return true;
}

void AOrionLiftActor::MoveToDeck(int32 Index)
{
    DestinationIndex = Index;
    MoveTo(false);
    if (DeckPanel)
        DeckPanel->RequestRenderUpdate();
}

void AOrionLiftActor::Tick(float DeltaSeconds)
{
    const bool bWasIdle = IsIdle();
    Super::Tick(DeltaSeconds);
    if (!bWasIdle && IsIdle() && DeckPanel)
        DeckPanel->RequestRenderUpdate();
}

void AOrionLiftActor::InstallDeckPanel()
{
    static const FButtonStyle DeckButtonStyle = FButtonStyle()
        .SetNormal(FSlateColorBrush(FLinearColor(.035f, .11f, .19f)))
        .SetHovered(FSlateColorBrush(FLinearColor(.075f, .23f, .38f)))
        .SetPressed(FSlateColorBrush(FLinearColor(.055f, .17f, .28f)));
    const FLinearColor ReadoutColor(.72f, .87f, 1.f);
    const FText LiftName = CabinName.IsEmpty() ? INVTEXT("BRIDGE LIFT") : CabinName;
    DeckPanel = NewObject<UOrionLiftControlWidget>(this, TEXT("CabinDeckControls"));
    auto* Display = DeckPanel.Get();
    Display->SetupAttachment(Platform);
    Display->SetAbsolute(false, false, true);
    Display->SetRelativeLocation(FVector(0, 137, 156) / Platform->GetRelativeScale3D());
    Display->SetRelativeRotation(FRotator(0, -90, 0));
    Display->SetWorldScale3D(FVector(.24));
    Display->RegisterComponent();

    PanelPointer = NewObject<UOrionLiftPanelPointer>(this);
    PanelPointer->InteractionSource = EWidgetInteractionSource::Custom;
    PanelPointer->VirtualUserIndex = 8;
    PanelPointer->SetupAttachment(DeckPanel);
    PanelPointer->RegisterComponent();
    PanelPointer->SetComponentTickEnabled(false);

    PanelInput = NewObject<UInputComponent>(this, TEXT("LiftPanelInput"));
    PanelInput->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AOrionLiftActor::ClickDeckPanel);

    const int32 Columns = FMath::Min(Stops.Num(), 5);
    auto Buttons = SNew(SUniformGridPanel).SlotPadding(FMargin(4))
        .MinDesiredSlotWidth(480.f / Columns).MinDesiredSlotHeight(52.f);
    for (int32 Index = 0; Index < Stops.Num(); ++Index)
    {
        Buttons->AddSlot(Index % Columns, Index / Columns)
        [
            SNew(SButton)
            .ButtonStyle(&DeckButtonStyle)
            .IsFocusable(false)
            .HAlign(HAlign_Center)
            .VAlign(VAlign_Center)
            .OnClicked_Lambda([this, Index]()
            {
                RequestAimedDeck(Stops[Index].Deck);
                return FReply::Handled();
            })
            [
                SNew(STextBlock)
                .Text(FText::AsNumber(Stops[Index].Deck))
                .Font(FCoreStyle::GetDefaultFontStyle("Bold", 24))
                .ColorAndOpacity_Lambda([this, Index]()
                {
                    return FSlateColor(Index == DestinationIndex
                        ? FLinearColor(.42f, 1.f, .75f) : FLinearColor::White);
                })
            ]
        ];
    }

    Display->SetSlateWidget(
        SNew(SBorder).Padding(12.f).BorderBackgroundColor(FLinearColor(.008f, .02f, .033f))
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(5.f, 3.f, 5.f, 7.f)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().FillWidth(1.f)
                [SNew(STextBlock).Text(LiftName).ColorAndOpacity(ReadoutColor)]
                + SHorizontalBox::Slot().AutoWidth()
                [
                    SNew(STextBlock).ColorAndOpacity(ReadoutColor)
                    .Text_Lambda([this]()
                    {
                        return FText::Format(IsIdle() ? INVTEXT("AT DECK {0}") : INVTEXT("TO DECK {0}"),
                            FText::AsNumber(Stops[DestinationIndex].Deck));
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
            [Buttons]
        ]);
    Display->RequestRenderUpdate();
}

bool AOrionLiftActor::IsCabPassenger(const ACharacter* Character) const
{
    const UPrimitiveComponent* Base = Character ? Cast<UPrimitiveComponent>(Character->GetMovementBaseObject()) : nullptr;
    if (!Base)
        return false;
    if (Base == Platform)
        return true;

    // A fitted cab can have a separate walkable floor attached to the platform.
    const FVector Position = GetActorTransform().InverseTransformPosition(Character->GetActorLocation());
    const double Height = Position.Z - Platform->GetRelativeLocation().Z;
    return Base->IsAttachedTo(Platform) && FMath::Abs(Position.X) < 200
        && FMath::Abs(Position.Y) < 170 && Height > 0 && Height < 240;
}

void AOrionLiftActor::ClickDeckPanel()
{
    if (auto* Player = PanelPlayer.Get())
    {
        FVector Origin, Direction;
        if (Player->DeprojectMousePositionToWorld(Origin, Direction))
            PressDeckPanelAlongRay(*Player, Origin, Direction);
    }
}

bool AOrionLiftActor::TryPressAimedDeck(APlayerController& Player, bool bExecute)
{
    FVector Origin;
    FRotator Rotation;
    Player.GetPlayerViewPoint(Origin, Rotation);
    return PressDeckPanelAlongRay(Player, Origin, Rotation.Vector(), bExecute);
}

bool AOrionLiftActor::PressDeckPanelAlongRay(
    APlayerController& Player, const FVector& Origin, const FVector& Direction, bool bExecute)
{
    if (PanelPlayer.Get() != &Player || !DeckPanel || !PanelPointer || !IsIdle() ||
        !IsCabPassenger(Cast<ACharacter>(Player.GetPawn())))
        return false;

    // Hit the cab's own panel even when the chase camera is behind cabin trim.
    const FVector Normal = DeckPanel->GetForwardVector();
    const double Facing = FVector::DotProduct(Normal, Direction);
    if (Facing >= -UE_SMALL_NUMBER)
        return false;
    const double Distance = FVector::DotProduct(DeckPanel->GetComponentLocation() - Origin, Normal) / Facing;
    if (Distance <= 0)
        return false;
    const FVector Point = Origin + Direction * Distance;
    FVector2D Pixel;
    DeckPanel->GetLocalHitLocation(Point, Pixel);
    const FVector2D Size = DeckPanel->GetDrawSize();
    if (Pixel.X < 0 || Pixel.Y < 0 || Pixel.X >= Size.X || Pixel.Y >= Size.Y)
        return false;

    if (!bExecute)
        return true;

    FHitResult Hit(this, DeckPanel, Point, Normal);
    Hit.bBlockingHit = true;
    TGuardValue<TOptional<FVector>> ClickPoint(ClickedPanelPoint, TOptional<FVector>(Point));
    PanelPointer->ClickAt(Hit);
    return true;
}

void AOrionLiftActor::RequestAimedDeck(int32 Deck)
{
    ACharacter* Passenger = PanelPlayer.IsValid() ? Cast<ACharacter>(PanelPlayer->GetPawn()) : nullptr;
    if (!IsCabPassenger(Passenger) || !IsIdle() || GetWorldTimerManager().IsTimerActive(DeckContactTimer))
        return;

    auto* Pilot = Cast<AStarshatterWarsCharacter>(Passenger);
    if (!Pilot || !Pilot->HasOrionPilotBody())
    {
        SelectDeck(Passenger, Deck);
        return;
    }

    if (!ClickedPanelPoint.IsSet() || !Pilot->PlayOrionPanelReachAt(ClickedPanelPoint.GetValue()))
        return;

    ReachingPilot = Pilot;
    ContactPoint = ClickedPanelPoint.GetValue();
    ContactDeck = Deck;
    ContactDeadline = GetWorld()->GetTimeSeconds() + 1.15;
    GetWorldTimerManager().SetTimer(DeckContactTimer, this, &AOrionLiftActor::CheckDeckContact, .02f, true);
}

void AOrionLiftActor::CheckDeckContact()
{
    auto* Pilot = ReachingPilot.Get();
    if (Pilot && IsCabPassenger(Pilot) && IsIdle() && GetWorld()->GetTimeSeconds() <= ContactDeadline)
    {
        if (!Pilot->HasOrionPanelContact(ContactPoint))
            return;
        SelectDeck(Pilot, ContactDeck);
    }
    GetWorldTimerManager().ClearTimer(DeckContactTimer);
    ReachingPilot.Reset();
}

void AOrionLiftActor::RefreshPanelInput()
{
    auto* Player = GetWorld()->GetFirstPlayerController();
    const auto* Passenger = Player ? Cast<ACharacter>(Player->GetPawn()) : nullptr;
    if (!IsCabPassenger(Passenger))
    {
        ReleasePanelInput();
        return;
    }
    if (PanelPlayer.Get() == Player)
        return;

    PanelPlayer = Player;
    Player->PushInputComponent(PanelInput);
    bPreviousCursor = Player->bShowMouseCursor;
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Player->SetInputMode(Mode);
    Player->bShowMouseCursor = true;
}

void AOrionLiftActor::ReleasePanelInput()
{
    if (auto* Player = PanelPlayer.Get())
    {
        Player->PopInputComponent(PanelInput);
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor = bPreviousCursor;
    }
    PanelPlayer.Reset();
}

void AOrionLiftActor::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(PanelInputTimer);
    GetWorldTimerManager().ClearTimer(DeckContactTimer);
    ReleasePanelInput();
    Super::EndPlay(Reason);
}

float AOrionLiftActor::GetDestinationHeight() const
{
    return Stops.IsValidIndex(DestinationIndex) ? Stops[DestinationIndex].Height
                                                : Super::GetDestinationHeight();
}

void AOrionLiftActor::UpdateLandingGates()
{
    if (Stops.IsEmpty())
    {
        Super::UpdateLandingGates();
        return;
    }

    const auto UpdateGate = [this](UStaticMeshComponent& Gate, int32 Index)
    {
        const bool bDocked = !IsTraveling() && FMath::IsNearlyEqual(Platform->GetRelativeLocation().Z,
                                                 Stops[Index].Height, .01);
        Gate.SetVisibility(!bDocked);
        Gate.SetCollisionEnabled(bDocked ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
    };
    UpdateGate(*LowerGate, 0);
    for (int32 Index = 0; Index < IntermediateGates.Num(); ++Index)
        UpdateGate(*IntermediateGates[Index], Index + 1);
    UpdateGate(*UpperGate, Stops.Num() - 1);
    for (int32 Index = 0; Index < BoardingSigns.Num(); ++Index)
    {
        const bool bHere = !IsTraveling() && FMath::IsNearlyEqual(
            Platform->GetRelativeLocation().Z, Stops[Index].Height, .01);
        BoardingSigns[Index]->SetText(bHere ? INVTEXT("LIFT HERE  /  STEP INSIDE")
            : IsTraveling() ? INVTEXT("LIFT IN TRANSIT") : FText::GetEmpty());
    }
}
