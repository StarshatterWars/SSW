#pragma once
#include "CoreMinimal.h"
class Ship;
struct FCampaignFleetState;

namespace AirfieldOperations
{
    bool Capture(Ship& Base, int32 Side);
    bool Change(Ship& Base, int32 Mask, int32 RepairSide);
    const TCHAR* Denial(const Ship& Base, int32 Side, bool Fuel, bool Magazine);
    void Save(FCampaignFleetState& Fleet, const Ship& Base);
    void Restore(const FCampaignFleetState& Fleet, Ship& Base);
}
