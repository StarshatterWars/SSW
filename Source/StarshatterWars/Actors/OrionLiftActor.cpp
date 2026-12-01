#include "OrionLiftActor.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    // Keep the controls inside the Living Quarters shell's recessed rear wall.
    constexpr double CabinPanelX = -145.0;
    constexpr double CabinLabelX = CabinPanelX + 7.0;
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
        AddControlPanel(Platform, FVector(CabinPanelX, 0, 179), FVector2D(262, 106));
    }

    for (int32 Index = 0; Index < Stops.Num(); ++Index)
    {
        const FVector Scale = Platform->GetRelativeScale3D();
        AddLabel(Platform, GetButtonPosition(Index) / Scale, FRotator::ZeroRotator,
                 FText::AsNumber(Stops[Index].Deck), 15.f);
    }
    if (!Stops.IsEmpty())
        AddLabel(Platform, FVector(CabinLabelX, 0, 216) / Platform->GetRelativeScale3D(),
                 FRotator::ZeroRotator, INVTEXT("[ E ] SELECT DECK"), 12.f);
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

FVector AOrionLiftActor::GetButtonPosition(int32 Index) const
{
    return FVector(CabinLabelX, -100 + (Index % 5) * 50, 179 - (Index / 5) * 31);
}

bool AOrionLiftActor::CallFromLanding(const ACharacter& Character)
{
    if (Stops.IsEmpty())
        return Super::CallFromLanding(Character);

    if (Character.GetMovementBase() == Platform)
    {
        auto* Controller = Cast<APlayerController>(Character.GetController());
        return Controller && OpenDeckPanel(*Controller);
    }

    const FVector Local = GetActorTransform().InverseTransformPosition(Character.GetActorLocation());
    if (Local.X < 200 || Local.X > 470 || FMath::Abs(Local.Y) > 170)
        return false;

    const int32 RequestedIndex = Stops.IndexOfByPredicate([&Local](const FOrionLiftStop& Stop)
    {
        return FMath::Abs(Local.Z - Stop.Height - 110) <= 110;
    });
    if (RequestedIndex == INDEX_NONE)
        return false;
    if (IsIdle() && DestinationIndex != RequestedIndex)
    {
        DestinationIndex = RequestedIndex;
        MoveTo(false);
    }
    return true;
}

bool AOrionLiftActor::OpenDeckPanel(APlayerController& Player)
{
    if (!IsIdle())
        return true;
    if (DeckPanel)
        return true;
    auto* LocalPlayer = Player.GetLocalPlayer();
    if (!LocalPlayer || !LocalPlayer->ViewportClient)
        return false;

    auto Buttons = SNew(SUniformGridPanel).SlotPadding(FMargin(5));
    for (int32 Index = 0; Index < Stops.Num(); ++Index)
    {
        Buttons->AddSlot(Index % 5, Index / 5)
        [
            SNew(SButton)
            .Text(FText::AsNumber(Stops[Index].Deck))
            .IsEnabled(Index != DestinationIndex)
            .OnClicked_Lambda([this, Index]()
            {
                const auto* Passenger = PanelPlayer.IsValid() ? Cast<ACharacter>(PanelPlayer->GetPawn()) : nullptr;
                CloseDeckPanel();
                if (Passenger && Passenger->GetMovementBase() == Platform && IsIdle())
                {
                    DestinationIndex = Index;
                    MoveTo(false);
                }
                return FReply::Handled();
            })
        ];
    }
    DeckPanel = SNew(SOverlay)
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SBorder).Padding(20.f)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(5, 0, 5, 10)
                [SNew(STextBlock).Text(INVTEXT("SELECT DECK"))]
                + SVerticalBox::Slot().AutoHeight()[Buttons]
                + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(5, 10, 5, 0)
                [
                    SNew(SButton).Text(INVTEXT("Close")).OnClicked_Lambda([this]()
                    {
                        CloseDeckPanel();
                        return FReply::Handled();
                    })
                ]
            ]
        ];
    PanelPlayer = &Player;
    bPreviousCursor = Player.bShowMouseCursor;
    LocalPlayer->ViewportClient->AddViewportWidgetForPlayer(LocalPlayer, DeckPanel.ToSharedRef(), 100);
    Player.SetIgnoreLookInput(true);
    Player.SetIgnoreMoveInput(true);
    FInputModeGameAndUI Mode;
    Mode.SetHideCursorDuringCapture(false);
    Player.SetInputMode(Mode);
    Player.bShowMouseCursor = true;
    return true;
}

void AOrionLiftActor::CloseDeckPanel()
{
    if (auto* Player = PanelPlayer.Get())
    {
        auto* LocalPlayer = Player->GetLocalPlayer();
        if (DeckPanel && LocalPlayer && LocalPlayer->ViewportClient)
            LocalPlayer->ViewportClient->RemoveViewportWidgetForPlayer(LocalPlayer, DeckPanel.ToSharedRef());
        Player->SetIgnoreLookInput(false);
        Player->SetIgnoreMoveInput(false);
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor = bPreviousCursor;
    }
    PanelPlayer.Reset();
    DeckPanel.Reset();
}

void AOrionLiftActor::EndPlay(const EEndPlayReason::Type Reason)
{
    CloseDeckPanel();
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
            : IsTraveling() ? INVTEXT("LIFT IN TRANSIT") : INVTEXT("[ E ]  CALL LIFT"));
    }
}
