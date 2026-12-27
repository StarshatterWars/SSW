#pragma once
#include "CapitalShipActor.h"
#include "StationActor.h"
#include "JanekStationShipActor.generated.h"

/** Presentation class for JanekStation.def. Simulation remains data-driven. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API AJanekStationShipActor : public AStationActor
{
    GENERATED_BODY()
public:
    AJanekStationShipActor();
    bool InstallGroundAirbase();

private:
    void EndPlay(const EEndPlayReason::Type Reason) override;
    void RefreshGroundCrew();
    FTimerHandle GroundCrewTimer;
    TWeakObjectPtr<USceneComponent> ApronFrame;
    TWeakObjectPtr<USkeletalMeshComponent> Directors[3];
    bool bGroundAirbaseInstalled = false;
};
