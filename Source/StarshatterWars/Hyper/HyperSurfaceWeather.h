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

    // Forecast bases are local metres AGL. UE measures the shell from the
    // atmosphere's reference sphere, so convert at the observer, never the aircraft.
    inline FCloudLayer SurfaceLayer(const FPlanetClimateSample& Climate, const Weather& W, double Ground)
    {
        FCloudLayer Layer = CloudLayer(Climate,W.Ceiling());
        if (!Layer.bVisible) return Layer;
        if (W.FrontStrength() >= 0.)
        {
            const float Moist = float(FMath::Clamp(W.RelativeHumidity(),0.,1.));
            const float Cover = float(FMath::Clamp(W.CloudCover(),0.,1.));
            switch (Climate.WeatherState)
            {
            case Weather::FOG: Layer.BaseMetres = 250.f; break;
            case Weather::STORM: Layer.BaseMetres = FMath::Lerp(1500.f,450.f,Moist); break;
            case Weather::OVERCAST: Layer.BaseMetres = FMath::Lerp(2200.f,750.f,Moist); break;
            case Weather::MODERATE_CLOUDS: Layer.BaseMetres = FMath::Lerp(4800.f,2400.f,Cover); break;
            case Weather::HIGH_CLOUDS: Layer.BaseMetres = FMath::Lerp(10500.f,8000.f,float(FMath::Clamp(W.CirrusCover(),0.,1.))); break;
            default: break;
            }
        }
        Layer.BaseMetres = FMath::Max(1.f, Layer.BaseMetres + float(Ground));
        return Layer;
    }

    // Apply once to a fresh climate sample, after local terrain adjustments.
    inline void ApplyForecast(FPlanetClimateSample& Climate, const Weather& Conditions)
    {
        const double Front = Conditions.FrontStrength();
        const auto Family = HyperBiomes::Match(Climate.Biome);
        if (Front < 0. || !Family.HasSurfaceWeather()) return;
        Climate.WeatherState = Conditions.State();
        Climate.Humidity = FMath::Lerp(Climate.Humidity, Conditions.RelativeHumidity(), .6);
        Climate.Fog = FMath::Lerp(Climate.Fog, .70 * Front, .55);
        Climate.Sunlight *= 1. - .15 * Front - .10 * Conditions.CloudCover() - .05 * Conditions.CirrusCover();
        const bool bDry = Conditions.IsDust() || Family.Has(HyperBiomes::EFamily::Desert);
        const bool bSnow = Climate.TemperatureCelsius <= 1.;
        Climate.Precipitation = ESurfacePrecipitation::None;
        if (Climate.WeatherState == Weather::STORM)
            Climate.Precipitation = bDry ? ESurfacePrecipitation::Sand :
                bSnow ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::HeavyRain;
        else if (Climate.WeatherState == Weather::OVERCAST && !bDry && Climate.Humidity > .56)
            Climate.Precipitation = bSnow ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::Rain;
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
