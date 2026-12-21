#pragma once

#include "CoreMinimal.h"
#include "OrionDeckRoles.h"

class USceneComponent;
class UMaterialInterface;
class AShipActor;
class USkeletalMeshComponent;
class AOrionOfficerQuarters;
struct FStreamableHandle;

namespace OrionDutyCrew
{
    enum class EActivity : uint8 { Type, Read, Track, Inspect, Monitor, Socialize, Eat, Cook, Wash };
    enum class EBridgeKit : uint8 { None, Alliance, Marakan };
    struct FCommandOutfit
    {
        FSoftObjectPath Suit, Boots, Material, Pins, Plate;
        int32 Grade;
        bool bMarakan;
        static constexpr int32 WatchRank = 2;
        FCommandOutfit(EBridgeKit Kit, bool bFemale, int32 Rank = WatchRank);
    };
    UMaterialInterface* Engrave(UObject* Owner, UMaterialInterface* Metal, int32 Grade, const FString& Name, bool bMarakan);
    void ApplyDutySkin(USkeletalMeshComponent* Body);
    EBridgeKit BridgeKitFor(const AShipActor* Carrier);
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
        EBridgeKit BridgeKit = EBridgeKit::None;
        bool bAlternate = false;
        void Release();
    };
    void RegisterMess(AOrionOfficerQuarters& Room, const FTransform& Mount, TArray<FPost>& Posts);
    void RegisterPost(AOrionOfficerQuarters& Room, const FVector& Anchor, TArray<FPost>& Posts, const AShipActor* Carrier = nullptr);
    void UpdatePosts(TArray<FPost>& Posts, TConstArrayView<FVector> Walkers, double Now);
    USkeletalMeshComponent* Dress(AActor& Actor, bool bGreen);
    // The caller owns the returned driver's actor and destroys it when the station closes.
    USkeletalMeshComponent* Staff(USceneComponent& Frame, const FTransform& Local,
        const TCHAR* Name, const TCHAR* Pack, TOptional<OrionDeckRoles::EJob> Job = {},
        const FCommandOutfit* Command = nullptr);
}
