#pragma once
#include "MissionRankRules.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Sim.h"

namespace FlightEditAccess
{
    inline bool Qualified(int32 Rank, int32 Required, bool bLead)
    {
        return bLead && Rank >= Required;
    }

    inline bool Allowed(const FShipDesign* Design, bool bLead)
    {
        const auto* Pilot = PlayerCharacter::GetCurrentPlayer();
        return Pilot && Design && Qualified(Pilot->GetRank(), MissionRankRules::RequiredForClass(Design->ShipClass), bLead);
    }

    inline bool Live(const Ship* Craft)
    {
        auto* Simulation = Sim::GetSim();
        return Simulation && Simulation->HasSimulationAuthority() && Craft && Craft == Simulation->GetPlayerShip() &&
            !Craft->IsDead() && !Craft->IsDying() && Craft->Design() &&
            Allowed(ShipDesignRegistry::Find(Craft->Design()->name), Craft->GetLeader() == Craft);
    }
}
