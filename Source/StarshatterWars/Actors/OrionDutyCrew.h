#pragma once

#include "CoreMinimal.h"
#include "OrionDeckRoles.h"

class USceneComponent;
class USkeletalMeshComponent;

namespace OrionDutyCrew
{
    USkeletalMeshComponent* Dress(AActor& Actor, bool bGreen);
    // The caller owns the returned driver's actor and destroys it when the station closes.
    USkeletalMeshComponent* Staff(USceneComponent& Frame, const FTransform& Local,
        const TCHAR* Name, const TCHAR* Pack, TOptional<OrionDeckRoles::EJob> Job = {});
}
