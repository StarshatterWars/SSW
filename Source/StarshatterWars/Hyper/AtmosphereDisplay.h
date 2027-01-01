#pragma once
#include "HyperClimateData.h"
#include "OrbitalCalendar.h"
#include "StarSystem.h"
#include "FractalVerseSubsystem.h"
#include "Engine/GameInstance.h"

namespace AtmosphereDisplay
{
    inline FString Date(const UGameInstance* Instance,const FString& BodyName,double Year,double E,double SolarHour,bool Marakan)
    {
        const auto* Verse=Instance ? Instance->GetSubsystem<UFractalVerseSubsystem>() : nullptr;
        const double Elapsed=Verse ? Verse->OrbitClockSeconds() : StarSystem::GetSimulationTime();
        if (Elapsed<0.) return TEXT("Synchronizing clock");
        if (BodyName.Equals(TEXT("Jarnell"),ESearchCase::IgnoreCase))
            return (FDateTime(2228,1,1)+FTimespan::FromSeconds(Elapsed)).ToString(TEXT("%Y-%m-%d"));
        const double Phase=StarSystem::GetStardate()-StarSystem::GetSimulationTime();
        const auto Local=OrbitalCalendar::At(Elapsed,Phase,Year,E,SolarHour*24.);
        if (!Local.Month) return TEXT("");
        // Marakan civil names are independent of the orbital calculation.
        static constexpr const TCHAR* Rites[]={
            TEXT("Sacramentum"),TEXT("Inauguratio"),TEXT("Velum"),TEXT("Curia"),
            TEXT("Ascensus"),TEXT("Solium"),TEXT("Sol Aureus"),TEXT("Classis"),
            TEXT("Tributum"),TEXT("Vigilia"),TEXT("Memoria"),TEXT("Renovatio")};
        FString Label=Marakan
            ? FString::Printf(TEXT("Y%lld %s"),int64(Local.Year),Rites[Local.Month-1])
            : FString::Printf(TEXT("Y%lld M%02d"),int64(Local.Year),Local.Month);
        if (Local.Day) Label+=FString::Printf(TEXT(" D%02lld"),int64(Local.Day));
        return Label;
    }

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
