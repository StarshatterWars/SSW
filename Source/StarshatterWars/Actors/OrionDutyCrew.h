#pragma once

#include "CoreMinimal.h"
#include "OrionDeckRoles.h"

class USceneComponent;
class USkeletalMeshComponent;
class AOrionOfficerQuarters;
struct FStreamableHandle;

namespace OrionDutyCrew
{
    enum class EActivity : uint8 { Type, Read, Track, Inspect, Monitor, Socialize, Eat };
    struct FPost
    {
        TWeakObjectPtr<AOrionOfficerQuarters> Room;
        FVector Anchor = FVector::ZeroVector;
        FTransform Pose = FTransform::Identity;
        EActivity Activity = EActivity::Type;
        TWeakObjectPtr<USkeletalMeshComponent> Driver;
        TSharedPtr<FStreamableHandle> Assets;
        double RetryAt = 0.;
        double ChangeAt = 0.;
        int32 SeatIndex = INDEX_NONE;
        FVector ShipOffset = FVector::ZeroVector;
        bool bAlternate = false;
        void Release();
    };
    void RegisterMess(AOrionOfficerQuarters& Room, const FTransform& Mount, TArray<FPost>& Posts);
    void RegisterPost(AOrionOfficerQuarters& Room, const FVector& Anchor, TArray<FPost>& Posts);
    void UpdatePosts(TArray<FPost>& Posts, TConstArrayView<FVector> Walkers, double Now);
    USkeletalMeshComponent* Dress(AActor& Actor, bool bGreen);
    // The caller owns the returned driver's actor and destroys it when the station closes.
    USkeletalMeshComponent* Staff(USceneComponent& Frame, const FTransform& Local,
        const TCHAR* Name, const TCHAR* Pack, TOptional<OrionDeckRoles::EJob> Job = {});
}
