#pragma once
#include "CoreMinimal.h"

namespace AltitudeWeather
{
    constexpr double Lapse=.0065;
    // Airbase climate already contains ground elevation. Use AGL only here.
    inline double OutsideAir(double GroundC,double HeightAGL)
    {
        return GroundC-Lapse*FMath::Clamp(HeightAGL,0.,11000.);
    }

    inline double SnowFraction(double OutsideC)
    {
        return 1.-FMath::SmoothStep(-2.,2.,OutsideC);
    }

    // Encode MSL over -2..30km. Shift the melt boundary by local relief noise.
    inline double Encode(double MSL) { return FMath::Clamp((MSL+2000.)/32000.,0.,1.); }
    inline double SnowLine(double GroundC,double GroundMSL)
    {
        return Encode(GroundMSL+GroundC/Lapse-400.);
    }
    inline double Retention(double NormalZ,double Moisture)
    {
        return FMath::SmoothStep(.55,.94,NormalZ)*FMath::SmoothStep(.09,.57,Moisture);
    }
    inline double Accumulate(double Pack,double Humidity,double FreezingC,bool Snowing,double Seconds)
    {
        const double Hours=FMath::Clamp(Seconds,0.,86400.)/3600.;
        const double Gain=Snowing ? .13*SnowFraction(FreezingC) : 0.;
        const double Loss=.012*FMath::Max(0.,FreezingC)+.003*(1.-Humidity);
        return FMath::Clamp(Pack+Hours*(Gain-Loss),0.,1.);
    }
}
