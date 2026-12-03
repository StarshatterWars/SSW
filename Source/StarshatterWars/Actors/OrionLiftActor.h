#pragma once

#include "OrionIslandElevator.h"
#include "Components/WidgetComponent.h"
#include "Components/WidgetInteractionComponent.h"
#include "OrionLiftActor.generated.h"

UCLASS()
class UOrionLiftControlWidget : public UWidgetComponent
{
    GENERATED_BODY()

public:
    UOrionLiftControlWidget();
};

UCLASS()
class UOrionLiftPanelPointer : public UWidgetInteractionComponent
{
    GENERATED_BODY()

public:
    void ClickAt(const FHitResult& Hit);
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionLiftActor : public AOrionIslandElevator
{
    GENERATED_BODY()

public:
    bool CallFromLanding(const ACharacter& Character) override;

    UFUNCTION(BlueprintCallable, Category = "Elevator")
    bool SelectDeck(const ACharacter* Passenger, int32 Deck);

    UPROPERTY(EditAnywhere, Category = "Elevator")
    TArray<FOrionLiftStop> Stops;

    UPROPERTY(EditAnywhere, Category = "Elevator")
    FText CabinName;

protected:
    void BeginPlay() override;
    void EndPlay(const EEndPlayReason::Type Reason) override;
    float GetDestinationHeight() const override;
    void UpdateLandingGates() override;
    bool UsesAutomaticBoarding() const override { return Stops.IsEmpty(); }

private:
    void InstallDeckPanel();
    void RefreshPanelInput();
    void ReleasePanelInput();
    void ClickDeckPanel();
    bool IsCabPassenger(const ACharacter* Character) const;
    UTextRenderComponent* AddLabel(USceneComponent* Parent, FVector Position, FRotator Rotation,
                  const FText& Caption, float Size);

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> IntermediateGates;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UTextRenderComponent>> BoardingSigns;

    UPROPERTY(Transient)
    TObjectPtr<UOrionLiftControlWidget> DeckPanel;

    UPROPERTY(Transient)
    TObjectPtr<UOrionLiftPanelPointer> PanelPointer;

    UPROPERTY(Transient)
    TObjectPtr<UInputComponent> PanelInput;

    FTimerHandle PanelInputTimer;
    TWeakObjectPtr<APlayerController> PanelPlayer;
    bool bPreviousCursor = false;
    int32 DestinationIndex = 0;
};
