#include "../OrionCharacterMovement.h"

namespace
{
// Values authored on Hyper's CH_Base_Mover_FP, kept in Unreal cm/s.
constexpr float WalkSpeed = 200.f;
constexpr float RunSpeed = 500.f;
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
    return bSprintInput ? SprintSpeed : bPrecisionWalk ? WalkSpeed : RunSpeed;
}

float UOrionCharacterMovement::GetMaxAcceleration() const
{
    if (!UsesHyperGait())
        return Super::GetMaxAcceleration();
    return bSprintInput ? SprintAcceleration : bPrecisionWalk ? WalkAcceleration : RunAcceleration;
}
