#pragma once
#include "HyperClimateData.h"

namespace AtmosphereDisplay
{
    inline FString Pressure(const FPlanetSurvey& S)
    {
        using E=EAtmosphereType;
        if(S.AtmosphereType==E::Airless) return TEXT("Airless - vacuum");
        if(S.AtmosphereType==E::Unknown) return TEXT("No atmosphere survey");
        if(S.AtmosphereType==E::GasGiant) return TEXT("Gas giant - 1 bar level");
        FString Type=StaticEnum<E>()->GetNameStringByValue(static_cast<int64>(S.AtmosphereType));
        Type.ReplaceInline(TEXT("VeryThin"),TEXT("Very thin"));
        Type.ReplaceInline(TEXT("VeryDense"),TEXT("Very dense"));
        Type.ReplaceInline(TEXT("ExtremelyDense"),TEXT("Extremely dense"));
        return FString::Printf(TEXT("%s / %.1f hPa"),*Type,S.DatumHpa);
    }

    inline FString Climate(const FPlanetSurvey& S)
    {
        FString Line=FString::Printf(TEXT("%.2f g"),S.GravityMps2/9.80665);
        if(S.DatumHpa>0. && S.AtmosphereType!=EAtmosphereType::GasGiant)
            Line+=FString::Printf(TEXT(" / %.0f%% RH"),100.*S.MeanHumidity);
        return Line;
    }

    inline FString Day(const FPlanetSurvey& S)
    {
        return FString::Printf(TEXT("Solar day %.2f h"),S.SolarHourSeconds/150.);
    }
}
