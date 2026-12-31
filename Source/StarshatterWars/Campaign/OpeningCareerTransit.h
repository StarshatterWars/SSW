#pragma once

#include "GameStructs.h"

namespace OpeningCareerTransit
{
    inline void Begin(FS_PlayerGameInfo& Pilot)
    {
        Pilot.PlayerSystem = TEXT("Janus");
        Pilot.PlayerRegion = TEXT("Janek");
        Pilot.bOpeningTransitPending = true;
    }

    inline bool Arrive(FS_PlayerGameInfo& Pilot)
    {
        // Accept pending saves made before the intro moved from Borova.
        const bool Legacy = Pilot.PlayerSystem == TEXT("Borova") && Pilot.PlayerRegion == TEXT("Borova");
        const bool School = Pilot.PlayerSystem == TEXT("Janus") && Pilot.PlayerRegion == TEXT("Janek");
        if (!Pilot.bOpeningTransitPending || (!Legacy && !School))
            return false;

        Pilot.PlayerSystem = TEXT("Janus");
        Pilot.PlayerRegion = TEXT("Janek");
        Pilot.bOpeningTransitPending = false;
        return true;
    }
}
