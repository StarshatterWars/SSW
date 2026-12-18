#pragma once

#include "CoreMinimal.h"
#include "Weather.h"

namespace PlanetFront
{
    struct FSample
    {
        Weather::STATE State = Weather::CLEAR;
        double Strength = 0.;
        double Humidity = 0.;
        double Cloud = 0.;
        FVector WindMps = FVector::ZeroVector;
    };

    // A body-fixed unit vector avoids longitude seams and singular polar cells.
    inline FVector SurfacePoint(FVector Anchor, double Radius, FVector2D EastNorth)
    {
        const FVector Up = Anchor.GetSafeNormal();
        const FVector East = FVector::CrossProduct(FVector::UpVector, Up).GetSafeNormal(1.e-12, FVector::RightVector);
        const FVector North = FVector::CrossProduct(Up, East);
        const double Distance = EastNorth.Size();
        if (Distance < 1.e-6 || Radius <= 0.) return Up;
        const double Arc = Distance / Radius;
        return Up * FMath::Cos(Arc) + (East * EastNorth.X + North * EastNorth.Y) * (FMath::Sin(Arc) / Distance);
    }

    // Travelling wave bands bend around moving low pressure centres. Evaluate
    // only requested points, including forecasts, without a planetary tick.
    inline FSample Evaluate(uint32 Seed, FVector Point, double Radius, double Seconds,
        double Moisture, double Celsius, double Declination, double Daylight, double Elevation, bool bDust)
    {
        FSample Out;
        if (Radius <= 0. || Point.IsNearlyZero() || !FMath::IsFinite(Seconds)) return Out;
        const double Phase = (Seed % 65536u) * (UE_DOUBLE_TWO_PI / 65536.);
        const double Speed = 9. + ((Seed >> 16) % 9);
        const double Travel = FMath::Fmod(Seconds, UE_DOUBLE_TWO_PI * Radius / Speed) * Speed / Radius;
        const FVector P = FQuat(FVector::UpVector, -Travel - Phase).RotateVector(Point.GetSafeNormal());
        const double Drift = UE_DOUBLE_TWO_PI * FMath::Fmod(Seconds, 432000.) / 432000. + Phase;
        const double Belt = P.Z - .4 * FMath::Sin(Declination);
        const double Bend = FMath::Sin(6.*P.Y + 3.*Belt + Drift);
        const double Boundary = FMath::Sin(7.*P.X + 4.*Belt + 1.3*Bend) + .28*FMath::Cos(9.*P.Y - Drift);
        const double Lift = .5 + .5*FMath::Cos(5.*P.Y - 4.*Belt + Drift);
        const double Ridge = FMath::Exp(-6.*Boundary*Boundary);
        Out.Humidity = FMath::Clamp(Moisture + .10*(1.-Daylight) + .12*Ridge + .08*Bend, 0., 1.);
        const double Fuel = bDust ? 1.-Out.Humidity : Out.Humidity;
        Out.Strength = Ridge * (.38 + .62*Lift) * FMath::Clamp(.24 + Fuel, 0., 1.);
        Out.Cloud = FMath::Clamp(.36*Out.Humidity + .22*Lift + .64*Out.Strength, 0., 1.);
        const FVector Flow = FVector::CrossProduct(FVector::UpVector, Point) +
            .35 * Bend * FVector::CrossProduct(FVector::ForwardVector, Point);
        Out.WindMps = Flow.GetSafeNormal() * ((.35 + 1.45*Out.Strength)*Speed *
            FMath::Clamp(1.-Elevation/20000., .25, 1.));
        if (Out.Strength >= .62) Out.State = Weather::STORM;
        else if (!bDust && Out.Humidity > .85 && Daylight < .25 && Celsius < 22. && Out.Strength < .18) Out.State = Weather::FOG;
        else if (Out.Cloud >= .60) Out.State = Weather::OVERCAST;
        else if (Out.Cloud >= .40) Out.State = Weather::MODERATE_CLOUDS;
        else if (Out.Cloud >= .24) Out.State = Weather::HIGH_CLOUDS;
        return Out;
    }
}
