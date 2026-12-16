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
    void StepPace(int32 Step) { Pace = FMath::Clamp(Pace + Step, -3, 2); }
    void SetExhaustion(float Stamina)
    {
        if (Stamina <= 0.f) bExhausted = true;
        else if (Stamina >= 15.f) bExhausted = false;
    }
    bool IsPrecisionWalk() const { return bPrecisionWalk; }
    float GetMaxSpeed() const override;
    float GetMaxAcceleration() const override;

private:
    bool UsesHyperGait() const;
    bool bHyperGaitsEnabled = false;
    bool bPrecisionWalk = true;
    bool bSprintInput = false;
    bool bExhausted = false;
    int32 Pace = 0;
    uint64 GroundDistanceFrame = MAX_uint64;
    float GroundDistance = 0.f;
};

