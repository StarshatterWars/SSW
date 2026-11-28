#include "CarrierFlightDeckComponent.h"

#include "Engine/GameInstance.h"
#include "FlightDeck.h"
#include "FlightDeckShield.h"
#include "RecoveryBayLighting.h"
#include "Ship.h"
#include "SSWRuntimeSubsystem.h"

UCarrierFlightDeckComponent::UCarrierFlightDeckComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
}

void UCarrierFlightDeckComponent::BindFlightDeck(FlightDeck* InDeck, int32 InIndex)
{
    if (RuntimeDeck != InDeck)
        PreviousShieldPositions.Reset();
    RuntimeDeck = InDeck;
    DeckIndex = InIndex;
    UpdateRecoveryLighting();
    UpdatePassageShield();
}

void UCarrierFlightDeckComponent::SetPassageShield(AFlightDeckShield* Shield)
{
    PassageShield = Shield;
    PreviousShieldPositions.Reset();
}

void UCarrierFlightDeckComponent::UpdatePassageShield()
{
    if (!RuntimeDeck || !IsValid(PassageShield))
        return;

    const AActor* Owner = GetOwner();
    const UGameInstance* GameInstance = Owner ? Owner->GetGameInstance() : nullptr;
    const USSWRuntimeSubsystem* Runtime = GameInstance ? GameInstance->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
    if (!Runtime)
        return;

    const FTransform ShieldTransform = PassageShield->GetActorTransform();
    TMap<Ship*, FVector> CurrentPositions;
    auto Track = [&](Ship* Craft)
    {
        if (!Craft || Craft->IsDead() || CurrentPositions.Contains(Craft))
            return;
        const CLASSIFICATION Type = Craft->GetClassification();
        if (Type != CLASSIFICATION::FIGHTER && Type != CLASSIFICATION::LCA)
            return;

        const FVector Local = ShieldTransform.InverseTransformPosition(Runtime->GetVisualSpawnLocationForRuntimeShip(Craft));
        if (Local.ContainsNaN())
            return;
        if (const FVector* Previous = PreviousShieldPositions.Find(Craft))
            PassageShield->CheckPassage(*Previous, Local);
        CurrentPositions.Add(Craft, Local);
    };
    for (int32 Index = 0; Index < RuntimeDeck->NumSlots(); ++Index)
        Track(RuntimeDeck->GetShip(Index));
    if (RuntimeDeck->IsRecoveryDeck())
    {
        auto& Queue = RuntimeDeck->GetRecoveryQueue();
        for (int32 Index = 0; Index < Queue.size(); ++Index)
            if (InboundSlot* Slot = Queue.at(Index))
                Track(Slot->GetShip());
    }
    PreviousShieldPositions = MoveTemp(CurrentPositions);
}

void UCarrierFlightDeckComponent::SetRecoveryLighting(ARecoveryBayLighting* Lighting)
{
    if (RecoveryLighting != Lighting && IsValid(RecoveryLighting))
        RecoveryLighting->SetRecoveryActive(false);
    RecoveryLighting = Lighting;
    UpdateRecoveryLighting();
}

void UCarrierFlightDeckComponent::UpdateRecoveryLighting()
{
    if (!IsValid(RecoveryLighting))
    {
        AppliedRecoveryLighting.Reset();
        return;
    }

    // Accepted inbound calls and AI arrivals use the same simulation queue.
    const bool bRecoveryActive = IsRecoveryDeck() && RuntimeDeck->GetRecoveryQueue().size() > 0;
    if (AppliedRecoveryLighting.Get() != RecoveryLighting || bAppliedRecoveryActive != bRecoveryActive)
    {
        RecoveryLighting->SetRecoveryActive(bRecoveryActive);
        AppliedRecoveryLighting = RecoveryLighting.Get();
        bAppliedRecoveryActive = bRecoveryActive;
    }
}

bool UCarrierFlightDeckComponent::IsLaunchDeck() const
{
    return RuntimeDeck && RuntimeDeck->IsLaunchDeck();
}

bool UCarrierFlightDeckComponent::IsRecoveryDeck() const
{
    return RuntimeDeck && RuntimeDeck->IsRecoveryDeck();
}

int32 UCarrierFlightDeckComponent::GetSlotCount() const
{
    return RuntimeDeck ? RuntimeDeck->NumSlots() : 0;
}
