#pragma once
#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Camera.h"
#include "Ship.h"
#include "SimRegion.h"
#include "SimShot.h"
#include "WeaponDesign.h"
#include "SeekerAI.h"
#include "SimSystem.h"

namespace OrionExercise
{
    constexpr int Waves = 8, PerWave = 16;
    // Identical launch geometry in the deterministic test and visible flight.
    inline void Launch(SimRegion& Region, Ship& Attacker, Ship& Carrier, WeaponDesign& Round, int Wave, bool MultiBearing)
    {
        const auto& Basis = Carrier.GetCam();
        for (int I=0; I<PerWave; ++I)
        {
            // Two staggered rings. Rotate each wave and alternate high/low approaches.
            const double Bearing = FMath::DegreesToRadians(45. * (I % 8) + 11.25 * (Wave % 4) + (I >= 8 ? 22.5 : 0.));
            const double Elevation = FMath::DegreesToRadians(((I+Wave)%2 ? 1. : -1.) * (I >= 8 ? 24. : 8.));
            const FVector Direction = MultiBearing
                ? (Basis.vpn()*FMath::Cos(Bearing) + Basis.vrt()*FMath::Sin(Bearing))
                    * FMath::Cos(Elevation) + Basis.vup()*FMath::Sin(Elevation)
                : (Basis.vpn() * (I < 8 ? 1. : -1.) + Basis.vrt() * ((I % 8 - 3.5) * .052)
                    + Basis.vup() * ((Wave % 3 - 1) * .02)).GetSafeNormal();
            const auto Origin = Carrier.GetLocation() + Direction * (12500. + 180. * (I % 8));
            Camera Rail;
            Rail.LookAt(Carrier.GetLocation(), Origin, Basis.vup());
            auto* Shot = new SimShot(Origin, Rail, &Round, &Attacker);
            Shot->SetVelocity(Carrier.GetVelocity() - Direction * Round.speed);
            Shot->SetCharge(Round.charge);
            Region.InsertObject(Shot);
            Shot->SeekTarget(&Carrier);
            if (auto* Seeker = static_cast<SeekerAI*>(Shot->GetDirector()))
            {
                Seeker->SetDelay(0.);
                if (FParse::Param(FCommandLine::Get(),TEXT("SSWOrionSalvo")))
                {
                    auto* Part=Seeker->GetSubTarget();
                    UE_LOG(LogTemp,Display,TEXT("[SalvoAim] id=%d bearing=%.1f elevation=%.1f station=%hs point=%s"),
                        Shot->GetIdentity(),FMath::RadiansToDegrees(Bearing),FMath::RadiansToDegrees(Elevation),
                        Part ? Part->GetName() : "center",Part ? *Part->GetMountRelativeLocation().ToString() : TEXT("none"));
                }
            }
        }
    }
}
#endif
