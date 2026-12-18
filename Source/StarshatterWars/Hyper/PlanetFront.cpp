#include "PlanetFront.h"
#include "TerrainRegion.h"
#include "OrbitalBody.h"
#include "HyperPlanetClimate.h"
#include "HyperBiomes.h"
#include "Misc/Crc.h"

void TerrainRegion::RefreshWeather(FVector2D NorthEast, double Elevation)
{
    const double Now = StarSystem::GetStardate();
    if (WeatherTime.IsSet() && FMath::Abs(Now - WeatherTime.GetValue()) < 10. &&
        (WeatherPosition - NorthEast).SizeSquared() < 10000. && FMath::Abs(Elevation - WeatherElevation) < 50.)
        return;
    WeatherTime = Now;
    WeatherPosition = NorthEast;
    WeatherElevation = Elevation;
    WeatherStrength = -1.;
    WeatherWind = FVector::ZeroVector;
    if (weather_profile == TEXT("Clear"))
    {
        weather.ApplyState(Weather::CLEAR);
        return;
    }
    if (!system || !primary || primary->Radius() <= 0. || weather_profile.IsEmpty() ||
        weather_profile == TEXT("Scripted"))
    {
        weather.Update();
        return;
    }

    FString SystemName(UTF8_TO_TCHAR(system->GetName()));
    SystemName.RemoveFromEnd(TEXT(" System"));
    const FString BodyName(UTF8_TO_TCHAR(primary->GetName()));
    const auto Survey = UHyperClimateLibrary::GetPlanetSurvey(SystemName, BodyName);
    if (Survey.Classification == EPlanetSurveyClass::Unknown)
    {
        weather.Update();
        return;
    }
    const auto Climate = HyperPlanetClimate::Sample(*this, NorthEast, Elevation, 0.);
    if (!HyperBiomes::Match(Climate.Biome).HasSurfaceWeather() ||
        Survey.Classification == EPlanetSurveyClass::D || Survey.Classification == EPlanetSurveyClass::J)
    {
        weather.ApplyState(Weather::CLEAR);
        return;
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
    const auto Front = PlanetFront::Evaluate(Seed, Point, RadiusMetres, Now, Climate.Humidity,
        Climate.TemperatureCelsius, Climate.SolarDeclination, FMath::Clamp(Climate.DirectionToSun.Z,0.,1.),
        Elevation, weather_profile.Contains(TEXT("Dust")),
        primary->Rotation()>0. ? (primary->Retrograde() ? -1. : 1.)*UE_DOUBLE_TWO_PI/primary->Rotation() : 0.);
    WeatherStrength = Front.Strength;
    const FVector North(-Meridian.Z,0.,Meridian.X);
    WeatherWind = HasSurfaceSite() ? OrbitalVectorToSurface(Front.WindMps)
        : FVector(FVector::DotProduct(North, Front.WindMps),0.,-Front.WindMps.Y);
    weather.ApplyState(Front.State);
}
