#pragma once
#include "CoreMinimal.h"
#include "Orbital.h"

namespace BodyRotation
{
    // Transform the star vector from the orbital plane to the body's
    // equatorial frame. Periapsis is the reference equinox.
    inline FVector EquatorialSun(const FVector& ToStar,double Inclination,double Tilt)
    {
        const double Angle=Tilt-Inclination;
        const double C=FMath::Cos(Angle), S=FMath::Sin(Angle);
        return FVector(ToStar.X,C*ToStar.Y-S*ToStar.Z,S*ToStar.Y+C*ToStar.Z);
    }

    // Local solar time is longitude, independent of the site latitude.
    inline double SolarHour(const FVector& Meridian,const FVector& ToStar)
    {
        const double Cross=Meridian.X*ToStar.Y-Meridian.Y*ToStar.X;
        const double Dot=Meridian.X*ToStar.X+Meridian.Y*ToStar.Y;
        return FMath::Fmod(36.+FMath::Atan2(Cross,Dot)*(24./UE_TWO_PI),24.);
    }

    // A synchronized moon spins in the same sense as its mean orbital motion.
    // Retain independently authored rotation rates for all other bodies.
    inline double Phase(const Orbital& Body,double Seconds)
    {
        const double Spin=Body.Rotation();
        if (Spin<=0. || !FMath::IsFinite(Spin)) return 0.;
        const bool Locked=Body.GetType()==Orbital::MOON && Body.Period()>0. &&
            FMath::IsNearlyEqual(Body.Period(),Spin,Spin*1.e-7);
        const double Period=Locked ? Body.Period() : Spin;
        return (Locked && Body.Retrograde() ? 1. : -1.) * UE_TWO_PI *
            (FMath::Fmod(Seconds,Period)/Period);
    }
}
