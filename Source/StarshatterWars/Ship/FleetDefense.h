#pragma once
#include "CoreMinimal.h"

// Shared hull aliases for the fleet-defense refits. Never alias their
// simulation design IDs: armament, faction and registry stay independent.
namespace SSWFleetDefense
{
    inline const TCHAR* Hull(const FString& Design)
    {
        if (Design==TEXT("Aegis")) return TEXT("Spectre");
        if (Design==TEXT("Praesidium")) return TEXT("Broadsword");
        if (Design==TEXT("Ironwatch")) return TEXT("Wolf");
        if (Design==TEXT("CourageousM")) return TEXT("Courageous");
        if (Design==TEXT("ImperialM")) return TEXT("Imperial");
        if (Design==TEXT("VendettaM")) return TEXT("Vendetta");
        return nullptr;
    }

    inline bool CoversFleet(const ANSICHAR* Design)
    {
        // Avoid FString conversion in the sensor loop.
        for (const ANSICHAR* Name : {"Aegis","Praesidium","Ironwatch","CourageousM","ImperialM","VendettaM"})
            if (FCStringAnsi::Stricmp(Design,Name)==0) return true;
        return false;
    }
}
