#pragma once
#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Camera.h"
#include "Ship.h"
#include "SimRegion.h"
#include "SimShot.h"
#include "WeaponDesign.h"
#include "SeekerAI.h"

namespace OrionExercise
{
    constexpr int Waves = 8, PerWave = 16;
    // Identical launch geometry in the deterministic test and visible flight.
    inline void Launch(SimRegion& Region, Ship& Attacker, Ship& Carrier, WeaponDesign& Round, int Wave)
    {
        const auto& Basis = Carrier.GetCam();
        for (int I=0; I<PerWave; ++I)
        {
            const double Side = (I % 8 - 3.5) * .052;
            const FVector Direction = (Basis.vpn() * (I < 8 ? 1. : -1.) +
                Basis.vrt() * Side + Basis.vup() * ((Wave % 3 - 1) * .02)).GetSafeNormal();
            const auto Origin = Carrier.GetLocation() + Direction * (12500. + 180. * (I % 8));
            Camera Rail;
            Rail.LookAt(Carrier.GetLocation(), Origin, Basis.vup());
            auto* Shot = new SimShot(Origin, Rail, &Round, &Attacker);
            Shot->SetVelocity(Carrier.GetVelocity() - Direction * Round.speed);
            Shot->SetCharge(Round.charge);
            Region.InsertObject(Shot);
            Shot->SeekTarget(&Carrier);
            if (auto* Seeker = static_cast<SeekerAI*>(Shot->GetDirector())) Seeker->SetDelay(0.);
        }
    }
}
#endif
