#pragma once
#include "CoreMinimal.h"

class Ship;
class SimSystem;

namespace SSWEscort
{
    SimSystem* SelectFighterAimPoint(Ship* Victim, Ship* Ward);

    // Simulation axes: lateral, vertical, longitudinal. Spread successive pairs around the hull.
    inline FVector Station(int32 Index, double HullRadius)
    {
        const int32 Slot = FMath::Max(0, Index - 1);
        const double Side = Slot % 2 ? 1. : -1.;
        const double End = (Slot / 2) % 2 ? -1. : 1.;
        const double Range = HullRadius + 1800. + 900. * (Slot / 4);
        return FVector(Side * Range, Side * End * 350., End * Range * .75);
    }

    inline double Threat(double Distance, double WardDistance, double Limit, bool AttackingWard,
                         bool AttackingSelf, bool Closing, bool Current)
    {
        if (Limit <= 0 || Distance > Limit || WardDistance > Limit)
            return 0;
        const double Priority = AttackingWard ? 6. : AttackingSelf ? 3. :
            (Closing && WardDistance < FMath::Min(8000., Limit * .5)) ? 1. : 0.;
        return Priority > 0 ? Priority + 1. - (.7 * WardDistance + .3 * Distance) / Limit +
            (Current ? .15 : 0.) : 0.;
    }
}
