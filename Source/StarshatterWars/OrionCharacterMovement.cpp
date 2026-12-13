#include "OrionCharacterMovement.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"

void UOrionCharacterMovement::SetCameraRelativeStrafing(bool bEnabled)
{
    bOrientRotationToMovement = !bEnabled;
    bUseControllerDesiredRotation = bEnabled;
}

FRotator UOrionCharacterMovement::GetDeltaRotation(float DeltaTime) const
{
    // Keep scripted poses aligned with their bed, chair, or boarding anchor.
    return MovementMode == MOVE_None ? FRotator::ZeroRotator : Super::GetDeltaRotation(DeltaTime);
}

float UOrionCharacterMovement::GetGroundDistance()
{
    if (GroundDistanceFrame == GFrameCounter)
        return GroundDistance;

    GroundDistanceFrame = GFrameCounter;
    if (IsMovingOnGround())
        return GroundDistance = 0.f;

    constexpr float ProbeDepth = 120.f;
    GroundDistance = ProbeDepth;
    if (CharacterOwner && UpdatedComponent && GetWorld())
    {
        const float HalfHeight = CharacterOwner->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const FVector Start = UpdatedComponent->GetComponentLocation();
        const auto Channel = CharacterOwner->GetCapsuleComponent()->GetCollisionObjectType();
        FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionGroundDistance), false, CharacterOwner);
        FHitResult Floor;
        if (GetWorld()->LineTraceSingleByChannel(Floor, Start,
            Start - FVector(0, 0, HalfHeight + ProbeDepth), Channel, Query) && IsWalkable(Floor))
            GroundDistance = FMath::Max(0.f, Floor.Distance - HalfHeight);
    }
    return GroundDistance;
}

