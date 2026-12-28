#pragma once
#include "CoreMinimal.h"

namespace GroundAirfield
{
    inline bool UsesApron(FName Design)
    {
        return Design==TEXT("JanekStation") || Design==TEXT("Airbase1") ||
            Design==TEXT("Airbase2") || Design==TEXT("Airbase3") ||
            Design==TEXT("FoothillBase") || Design==TEXT("RadixBase");
    }

    // Campaigns without a roster link still carry the original station name.
    // IFF is relative to a mission and cannot distinguish these two navies.
    enum class EMark : uint8 { Alliance, Marakan, Dantari, Civilian };
    inline EMark DefaultMark(FName Station, FName Design)
    {
        if (Station==TEXT("Janek Station") || Design==TEXT("JanekStation")) return EMark::Alliance;
        if (Station==TEXT("Foothill Base") || Design==TEXT("FoothillBase") ||
            Station==TEXT("Tanis Base") || Design==TEXT("Airbase3")) return EMark::Dantari;
        if (Station==TEXT("Lovo Base") || Station==TEXT("Tiger Base") ||
            Station==TEXT("Radix Base") || Design==TEXT("RadixBase")) return EMark::Marakan;
        return EMark::Civilian;
    }
}
