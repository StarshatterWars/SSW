#pragma once
#include "CarrierActor.h"
#include "DragonShipActor.generated.h"

class UPointLightComponent;
class UStaticMeshComponent;

UCLASS(Blueprintable)
class STARSHATTERWARS_API ADragonShipActor : public ACarrierActor
{
    GENERATED_BODY()
public:
    ADragonShipActor();

    virtual bool HasRecoveryBay(int32 DeckIndex) const override;
    virtual FVector GetRecoveryDoorStop(int32 DeckIndex) const override;
    virtual FVector GetRecoveryElevatorStop(int32 DeckIndex) const override;
    virtual void SetRecoveryTransferDoors(int32 DeckIndex, float Fraction) override;
    virtual void CloseRecoveryTransferDoor(int32 DeckIndex) override;

protected:
    virtual void ApplyAuthoredAttachmentDefaults() override;

private:
    void BuildRecoveryBay();

    UPROPERTY()
    TObjectPtr<USceneComponent> RecoveryBayRoot;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> RecoveryShutter;

    UPROPERTY()
    TArray<TObjectPtr<UPointLightComponent>> RecoveryLights;

    FVector ClosedShutterPosition = FVector::ZeroVector;
    double ShutterTravel = 0.0;
};
