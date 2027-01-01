#pragma once
#include "CapitalShipActor.h"
#include "StationActor.h"
#include "../Mission/JanekDeparture.h"
#include "../Mission/GroundAirfield.h"
#include "ShutterGear.h"
#include "JanekStationShipActor.generated.h"

class FlightDeck;

/** Presentation class for JanekStation.def. Simulation remains data-driven. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API AJanekStationShipActor : public AStationActor
{
    GENERATED_BODY()
public:
    AJanekStationShipActor();
    UPROPERTY() FShutterGear HangarGear;
    bool InstallGroundAirbase(GroundAirfield::EMark Mark = GroundAirfield::EMark::Alliance, FName Site = NAME_None);
    bool UpdateDeparture(Ship& Craft, const FVector& Spot, double Seconds, double& Clearance, bool bReturning=false);
    bool CanTaxiHome(const Ship& Craft) const;
    bool IsParkedForRecovery(const Ship& Craft) const;
    bool HandleLaunchButton(Ship& Craft);
    bool WaitingForRunway(const Ship& Craft) const;
    FString DeparturePrompt(const Ship& Craft) const;
    bool DepartureCamera(const Ship& Craft,FVector& Eye,FVector& Focus) const;
    void FinishDeparture();
#if WITH_DEV_AUTOMATION_TESTS
    bool RequestLargeBayForWalk(bool bOpen);
#endif

private:
    void EndPlay(const EEndPlayReason::Type Reason) override;
    void RefreshGroundCrew();
    void ChangePhase(JanekOperations::EGroundPhase Next);
    bool CoupleTractor(AShipActor& Visual);
    UPROPERTY() TObjectPtr<class ULevelSequence> RecoveryShot;
    TWeakObjectPtr<AShipActor> Outbound;
    TWeakObjectPtr<class UOrionTowComponent> Tractor;
    JanekOperations::EGroundPhase Phase=JanekOperations::EGroundPhase::Idle;
    JanekOperations::FTaxiLane Taxi;
    FVector Stand,BoardPoint,Position,Heading,HullCenter,HullSize;
    double PhaseTime=0.,TowSeconds=0.,RideHeight=0.;
    bool bCommand=false;
    FTimerHandle GroundCrewTimer,ShutterTimer;
    struct FShutter
    {
        TWeakObjectPtr<class UInstancedStaticMeshComponent> Leaf;
        TWeakObjectPtr<class UBoxComponent> Barrier;
        double Fraction=0.;
        bool bOpening=false;
    };
    FShutter Shutters[2];
    void InstallShutters(USceneComponent& Frame,UStaticMesh& Panel);
    void SetShutter(bool bOpen);
    void SetLaneShutter(int32 Index, bool bOpen);
    void MoveShutters();
    bool DoorClear() const;
    TWeakObjectPtr<USceneComponent> ApronFrame;
    TWeakObjectPtr<USkeletalMeshComponent> Directors[3];
    bool bGroundAirbaseInstalled = false;
};
