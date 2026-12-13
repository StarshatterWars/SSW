#pragma once

#include "GameFramework/CharacterMovementComponent.h"
#include "OrionCharacterMovement.generated.h"

UCLASS()
class UOrionCharacterMovement : public UCharacterMovementComponent
{
    GENERATED_BODY()

public:
    void SetCameraRelativeStrafing(bool bEnabled);
    FRotator GetDeltaRotation(float DeltaTime) const override;
    float GetGroundDistance();
    void EnableHyperGaits();
    void SetPrecisionWalk(bool bEnabled) { bPrecisionWalk = bEnabled; }
    void SetSprintInput(bool bEnabled) { bSprintInput = bEnabled; }
    bool IsPrecisionWalk() const { return bPrecisionWalk; }
    float GetMaxSpeed() const override;
    float GetMaxAcceleration() const override;

private:
    bool UsesHyperGait() const;
    bool bHyperGaitsEnabled = false;
    bool bPrecisionWalk = false;
    bool bSprintInput = false;
    uint64 GroundDistanceFrame = MAX_uint64;
    float GroundDistance = 0.f;
};

