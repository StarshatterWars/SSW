#pragma once
#include "Ship.h"
#include "FlightDeck.h"
#include "Instruction.h"

namespace SSWReturnCruise
{
    inline bool Active(Ship& Craft)
    {
        const auto Phase = Craft.GetFlightPhase();
        if (Ship::GetFlightModel() != Ship::FM_ARCADE ||
            (Phase != EOPSMode::ACTIVE && Phase != EOPSMode::APPROACH) ||
            Craft.GetClassification() >= CLASSIFICATION::LCA || Craft.IsAirborne() ||
            Craft.IsAutoTrackEngaged() || (Craft.GetInbound() && Craft.GetInbound()->Final()))
            return false;
        if (Craft.IsAutoLandEngaged()) return true;
        const auto* Leg = Craft.IsAutoNavEngaged() ? Craft.GetNextNavPoint() : nullptr;
        return Leg && Leg->GetAction() == EInstruction::RTB;
    }

    // Angular jets request their full rating even on a small correction.
    // Give them the unused budget after the steady flight loads.
    inline double JetBudget(double Available, double SteadyLoads, double Requested)
    {
        return FMath::Clamp(Available - SteadyLoads, 0., Requested);
    }
}
