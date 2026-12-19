#pragma once

#include "Ship.h"
#include "ShipDesign.h"

namespace SSWBoost
{
    inline bool IsSpaceFalcon(const Ship& Craft)
    {
        return Craft.Design() && FCStringAnsi::Stricmp(Craft.Design()->name, "Falcon") == 0 &&
            !Craft.IsAirborne();
    }

    // Manual flight and autonav share the same augmented envelope.
    inline double Limit(const Ship& Craft)
    {
        return IsSpaceFalcon(Craft) ? 500. : Craft.GetVLimit() * 1.5;
    }
}
