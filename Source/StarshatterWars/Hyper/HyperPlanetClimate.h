#pragma once

#include "CoreMinimal.h"
#include "Weather.h"
#include "AirfieldBake.h"
#include "HyperClimateData.h"

class TerrainRegion;
class OrbitalBody;
struct FWSClimateTable;

enum class ESurfacePrecipitation : uint8 { None, Rain, HeavyRain, Snow, Sand };

struct FPlanetClimateSample
{
    EHyperSeason Season = EHyperSeason::Default;
    double SiteLatitudeRadians = 0.;
    double SolarDeclination = 0.;
    FName Biome;
    FName NeighborBiome;
    double NeighborWeight = 0.;
    double TemperatureCelsius = 0.;
    double Humidity = 0.;
    double Fog = 0.;
    double LocalHour = 12.;
    FVector DirectionToSun = FVector(1., 0., 1.).GetSafeNormal();
    Weather::STATE WeatherState = Weather::CLEAR;
    double Sunlight = 1.;
    FLinearColor GroundTint = FLinearColor::White;
    ESurfacePrecipitation Precipitation = ESurfacePrecipitation::None;
    float RainExposure() const
    {
        return Precipitation==ESurfacePrecipitation::HeavyRain ? 1.f :
            Precipitation==ESurfacePrecipitation::Rain ? .45f : 0.f;
    }
};

namespace HyperPlanetClimate
{
    struct FSolarYear
    {
        double Longitude = 0.;
        double Declination = 0.;
        double Seconds = 0.;
        double FluxRatio = 1.;
    };
    FSolarYear SolarYear(const OrbitalBody* Body, double Stardate);

    TSharedPtr<const FWSClimateTable, ESPMode::ThreadSafe> BuildSurfaceTable(FStringView System, FStringView Body);
    TOptional<FVector> PredictContact(const FVector& Location, const FVector& Velocity, double CellWidth, double Altitude);

    FPlanetClimateSample Sample(const TerrainRegion& Region, const FVector2D& SurfaceMetres,
        double ElevationMetres, double Slope, const FAirfieldBake::FCell* Bake=nullptr);
    FPlanetClimateSample Sample(FStringView System, FStringView Body, FStringView Site,
        const FVector2D& SurfaceMetres, double ElevationMetres, double Slope,
        double LocalHour, double Stardate, Weather::STATE WeatherState, const OrbitalBody* SurfaceBody=nullptr, const FAirfieldBake::FCell* Bake=nullptr);
}
