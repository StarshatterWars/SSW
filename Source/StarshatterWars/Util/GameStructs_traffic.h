#pragma once
#include "CoreMinimal.h"
#include "GameStructs_traffic.generated.h"

UENUM()
enum class EGalaxyTrafficPhase:uint8 { Waiting, Loading, Traveling, Unloading, Completed, Lost, Blocked };
UENUM()
enum class EGalaxySupportMission : uint8 { None, AirborneWarning, MedicalEvacuation };
USTRUCT()
struct FGalaxyTrafficJourney
{
    GENERATED_BODY()
    UPROPERTY(SaveGame) FGuid Id;
    UPROPERTY(SaveGame) FGuid HullId;
    UPROPERTY(SaveGame) FString ShipName;
    UPROPERTY(SaveGame) FName Origin;
    UPROPERTY(SaveGame) FName Destination;
    UPROPERTY(SaveGame) FName CurrentSector;
    UPROPERTY(SaveGame) TArray<FName> Route;
    UPROPERTY(SaveGame) TArray<FName> ServerRoute;
    UPROPERTY(SaveGame) int32 RouteIndex=0;
    UPROPERTY(SaveGame) EGalaxyTrafficPhase Phase=EGalaxyTrafficPhase::Waiting;
    UPROPERTY(SaveGame) FName SourceInventory;
    UPROPERTY(SaveGame) FName DestinationInventory;
    UPROPERTY(SaveGame) FName Hold;
    UPROPERTY(SaveGame) FName Item;
    UPROPERTY(SaveGame) FGuid Reservation;
    UPROPERTY(SaveGame) double Quantity=0;
    UPROPERTY(SaveGame) double UnitTonnes=1;
    UPROPERTY(SaveGame) double Remaining=0;
    UPROPERTY(SaveGame) double Age=0;
    UPROPERTY(SaveGame) double TransitionAt=0;
    UPROPERTY(SaveGame) double LastTransitionAt=0;
    UPROPERTY(SaveGame) EGalaxyTrafficPhase ScheduledPhase=EGalaxyTrafficPhase::Waiting;
    UPROPERTY(SaveGame) int32 ScheduledRouteIndex=0;
    UPROPERTY(SaveGame) FString BlockedReason;
    UPROPERTY(SaveGame) bool bDestinationReserved=false;
    UPROPERTY(SaveGame) FName Buyer;
    UPROPERTY(SaveGame) FName Seller;
    UPROPERTY(SaveGame) int64 TradeCredits=0;
    UPROPERTY(SaveGame) bool bTradeSettled=false;
    UPROPERTY(SaveGame) double BlockedSeconds=0;
    UPROPERTY(SaveGame) bool bReturning=false;
    UPROPERTY(SaveGame) bool bPatrol=false;
    UPROPERTY(SaveGame) EGalaxySupportMission SupportMission=EGalaxySupportMission::None;
    UPROPERTY(SaveGame) FGuid SupportPickupHull;
    UPROPERTY(SaveGame) FGuid SupportRecoveryHull;
    UPROPERTY(SaveGame) bool bSupportPickupReached=false;
    UPROPERTY(SaveGame) FName ShipDesign;
    UPROPERTY(SaveGame) FString PilotName;
    UPROPERTY(SaveGame) int32 PatrolIFF=0;
    UPROPERTY(SaveGame) double HullFraction=1;
    UPROPERTY(SaveGame) FVector PatrolPosition=FVector::ZeroVector;
    UPROPERTY(SaveGame) FVector PatrolVelocity=FVector::ZeroVector;
    UPROPERTY(SaveGame) bool bHasPatrolPosition=false;
    UPROPERTY(SaveGame) TArray<int32> PatrolAmmo;
    bool IsCargo()const{return !Item.IsNone();}
    bool IsFinished()const{return Phase==EGalaxyTrafficPhase::Completed || Phase==EGalaxyTrafficPhase::Lost;}
};
USTRUCT()
struct FRepairEscortAssignment
{
    GENERATED_BODY()
    UPROPERTY(SaveGame) FGuid JourneyId;
    UPROPERTY(SaveGame) FString Freighter;
    UPROPERTY(SaveGame) FName Depot;
    UPROPERTY(SaveGame) FName Item;
    UPROPERTY(SaveGame) EGalaxyTrafficPhase Outcome=EGalaxyTrafficPhase::Waiting;

    bool IsActive() const
    {
        return JourneyId.IsValid() && Outcome==EGalaxyTrafficPhase::Waiting;
    }

    bool Observe(const FGalaxyTrafficJourney& Journey, bool bServiceProjection=false)
    {
        if (!IsActive() || Journey.Id!=JourneyId)
            return false;
        if (Journey.bReturning || Journey.DestinationInventory!=Depot || Journey.Phase==EGalaxyTrafficPhase::Lost)
            Outcome=EGalaxyTrafficPhase::Lost;
        else if (Journey.Phase==EGalaxyTrafficPhase::Completed)
            Outcome=bServiceProjection && !Journey.bTradeSettled
                ? EGalaxyTrafficPhase::Lost : EGalaxyTrafficPhase::Completed;
        else
            return false;
        return true;
    }
};
USTRUCT()
struct FRepairHaulAssignment
{
    GENERATED_BODY()
    UPROPERTY(SaveGame) FGuid JourneyId;
    UPROPERTY(SaveGame) FName PlayerHold;
    UPROPERTY(SaveGame) FName Item;
    UPROPERTY(SaveGame) FName DeliveryStation;
    UPROPERTY(SaveGame) int64 Reward=0;
    UPROPERTY(SaveGame) bool bDelivered=false;
    UPROPERTY(SaveGame) bool bFailed=false;
    UPROPERTY(SaveGame) FString ServiceWorld;
    UPROPERTY(SaveGame) FString ServiceJourney;
    UPROPERTY(SaveGame) FGuid PickupReceipt;
    UPROPERTY(SaveGame) FGuid DeliveryReceipt;
    UPROPERTY(SaveGame) FName DeliveryEndpoint;
    UPROPERTY(SaveGame) double ReservedMass=0;
    UPROPERTY(SaveGame) bool bPickupConfirmed=false;

    bool IsActive() const { return JourneyId.IsValid() && !bDelivered && !bFailed; }
    bool HasPendingServiceRequest() const
    {
        return IsActive() && !ServiceJourney.IsEmpty() && (!bPickupConfirmed || DeliveryReceipt.IsValid());
    }
};
USTRUCT()
struct FGalaxyTrafficState
{
    GENERATED_BODY()
    UPROPERTY(SaveGame) TArray<FGalaxyTrafficJourney> Journeys;
    UPROPERTY(SaveGame) TMap<FName,double> SectorLastServed;
    UPROPERTY(SaveGame) TMap<FGuid,int64> MedicalPickupCooldownUtc;
    UPROPERTY(SaveGame) int32 Sequence=0;
    UPROPERTY(SaveGame) double Clock=0;
};
