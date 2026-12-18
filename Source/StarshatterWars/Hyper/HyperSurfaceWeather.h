#pragma once

#include "HyperPlanetClimate.h"
#include "HyperBiomes.h"

// Continuous terrain channels describe the ground. Mission weather owns the
// current storm, cloud ceiling and visibility. Never seed terrain from weather.
namespace HyperSurfaceWeather
{
    struct FCloudLayer
    {
        bool bVisible;
        float BaseMetres;
        float DepthMetres;
        float SampleScale;
    };

    inline FCloudLayer CloudLayer(const FPlanetClimateSample& Climate, double Ceiling)
    {
        if (!HyperBiomes::Match(Climate.Biome).HasSurfaceWeather())
            return {false,0,0,0};
        const float Base = Ceiling > 0 ? float(FMath::Clamp(Ceiling,250.,14000.)) : 4000.f;
        const float Moist = float(FMath::Clamp(Climate.Humidity,0.,1.));
        switch (Climate.WeatherState)
        {
        case Weather::HIGH_CLOUDS: return {true,9000.f,1500.f,.5f};
        case Weather::MODERATE_CLOUDS: return {true,Base,2500.f+2000.f*Moist,.65f};
        case Weather::OVERCAST: return {true,Base,4000.f+3000.f*Moist,.8f};
        case Weather::FOG: return {true,Base,2200.f,.5f};
        case Weather::STORM: return {true,Base,7000.f+3000.f*Moist,1.f};
        default: return {false,0,0,0};
        }
    }

    inline void ApplyLocalClimate(FPlanetClimateSample& Climate, float Warmth, float Moisture)
    {
        if (!FMath::IsFinite(Warmth) || !FMath::IsFinite(Moisture) ||
            !HyperBiomes::Match(Climate.Biome).HasSurfaceWeather()) return;
        Climate.Humidity = FMath::Lerp(Climate.Humidity, FMath::Clamp(double(Moisture),0.,1.),.5);
        // Invert the normalized thermal channel. Retain Hyper's diurnal and seasonal variation.
        Climate.TemperatureCelsius = FMath::Lerp(Climate.TemperatureCelsius,
            (FMath::Clamp(double(Warmth),0.,1.)-.5)*60.,.25);
        const bool bSnow = Climate.TemperatureCelsius <= 1.;
        if (Climate.WeatherState == Weather::STORM)
            Climate.Precipitation = HyperBiomes::Match(Climate.Biome).Has(HyperBiomes::EFamily::Desert) ? ESurfacePrecipitation::Sand :
                bSnow ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::HeavyRain;
        else if (Climate.WeatherState == Weather::OVERCAST)
            Climate.Precipitation = Climate.Humidity <= .56 ? ESurfacePrecipitation::None :
                bSnow ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::Rain;
    }
}
