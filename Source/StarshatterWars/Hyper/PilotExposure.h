#pragma once
#include "HyperPlanetClimate.h"

namespace PilotExposure
{
    // Wet fabric still cools the pilot after precipitation stops.
    inline float Droplets(float Wetness, const FPlanetClimateSample* Ground, bool Swimming)
    {
        if (Swimming || !Ground) return Wetness;
        return FMath::Min(Wetness,Ground->RainExposure());
    }

    inline float Opacity(int32 Layer, float Severity)
    {
        constexpr float Scale[]={.60f,.40f,.48f,.50f,.30f};
        return Layer>=0 && Layer<UE_ARRAY_COUNT(Scale) && FMath::IsFinite(Severity)
            ? FMath::Clamp(Severity,0.f,1.f)*Scale[Layer] : 0.f;
    }

    constexpr float Cold=7.f, Hot=28.f;
    inline void ThermalStep(float Celsius, float& ColdPercent, float& Heat)
    {
        ColdPercent=FMath::Clamp(ColdPercent+(Celsius<Cold ? (Cold-Celsius)*.08f : -.4f),0.f,100.f);
        Heat=FMath::Clamp(Heat+(Celsius>Hot ? (Celsius-Hot)*.0008f : -.015f),0.f,1.f);
    }

    inline float IllnessStep(float Current, float Food, float Water, float StimLoad)
    {
        const float Deprivation=FMath::Clamp((15.f-FMath::Min(Food,Water))/15.f,0.f,1.f);
        return FMath::Max3(FMath::Max(0.f,Current-.005f),Deprivation,FMath::Clamp(StimLoad-1.f,0.f,1.f));
    }
}
