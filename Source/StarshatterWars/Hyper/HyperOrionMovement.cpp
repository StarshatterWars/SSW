#include "../OrionCharacterMovement.h"

namespace
{
// Orion deck speeds in cm/s. Shift temporarily overrides the selected gait.
constexpr float WalkSpeed = 155.f;
constexpr float RunSpeed = 420.f;
constexpr float SprintSpeed = 700.f;
constexpr float WalkAcceleration = 1000.f;
constexpr float RunAcceleration = 1150.f;
constexpr float SprintAcceleration = 900.f;
constexpr float GaitChangeDeceleration = 1150.f;
}

void UOrionCharacterMovement::EnableHyperGaits()
{
    bHyperGaitsEnabled = true;
    BrakingDecelerationWalking = GaitChangeDeceleration;
}

bool UOrionCharacterMovement::UsesHyperGait() const
{
    return bHyperGaitsEnabled && !IsCrouching() && (IsMovingOnGround() || IsFalling());
}

float UOrionCharacterMovement::GetMaxSpeed() const
{
    if (!UsesHyperGait())
        return Super::GetMaxSpeed();
    if (bSprintInput && !bExhausted) return SprintSpeed;
    return (bPrecisionWalk || bExhausted ? WalkSpeed : RunSpeed) * (1.f + Pace * .1f);
}

float UOrionCharacterMovement::GetMaxAcceleration() const
{
    if (!UsesHyperGait())
        return Super::GetMaxAcceleration();
    return bSprintInput && !bExhausted ? SprintAcceleration : bPrecisionWalk || bExhausted ? WalkAcceleration : RunAcceleration;
}
