#pragma once
#include "ForecastClouds.h"
#include "Terrain.h"
#include "TerrainRegion.h"
#include "HyperSurfaceWeather.h"

namespace AirfieldATIS
{
    inline FString WindLine(const FVector& NorthUpEast)
    {
        const double Speed=FVector2D(NorthUpEast.X,NorthUpEast.Z).Size();
        if (Speed<.5) return TEXT("WIND CALM");
        const int32 From=(FMath::RoundToInt(FMath::RadiansToDegrees(FMath::Atan2(-NorthUpEast.Z,-NorthUpEast.X)))+360)%360;
        return FString::Printf(TEXT("WIND %03d / %d KT"),From ? From : 360,FMath::RoundToInt(Speed*1.94384449));
    }

    inline TArray<FString> Bulletin(const Weather& W,const FPlanetClimateSample& Sample)
    {
        using P=ESurfacePrecipitation;
        const int32 Minutes=FMath::FloorToInt(Sample.LocalHour*60.)%1440;
        TArray<FString> Lines={
            FString::Printf(TEXT("%02d%02d LOCAL   %.1f C"),Minutes/60,Minutes%60,Sample.TemperatureCelsius),
            WindLine(W.WindAtHeight(0.))};
        FString Conditions;
        switch (Sample.WeatherState)
        {
        case Weather::STORM: Conditions=TEXT("STORM"); break;
        case Weather::FOG: Conditions=TEXT("FOG"); break;
        case Weather::OVERCAST: Conditions=TEXT("OVERCAST"); break;
        case Weather::MODERATE_CLOUDS: Conditions=TEXT("CLOUDY"); break;
        case Weather::HIGH_CLOUDS: Conditions=TEXT("HIGH CLOUDS"); break;
        default: Conditions=TEXT("CLEAR"); break;
        }
        if (Sample.Precipitation==P::Snow) Conditions+=TEXT(" / SNOW");
        if (Sample.Precipitation==P::Sand) Conditions+=TEXT(" / DUST");
        if (Sample.Precipitation==P::Rain || Sample.Precipitation==P::HeavyRain) Conditions+=TEXT(" / RAIN");
        Lines.Add(Conditions);
        const auto Column=ForecastClouds::ForSite(Sample,W);
        constexpr const TCHAR* Types[]={TEXT("ST"),TEXT("CU"),TEXT("AS"),TEXT("CI"),TEXT("CB")};
        for (int32 I=0;I<Column.Count;++I)
        {
            const auto& L=Column.Layers[I];
            Lines.Add(FString::Printf(TEXT("%s %d M AGL"),Types[int32(L.Type)],FMath::RoundToInt(L.BaseAGL)));
        }
        return Lines;
    }

    inline TArray<FString> Observe(Terrain& Model,const FVector& Point)
    {
        auto* Region=Model.GetRegion();
        if (!Region) return {};
        const double Ground=Model.Height(Point.X,Point.Z);
        Weather Forecast;
        const FVector2D Site(Point.X,Point.Z);
        const Weather& W=Region->ForecastAtSite(Site,Ground,Forecast) ? Forecast : Region->GetWeather();
        auto Sample=HyperPlanetClimate::Sample(*Region,Site,Ground,0.,Model.BakedCell(Point.X,Point.Z));
        HyperSurfaceWeather::ApplyForecast(Sample,W);
        return Bulletin(W,Sample);
    }
}
