#pragma once
#include <cmath>

namespace FieldPressure
{
    struct Reading
    {
        double StationHpa=0., AltimeterHpa=0.;
        double InchesHg() const { return AltimeterHpa/33.8638866667; }
    };

    // Saturation vapour pressure in hPa over liquid water or ice.
    inline double Saturation(double C)
    {
        if(C < -100.) return 0.;
        return C<0. ? 6.112*std::exp(22.46*C/(272.62+C)) : 6.112*std::exp(17.62*C/(243.12+C));
    }

    struct Parcel
    {
        double Relative=0., VapourKgPerKg=0., CondensedKgPerKg=0.;
    };

    // Preserve mixing ratio during lift until saturation, then keep the excess as condensate.
    inline Parcel Lift(double SourceRH,double SourceC,double SourceHpa,double LocalC,double LocalHpa)
    {
        if(!(SourceHpa>0. && LocalHpa>0. && SourceRH>0.)) return {};
        const double E=SourceRH*Saturation(SourceC);
        if(!(E>0. && E<SourceHpa)) return {};
        const double Ratio=.622*E/(SourceHpa-E);
        const double Vapour=LocalHpa*Ratio/(.622+Ratio);
        const double Limit=Saturation(LocalC);
        if(Vapour<=Limit) return {Vapour/Limit,Ratio,0.};
        const double Saturated=.622*Limit/(LocalHpa-Limit);
        return {1.,Saturated,Ratio-Saturated};
    }

    // Dry-air troposphere. Integrate the lapse rate from datum to the runway
    // in local gravity. Reduce QFE using a standard 15 C datum for the instrument.
    inline Reading Calculate(double Gravity,double RadiusM,double ElevationM,double Celsius,
                             double DatumHpa,double Gas,double WeatherAnomalyHpa)
    {
        constexpr double Lapse=.0065, Reference=288.15;
        if (!(Gravity>0. && RadiusM>0. && DatumHpa>0. && Gas>0. && ElevationM>-RadiusM)) return {};
        const double Height=ElevationM/(1.+ElevationM/RadiusM);
        const double FieldK=Celsius+273.15;
        const double DatumK=FieldK+Height*Lapse;
        if (!(FieldK>0. && DatumK>0. && Reference>Height*Lapse)) return {};
        const double Datum=DatumHpa*(1.+WeatherAnomalyHpa/1013.25);
        const double Exponent=Gravity/(Gas*Lapse);
        const double Station=Datum*std::pow(FieldK/DatumK,Exponent);
        const double Setting=Station/std::pow(1.-Lapse*Height/Reference,Exponent);
        if (!(Station>0. && Setting>0. && std::isfinite(Station) && std::isfinite(Setting))) return {};
        return {Station,Setting};
    }
}
