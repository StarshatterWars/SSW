#pragma once

#include "CoreMinimal.h"
#include "CarrierActor.h"
#include "OrionShipActor.generated.h"

class UCarrierInteriorBuilderComponent;
class UAudioComponent;
class USoundCue;
class UStaticMesh;
class UStaticMeshComponent;

// Structural/model defaults from Orion.def. Simulation remains data-driven.
UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionShipActor : public ACarrierActor
{
    GENERATED_BODY()
public:
    AOrionShipActor();
    virtual void OnConstruction(const FTransform& Transform) override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Carrier|Interior")
    TObjectPtr<UCarrierInteriorBuilderComponent> InteriorBuilder;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Carrier|Bulkhead")
    TObjectPtr<USceneComponent> BulkheadDoorActor;

    /** Slide one door down until its upper edge meets the hangar threshold. */
    UFUNCTION(BlueprintCallable, Category="Carrier|Bulkhead")
    void SetBulkheadDoorOpening(bool bPositiveX, float Fraction);

    /** Set a fighter lift from the lower staging deck (0) to the readying deck (1). */
    UFUNCTION(BlueprintCallable, Category="Carrier|Interior")
    void SetFighterElevatorHeight(bool bPositiveX, float Fraction);

    FVector FitLaunchCameraToReadyingRoom(const FVector& Target, const FVector& ChaseEye) const;
    bool UpdateLaunchTransfer(bool bPositiveX, double Elapsed, FVector& LiftPoint, FVector& DoorPoint);
    void PlayLaunchBayKlaxon();

protected:
    virtual void BeginPlay() override;
    void ApplyOrionDefaults();
    void ApplyOrionFixedPoints();

private:
    void ConfigureBulkhead();
    void CreateReadyingRoom();

    UPROPERTY(VisibleAnywhere, Category="Carrier|Launch")
    TObjectPtr<UAudioComponent> LaunchBayKlaxon;

    UPROPERTY(EditAnywhere, Category="Carrier|Launch")
    TObjectPtr<USoundCue> LaunchBayKlaxonCue;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Bulkhead")
    TObjectPtr<UStaticMeshComponent> PositiveBulkheadDoor;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Bulkhead")
    TObjectPtr<UStaticMeshComponent> NegativeBulkheadDoor;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Interior")
    TObjectPtr<USceneComponent> FighterReadyingRoom;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Interior")
    TObjectPtr<UStaticMeshComponent> PositiveFighterElevator;

    UPROPERTY(VisibleAnywhere, Category="Carrier|Interior")
    TObjectPtr<UStaticMeshComponent> NegativeFighterElevator;

    UPROPERTY()
    TObjectPtr<UStaticMesh> OriginalOrionHull;

    UPROPERTY()
    TObjectPtr<UStaticMesh> CutOrionHull;
};
