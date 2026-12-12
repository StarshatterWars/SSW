#pragma once

#include "CoreMinimal.h"
#include "Weather.h"

class TerrainRegion;

enum class ESurfacePrecipitation : uint8 { None, Rain, HeavyRain, Snow, Sand };

struct FPlanetClimateSample
{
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
};

namespace HyperPlanetClimate
{
    FPlanetClimateSample Sample(const TerrainRegion& Region, const FVector2D& SurfaceMetres,
        double ElevationMetres, double Slope);
    FPlanetClimateSample Sample(FStringView System, FStringView Body, FStringView Site,
        const FVector2D& SurfaceMetres, double ElevationMetres, double Slope,
        double LocalHour, double Stardate, Weather::STATE WeatherState);
}
