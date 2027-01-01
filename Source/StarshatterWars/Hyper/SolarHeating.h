#pragma once
#include <cmath>

// Integral of positive solar incidence over one rotation, including polar day/night.
namespace SolarHeating
{
    constexpr double Pi=3.141592653589793;
    inline double Daily(double Latitude,double Declination)
    {
        const double A=std::sin(Latitude)*std::sin(Declination);
        const double B=std::cos(Latitude)*std::cos(Declination);
        if(A+B<=0.) return 0.;
        if(A>=B) return A;
        const double Sunset=std::acos(-A/B);
        return (A*Sunset+B*std::sin(Sunset))/Pi;
    }

    // Preserve the baked equinox climatology. The thermal response damps oceans.
    inline double Seasonal(double Latitude,double Declination,double Response,double EquilibriumK)
    {
        return (Daily(Latitude,Declination)-std::cos(Latitude)/Pi)*Response*EquilibriumK*.5;
    }
}
