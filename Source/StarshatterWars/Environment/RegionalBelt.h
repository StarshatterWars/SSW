#pragma once
#include "CoreMinimal.h"
class Ship;
class SimRegion;
class FJsonObject;

namespace RegionalBelt
{
    // Absolute server balance. A replay must never add the same ore twice.
    bool RestoreHold(Ship& Vessel, const FJsonObject& Inventory, const FString& Hold, const FString& Pilot);
    // Only call on the simulation owner thread with an authenticated system response.
    bool Apply(SimRegion& Region, const FJsonObject& Frame, const FString& World, const FString& Version);
}
