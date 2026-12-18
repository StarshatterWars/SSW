#pragma once
#include "CoreMinimal.h"
class Sim;
class SimRegion;
class Ship;
class ShipDesign;
namespace CampaignFleetTransit
{
    void ResetGateCatalog();
    bool HasGateVersion(const FString& Version);
    bool ReadGateCatalog(const FString& Document, const FString& Version);
    void EnsureUniverseGates(Sim& Simulation, ShipDesign* Fixture=nullptr);
    SimRegion* EnsureRegion(Sim& Simulation,const FString& System,const FString& Region);
    TArray<Ship*> Group(Ship& Carrier);
    FText DriveWaitReason(const Ship& Member);
    bool BoardCarrier(Sim& Simulation, Ship& Carrier, FText& Reason);
    bool Start(Sim& Simulation,const FString& System,const FString& Region,FText& Reason);
    bool StartCommandedGroup(Sim& Simulation, Ship& Carrier, const FString& System,
        const FString& Region, FText& Reason);
}
