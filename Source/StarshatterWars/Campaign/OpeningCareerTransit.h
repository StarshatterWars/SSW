#pragma once

#include "GameStructs.h"

namespace OpeningCareerTransit
{
    inline void Begin(FS_PlayerGameInfo& Pilot)
    {
        Pilot.PlayerSystem = TEXT("Borova");
        Pilot.PlayerRegion = TEXT("Borova");
        Pilot.bOpeningTransitPending = true;
    }

    inline bool Arrive(FS_PlayerGameInfo& Pilot)
    {
        if (!Pilot.bOpeningTransitPending || Pilot.PlayerSystem != TEXT("Borova") ||
            Pilot.PlayerRegion != TEXT("Borova"))
            return false;

        Pilot.PlayerSystem = TEXT("Janus");
        Pilot.PlayerRegion = TEXT("Janek");
        Pilot.bOpeningTransitPending = false;
        return true;
    }
}
