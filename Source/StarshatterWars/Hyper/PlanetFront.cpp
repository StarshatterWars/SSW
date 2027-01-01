#include "PlanetFront.h"
#include "RegionalWeather.h"
#include "TerrainRegion.h"
#include "Terrain.h"
#include "OrbitalBody.h"
#include "HyperPlanetClimate.h"
#include "HyperBiomes.h"
#include "Misc/Crc.h"

void TerrainRegion::UpdateWeatherObserver(const FVector& Position, const Terrain& Ground)
{
    const FVector2D NorthEast(Position.X,Position.Z);
    if (Position.ContainsNaN() || (WeatherTime.IsSet() &&
        (WeatherPosition-NorthEast).SizeSquared()<10000. &&
        FMath::Abs(FRegionalWeather::Time(*this)-WeatherTime.GetValue())<10.)) return;
    RefreshWeather(NorthEast,Ground.Height(Position.X,Position.Z));
}

void TerrainRegion::RefreshWeather(FVector2D NorthEast, double Elevation)
{
    const double Now = FRegionalWeather::Time(*this);
    if (WeatherTime.IsSet() && FMath::Abs(Now - WeatherTime.GetValue()) < 10. &&
        (WeatherPosition - NorthEast).SizeSquared() < 10000. && FMath::Abs(Elevation - WeatherElevation) < 50.)
        return;
    WeatherTime = Now;
    WeatherPosition = NorthEast;
    WeatherElevation = Elevation;
    if (!ForecastAtSite(NorthEast,Elevation,weather)) weather.Update();
}

// A remote weather query must not relocate the pilot forecast or advance scripted weather.
bool TerrainRegion::ForecastAtSite(FVector2D NorthEast,double Elevation,Weather& Out) const
{
    const double Now=FRegionalWeather::Time(*this);
    if (weather_profile == TEXT("Clear"))
    {
        Out.ApplyState(Weather::CLEAR);
        return true;
    }
    if (!system || !primary || primary->Radius() <= 0. || weather_profile.IsEmpty() ||
        weather_profile == TEXT("Scripted"))
    {
        return false;
    }

    FString SystemName(UTF8_TO_TCHAR(system->GetName()));
    SystemName.RemoveFromEnd(TEXT(" System"));
    const FString BodyName(UTF8_TO_TCHAR(primary->GetName()));
    const auto Survey = UHyperClimateLibrary::GetPlanetSurvey(SystemName, BodyName);
    if (Survey.Classification == EPlanetSurveyClass::Unknown)
    {
        return false;
    }
    const auto Climate = HyperPlanetClimate::Sample(*this, NorthEast, Elevation, 0.);
    if (Survey.AtmosphereType==EAtmosphereType::Airless || !HyperBiomes::Match(Climate.Biome).HasSurfaceWeather() ||
        Survey.Classification == EPlanetSurveyClass::D || Survey.Classification == EPlanetSurveyClass::J)
    {
        Out.ApplyState(Weather::CLEAR);
        return true;
    }
    // Use the actual WorldScape approach basis when a site is anchored.
    // Unanchored bases have an authored latitude and a zero reference meridian.
    const FVector Meridian(FMath::Cos(Climate.SiteLatitudeRadians),0.,FMath::Sin(Climate.SiteLatitudeRadians));
    const FVector Anchor = SurfaceSiteOffset.Get(Meridian).GetSafeNormal();
    const double RadiusMetres = primary->Radius();
    FVector Point = PlanetFront::SurfacePoint(Anchor, RadiusMetres, FVector2D(NorthEast.Y, NorthEast.X));
    if (HasSurfaceSite() && NorthEast.SizeSquared() > 1.e-8)
    {
        const FVector Along = SurfaceVectorToOrbital(FVector(NorthEast.X,0.,NorthEast.Y)).GetSafeNormal();
        const double Angle = NorthEast.Size() / RadiusMetres;
        if (!Along.IsNearlyZero()) Point = Anchor * FMath::Cos(Angle) + Along * FMath::Sin(Angle);
    }
    const uint32 Seed = FCrc::StrCrc32(*(SystemName + TEXT("/") + BodyName));
    const bool Dust=weather_profile.Contains(TEXT("Dust")) || Survey.Classification==EPlanetSurveyClass::H;
    const double Rate=primary->Rotation()>0. ? (primary->Retrograde() ? -1. : 1.)*UE_DOUBLE_TWO_PI/primary->Rotation() : 0.;
    const FVector North(-Meridian.Z,0.,Meridian.X);
    // The authored terrain basis can rotate independently of geographic north.
    const double Longitude=FMath::Atan2(Anchor.Y,Anchor.X)+(Climate.LocalHour-12.)*UE_DOUBLE_TWO_PI/24.;
    const double CosDec=FMath::Cos(Climate.SolarDeclination);
    const FVector Sun(FMath::Cos(Longitude)*CosDec,FMath::Sin(Longitude)*CosDec,FMath::Sin(Climate.SolarDeclination));
    Weather::FForcing Input{Seed,RadiusMetres,Now,Rate,Climate.Humidity,Climate.TemperatureCelsius,
        Climate.SolarDeclination,Sun,Dust,Survey.DatumHpa,Survey.GravityMps2,Survey.SpecificGasConstant,Survey.MeanCelsius};
    if (const auto* Shared=FRegionalWeather::ForSite(*this))
    {
        Input.Seed=Shared->Seed;
        Input.Time=Shared->Seconds;
        Input.Rate=Shared->SpinRate;
        Input.Declination=Shared->Declination;
        Input.DatumHpa=Shared->Pressure;
        Input.Gravity=Shared->Gravity;
        Input.GasConstant=Shared->GasConstant;
        Input.SourceCelsius=Shared->Celsius;
    }
    auto Front=Weather::ForecastAt(Input,Point,Elevation);
    const auto ToSurface=[&](FVector V)
    {
        return HasSurfaceSite() ? OrbitalVectorToSurface(V) : FVector(FVector::DotProduct(North,V),0.,-V.Y);
    };
    Front.WindMps=ToSurface(Front.WindMps);
    Front.UpperWindMps=ToSurface(Front.UpperWindMps);
    Out.ApplyForecast(Front,Dust);
    return true;
}
