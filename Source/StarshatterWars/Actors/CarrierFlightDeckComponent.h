#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "CarrierFlightDeckComponent.generated.h"

class FlightDeck;
class AFlightDeckShield;
class ARecoveryBayLighting;
class Ship;
class AShipActor;

/** One Unreal presentation component per legacy carrier FlightDeck. No simulation ownership. */
UCLASS(ClassGroup=(Starshatter, Carrier), meta=(BlueprintSpawnableComponent))
class STARSHATTERWARS_API UCarrierFlightDeckComponent : public USceneComponent
{
    GENERATED_BODY()
public:
    UCarrierFlightDeckComponent();
    void BindFlightDeck(FlightDeck* InDeck, int32 InIndex);

    UFUNCTION(BlueprintPure, Category="Carrier|Flight Deck")
    int32 GetDeckIndex() const { return DeckIndex; }
    UFUNCTION(BlueprintPure, Category="Carrier|Flight Deck")
    bool IsLaunchDeck() const;
    UFUNCTION(BlueprintPure, Category="Carrier|Flight Deck")
    bool IsRecoveryDeck() const;
    UFUNCTION(BlueprintPure, Category="Carrier|Flight Deck")
    int32 GetSlotCount() const;

    UFUNCTION(BlueprintCallable, Category="Carrier|Flight Deck")
    void SetRecoveryLighting(ARecoveryBayLighting* Lighting);

    UFUNCTION(BlueprintCallable, Category="Carrier|Flight Deck")
    void SetPassageShield(AFlightDeckShield* Shield);

    /** Raw, non-owning pointer. Only valid while the current simulation ship exists. */
    FlightDeck* GetRuntimeDeck() const { return RuntimeDeck; }
private:
    void UpdateRecoveryLighting();
    void UpdatePassageShield();

    UPROPERTY(VisibleAnywhere, Category="Carrier|Flight Deck")
    int32 DeckIndex = INDEX_NONE;

    UPROPERTY(EditInstanceOnly, Category="Carrier|Flight Deck")
    TObjectPtr<ARecoveryBayLighting> RecoveryLighting;

    UPROPERTY(EditInstanceOnly, Category="Carrier|Flight Deck")
    TObjectPtr<AFlightDeckShield> PassageShield;

    TWeakObjectPtr<ARecoveryBayLighting> AppliedRecoveryLighting;
    bool bAppliedRecoveryActive = false;
    TMap<Ship*, FVector> PreviousShieldPositions;
    TMap<TWeakObjectPtr<AShipActor>, double> LaunchShieldExpiry;
    FlightDeck* RuntimeDeck = nullptr;
};
