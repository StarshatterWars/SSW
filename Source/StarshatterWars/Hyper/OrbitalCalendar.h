#pragma once
#include <cmath>
#include <cstdint>

namespace OrbitalCalendar
{
    struct Date { int64_t Year=0; int Month=0; int64_t Day=0; };
    constexpr double Tau=6.2831853071795864769;
    // Convert true anomaly at each 30 degree boundary into elapsed orbital
    // time by Kepler's equation. Day one starts at the arc crossing.
    inline double Boundary(int Index,double E)
    {
        const double Half=Index*Tau/24.;
        const double A=2.*std::atan2(std::sqrt(1.-E)*std::sin(Half),std::sqrt(1.+E)*std::cos(Half));
        return (A-E*std::sin(A))/Tau;
    }
    inline Date At(double Elapsed,double PhaseAtEpoch,double Year,double E,double SolarDay)
    {
        if (!(Year>0. && E>=0. && E<1. && Elapsed>=0. && PhaseAtEpoch>=0.) ||
            !std::isfinite(Elapsed+PhaseAtEpoch+Year+SolarDay)) return {};
        const double T=std::fmod(PhaseAtEpoch,Year)+Elapsed;
        if (T/Year>=9.e18) return {};
        const double Within=std::fmod(T,Year);
        int Month=1;
        while (Month<12 && Within>=Year*Boundary(Month,E)) ++Month;
        const double Offset=Within-Year*Boundary(Month-1,E);
        return {1+static_cast<int64_t>(T/Year),Month,
            SolarDay>0. && Offset/SolarDay<9.e18 ? 1+static_cast<int64_t>(Offset/SolarDay) : 0};
    }
}
