#pragma once
#include "ForecastClouds.h"
#include "RegionalWeather.h"
#include "Terrain.h"
#include "FieldPressure.h"
#include "StarSystem.h"
#include "Orbital.h"
#include "TerrainRegion.h"
#include "HyperSurfaceWeather.h"

namespace AirfieldATIS
{
    inline int32 WindFrom(const FVector& Wind)
    {
        const int32 Bearing=(FMath::RoundToInt(FMath::RadiansToDegrees(FMath::Atan2(-Wind.Z,-Wind.X)))+360)%360;
        return Bearing ? Bearing : 360;
    }

    inline FString WindLine(const FVector& NorthUpEast)
    {
        const double Speed=FVector2D(NorthUpEast.X,NorthUpEast.Z).Size();
        if (Speed<.5) return TEXT("WIND CALM");
        const int32 From=WindFrom(NorthUpEast);
        return FString::Printf(TEXT("WIND %03d / %d KT"),From,FMath::RoundToInt(Speed*1.94384449));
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

    inline FString Information(int64 SolarHour)
    {
        static constexpr const TCHAR* Codes[]={TEXT("Alpha"),TEXT("Bravo"),TEXT("Charlie"),TEXT("Delta"),TEXT("Echo"),TEXT("Foxtrot"),
            TEXT("Golf"),TEXT("Hotel"),TEXT("India"),TEXT("Juliett"),TEXT("Kilo"),TEXT("Lima"),TEXT("Mike"),TEXT("November"),
            TEXT("Oscar"),TEXT("Papa"),TEXT("Quebec"),TEXT("Romeo"),TEXT("Sierra"),TEXT("Tango"),TEXT("Uniform"),TEXT("Victor"),
            TEXT("Whiskey"),TEXT("Xray"),TEXT("Yankee"),TEXT("Zulu")};
        return Codes[SolarHour%26];
    }

    inline TArray<FString> Transmission(const Weather& W,const FPlanetClimateSample& Sample,
        const FieldPressure::Reading& Reading,int64 Seconds,int64 SolarHour,const FString& RunwayName,TArray<FString>& Clips)
    {
        Clips.Reset();
        auto Number=[&](int32 Value,int32 Width=1)
        {
            if(Value<0) Clips.Add(TEXT("minus"));
            const FString Digits=FString::FromInt(FMath::Abs(Value));
            for(int32 I=Digits.Len(); I<Width; ++I) Clips.Add(TEXT("digit_0"));
            for(TCHAR Digit:Digits) Clips.Add(FString::Printf(TEXT("digit_%c"),Digit));
        };
        const FString Code=Information(SolarHour);
        const int32 Minutes=int32((Seconds/60)%1440);
        const int32 Clock=Minutes/60*100+Minutes%60;
        Clips.Add(TEXT("airfield_information")); Clips.Add(Code.ToLower()); Number(Clock,4); Clips.Add(TEXT("zulu_time"));
        TArray<FString> Lines={FString::Printf(TEXT("INFO %s  %04dZ"),*Code.ToUpper(),Clock)};
        if(Reading.StationHpa>0.)
        {
            const FVector Wind=W.WindAtHeight(0.);
            const FString WindText=WindLine(Wind);
            Lines.Add(WindText);
            Clips.Add(TEXT("wind"));
            if(WindText.EndsWith(TEXT("CALM"))) Clips.Add(TEXT("calm"));
            else
            {
                Number(WindFrom(Wind),3); Clips.Add(TEXT("at"));
                Number(FMath::RoundToInt(FVector2D(Wind.X,Wind.Z).Size()*1.94384449)); Clips.Add(TEXT("knots"));
            }
            // SSW stores a visibility fraction, not a surveyed visual range.
            const int32 Miles=FMath::Clamp(FMath::RoundToInt(W.Visibility()*10.*(1.-.9*FMath::Clamp(Sample.Fog,0.,1.))),1,10);
            Lines.Add(FString::Printf(TEXT("VIS ~%d SM  %s"),Miles,*Bulletin(W,Sample)[2]));
            Clips.Add(TEXT("visibility")); Number(Miles); Clips.Add(Miles==1?TEXT("mile"):TEXT("miles"));
            using P=ESurfacePrecipitation;
            if(Sample.WeatherState==Weather::STORM) Clips.Add(TEXT("thunderstorm"));
            if(Sample.WeatherState==Weather::FOG) Clips.Add(TEXT("fog"));
            if(Sample.Precipitation==P::Snow) Clips.Add(TEXT("snow"));
            if(Sample.Precipitation==P::Sand) Clips.Add(TEXT("dust"));
            if(Sample.Precipitation==P::Rain) Clips.Add(TEXT("rain"));
            if(Sample.Precipitation==P::HeavyRain) Clips.Add(TEXT("heavy_rain"));
            const auto Column=ForecastClouds::ForSite(Sample,W);
            if(!Column.Count) Clips.Add(TEXT("sky_clear"));
            for(int32 I=0;I<Column.Count;++I)
            {
                const auto& Layer=Column.Layers[I];
                const int32 Hundreds=FMath::Max(1,FMath::RoundToInt(Layer.BaseAGL/30.48));
                const FString Cover=Layer.Coverage<.3125?TEXT("few"):Layer.Coverage<.5625?TEXT("scattered"):
                    Layer.Coverage<.9375?TEXT("broken"):TEXT("overcast");
                Lines.Add(FString::Printf(TEXT("%s %d FT AGL"),*Cover.ToUpper(),Hundreds*100));
                if(Layer.Coverage>=.5625) Clips.Add(TEXT("ceiling"));
                if(Hundreds>=10){Number(Hundreds/10);Clips.Add(TEXT("thousand"));}
                if(Hundreds%10){Number(Hundreds%10);Clips.Add(TEXT("hundred"));}
                Clips.Add(Cover);
            }
            const int32 Temp=FMath::RoundToInt(Sample.TemperatureCelsius);
            Clips.Add(TEXT("temperature")); Number(Temp); Clips.Add(TEXT("dew_point"));
            FString Dew=TEXT("N/A");
            if(Sample.Humidity>0. && Temp>=-80 && Temp<=60)
            {
                const double T=Sample.TemperatureCelsius;
                // Convert the local ice/liquid saturation basis back to a liquid-water dew point.
                const double Gamma=FMath::Loge(FMath::Min(1.,Sample.Humidity)*FieldPressure::Saturation(T)/6.112);
                const int32 D=FMath::RoundToInt(243.12*Gamma/(17.62-Gamma));
                Dew=FString::FromInt(D); Number(D);
            }
            else Clips.Add(TEXT("unavailable"));
            Lines.Add(FString::Printf(TEXT("TEMP %d  DEW %s C"),Temp,*Dew));
            Clips.Add(TEXT("altimeter"));
            const int32 Setting=FMath::RoundToInt(Reading.InchesHg()*100.);
            if(Setting>0 && Setting<=9999)
            {
                Number(Setting,4);
                Lines.Add(FString::Printf(TEXT("ALT %02d.%02d INHG"),Setting/100,Setting%100));
            }
            else
            {
                Number(FMath::RoundToInt(Reading.AltimeterHpa)); Clips.Add(TEXT("hectopascals"));
                Lines.Add(FString::Printf(TEXT("ALT %.0f HPA"),Reading.AltimeterHpa));
            }
            Lines.Add(FString::Printf(TEXT("QFE %.1f HPA EST"),Reading.StationHpa));
        }
        else { Clips.Add(TEXT("altimeter_unavailable")); Lines.Add(TEXT("ALT UNAVAILABLE")); }
        const int32 Runway=RunwayName.StartsWith(TEXT("Runway ")) ? FCString::Atoi(*RunwayName.Mid(7)) : 0;
        if(Runway>=1 && Runway<=36)
        {
            Clips.Add(TEXT("runway")); Number(Runway,2);
            if(RunwayName.EndsWith(TEXT("L"))) Clips.Add(TEXT("left"));
            if(RunwayName.EndsWith(TEXT("R"))) Clips.Add(TEXT("right"));
            Clips.Add(TEXT("in_use"));
            Lines.Add(RunwayName.ToUpper()+TEXT(" IN USE"));
        }
        Clips.Add(TEXT("advise")); Clips.Add(Code.ToLower());
        return Lines;
    }

    inline TArray<FString> Observe(Terrain& Model,const FVector& Point,const FString& RunwayName=FString(),TArray<FString>* Audio=nullptr,const FString& FieldName=FString())
    {
        auto* Region=Model.GetRegion();
        if (!Region) return {};
        const double Ground=Model.Height(Point.X,Point.Z);
        Weather Forecast;
        const FVector2D Site(Point.X,Point.Z);
        const Weather& W=Region->ForecastAtSite(Site,Ground,Forecast) ? Forecast : Region->GetWeather();
        auto Sample=HyperPlanetClimate::Sample(*Region,Site,Ground,0.,Model.BakedCell(Point.X,Point.Z));
        HyperSurfaceWeather::ApplyForecast(Sample,W);
        if(W.FrontStrength()>=0.) Sample.Humidity=W.RelativeHumidity();
        TArray<FString> Clips;
        const auto* System=Region->System();
        const auto* Parent=Region->Primary();
        if(!System || !Parent) return {};
        const auto Survey=UHyperClimateLibrary::GetPlanetSurvey(UTF8_TO_TCHAR(System->GetName()),UTF8_TO_TCHAR(Parent->GetName()));
        const double Seconds=FMath::Max(0.,FRegionalWeather::Time(*Region));
        const int64 SolarHour=Survey.SolarHourSeconds>0. ? int64(Seconds/Survey.SolarHourSeconds) : 0;
        const double Anomaly=W.FrontStrength()>=0. ? W.PressureOffset() : Sample.WeatherState==Weather::STORM?-18.:
            Sample.WeatherState==Weather::OVERCAST?-6.:Sample.WeatherState==Weather::CLEAR?4.:0.;
        const auto Reading=Survey.AtmosphereType==EAtmosphereType::GasGiant ||
            Survey.AtmosphereType==EAtmosphereType::Unknown || Survey.AtmosphereType==EAtmosphereType::Airless
            ? FieldPressure::Reading{} : FieldPressure::Calculate(Survey.GravityMps2,Survey.RadiusMetres,Ground,
                Sample.TemperatureCelsius,Survey.DatumHpa,Survey.SpecificGasConstant,Anomaly);
        auto Lines=Transmission(W,Sample,Reading,int64(Seconds),SolarHour,RunwayName,Clips);
        if(Survey.bRequiresSealedHabitat) Lines.Add(TEXT("SEALED HABITAT REQD"));
        if(Audio)
        {
            FString SiteKey=FieldName.IsEmpty()?FString(UTF8_TO_TCHAR(Region->GetName())):FieldName;
            SiteKey.RemoveFromEnd(TEXT(" Base"));
            SiteKey.ToLowerInline();
            for(TCHAR& Ch:SiteKey) if(!FChar::IsAlnum(Ch)) Ch=TEXT('_');
            Clips.Insert(TEXT("site_")+SiteKey,0);
            *Audio=MoveTemp(Clips);
        }
        return Lines;
    }
}
