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

    // Arcade applies thrust before exponential drag on every integration
    // slice. Estimate the speed the current drive setting will settle at.
    inline double SettledSpeed(const Ship& Craft, double FrameSeconds, double ReferenceSpeed = 0.)
    {
        const double Drag = Craft.GetDrag();
        const double Force = Craft.Physical::GetThrust();
        if (Drag <= 0. || Craft.GetMass() <= 0. || Force <= 0.) return -1.;
        const double Slice = FMath::Min(FrameSeconds, Physical::GetSubFrameLength());
        const double X = Slice * Drag;
        const double Correction = X > .0001 ? X / (FMath::Exp(X) - 1.) : 1.;
        return FMath::Max(0., Force * Correction / (Craft.GetMass() * Drag) - ReferenceSpeed);
    }

    // Angular jets request their full rating even on a small correction.
    // Give them the unused budget after the steady flight loads.
    inline double JetBudget(double Available, double SteadyLoads, double Requested)
    {
        return FMath::Clamp(Available - SteadyLoads, 0., Requested);
    }
}
