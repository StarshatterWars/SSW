#pragma once
#include "CoreMinimal.h"
#include "HyperPlanetClimate.h"
#include "AltitudeWeather.h"

namespace ForecastClouds
{
    enum class EType : uint8 { Stratus, Cumulus, Altostratus, Cirrus, Cumulonimbus };
    struct FBand
    {
        EType Type;
        float BaseAGL, Depth, Coverage;
        float Density(float Height) const
        {
            const float T=(Height-BaseAGL)/Depth;
            if (T<=0 || T>=1) return 0;
            const float Top=Type==EType::Cumulus ? .38f : .75f;
            return Coverage*FMath::SmoothStep(0.f,.13f,T)*(1.f-FMath::SmoothStep(Top,1.f,T));
        }
    };
    struct FColumn
    {
        FBand Layers[3]{};
        int32 Count=0;
        float Base=0,Top=0;
        void Add(EType Type,float Altitude,float Depth,float Coverage)
        {
            if (Coverage<.025f || Count>=3) return;
            Layers[Count++]={Type,Altitude,Depth,FMath::Min(Coverage,1.f)};
            Base=Count==1 ? Altitude : FMath::Min(Base,Altitude);
            Top=FMath::Max(Top,Altitude+Depth);
        }
        float Density(float Height) const
        {
            float D=0;
            for (int32 I=0;I<Count;++I) D=FMath::Max(D,Layers[I].Density(Height));
            return D;
        }
    };

    // Surface and orbit use the same forecast, independent of frame rate.
    inline FColumn Generate(Weather::STATE State,double Cover,double Humidity,double Cirrus,double Strength,double Ceiling=0.)
    {
        FColumn C;
        const float H=FMath::Clamp(float(Humidity),0.f,1.f);
        const float Low=FMath::Clamp(float(Cover),0.f,1.f);
        const float Ice=FMath::Clamp(float(Cirrus),0.f,1.f);
        const auto Base=[Ceiling](float Value){return Ceiling>0. ? float(FMath::Clamp(Ceiling,250.,14000.)) : Value;};
        switch (State)
        {
        case Weather::FOG:
            C.Add(EType::Stratus,Base(250.f),550.f,.75f);
            break;
        case Weather::STORM:
            C.Add(EType::Cumulonimbus,Base(1500.f-1050.f*H),7000.f+3000.f*H,.98f);
            break;
        case Weather::OVERCAST:
            C.Add(EType::Stratus,Base(2200.f-1450.f*H),900.f+650.f*H,FMath::Max(.73f,Low));
            C.Add(EType::Altostratus,FMath::Max(C.Top+550.f,3800.f),1550.f,.4f+.35f*H);
            break;
        case Weather::MODERATE_CLOUDS:
            C.Add(EType::Cumulus,Base(4800.f-2400.f*Low),1150.f+1150.f*H,FMath::Max(.45f,Low));
            if (Strength>.25) C.Add(EType::Altostratus,FMath::Max(C.Top+450.f,5600.f),950.f,.34f);
            break;
        case Weather::HIGH_CLOUDS: break;
        default: return C;
        }
        const float High=State==Weather::HIGH_CLOUDS ? FMath::Max(.3f,FMath::Max(Ice,Low)) : Ice;
        C.Add(EType::Cirrus,FMath::Max(C.Top+400.f,10500.f-2500.f*Ice),1100.f,High);
        return C;
    }

    inline FColumn ForSite(const FPlanetClimateSample& Climate,const Weather& W)
    {
        return Generate(Climate.WeatherState,W.CloudCover(),W.RelativeHumidity(),W.CirrusCover(),
            W.FrontStrength(),W.FrontStrength()<0. ? W.Ceiling() : 0.);
    }

    inline ESurfacePrecipitation AtAltitude(const FPlanetClimateSample& Climate,const FColumn& Sky,double AGL)
    {
        using P=ESurfacePrecipitation;
        const P Source=Climate.Precipitation;
        if (Source==P::None) return P::None;
        if (Source==P::Sand) return AGL<1200. ? P::Sand : P::None;
        for (int32 I=0;I<Sky.Count;++I)
        {
            const auto& Cloud=Sky.Layers[I];
            if (Cloud.Type==EType::Cirrus || Cloud.Type==EType::Altostratus) continue;
            if (AGL>=Cloud.BaseAGL+.9*Cloud.Depth) return P::None;
            const double Cold=AltitudeWeather::SnowFraction(AltitudeWeather::OutsideAir(Climate.TemperatureCelsius,AGL));
            return Cold>=.5 ? P::Snow : Source;
        }
        return P::None;
    }

    inline FVector WindUE(const Weather& W,double Height)
    {
        const FVector V=W.WindAtHeight(Height);
        return FVector(V.Z,V.X,0.);
    }
}
