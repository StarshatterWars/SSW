#pragma once

#include "CoreMinimal.h"
#include "FighterActor.h"
#include "FalconShipActor.generated.h"

// Structural/model defaults from Falcon.def. Simulation remains data-driven.
UCLASS(Blueprintable)
class STARSHATTERWARS_API AFalconShipActor : public AFighterActor
{
    GENERATED_BODY()
public:
    AFalconShipActor();
    virtual bool UsesBuiltInLadder() const override { return true; }
    FTransform GetBoardingLadderAnchor() const override;
    bool IsBoardingLadderApproach(const FVector& Feet, const FVector& TravelDirection) const override;
    FVector GetBoardingCockpitSeat() const override;
    FVector GetBoardingPlatformLocation() const override;
    virtual void Tick(float DeltaTime) override;
    virtual void OnConstruction(const FTransform& Transform) override;
protected:
    void ApplyFalconDefaults();
    void UpdatePilotMarkings();
    void UpdateGroundHardware();
    virtual float GetVisualGearDeployment(float Deployment) const override;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Ground Hardware")
    TArray<TObjectPtr<UStaticMeshComponent>> GearDoors;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Ground Hardware")
    TObjectPtr<UStaticMeshComponent> BoardingLadder;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Ground Hardware")
    TObjectPtr<class UBoxComponent> BoardingLadderCollision;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Ground Hardware")
    TObjectPtr<UStaticMeshComponent> BoardingPlatform;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Ground Hardware")
    TObjectPtr<UBoxComponent> BoardingPlatformCollision;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Ground Hardware")
    TObjectPtr<UBoxComponent> BoardingGuardrailCollision;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Markings")
    TObjectPtr<class UTextRenderComponent> PortPilotMarking;

    UPROPERTY(VisibleDefaultsOnly, Category="Falcon|Markings")
    TObjectPtr<class UTextRenderComponent> StarboardPilotMarking;

    FString LastPilotMarking;
    void ApplyFalconFixedPoints();
    void AlignFixedGunMuzzles();
protected:
    virtual void ApplyAuthoredAttachmentDefaults() override;
};
