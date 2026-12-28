/*
	Project Starshatter Wars
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         TerrainRegion.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo, Destroyer Studios LLC

	OVERVIEW
	========
	Various heavenly bodies
*/

#pragma once

#include "Types.h"
#include "StarSystem.h"
#include "Weather.h"

#include "Math/Color.h"

// +--------------------------------------------------------------------+

const double TERRAIN_ALTITUDE_LIMIT = 35e3;

class TerrainLayer;

// +--------------------------------------------------------------------+

class TerrainRegion : public OrbitalRegion
{
	friend class StarSystem;

public:
	TerrainRegion(StarSystem* sys, const char* n, double r, Orbital* prime = 0);
	virtual ~TerrainRegion();

	// operations:
    virtual void Update() override;
    FVector PredictLocation(double DeltaSeconds) const override;
    void UpdateWeatherObserver(const FVector& Position, const class Terrain& Ground);
    void RefreshWeather(FVector2D NorthEast, double Elevation);
    bool ForecastAtSite(FVector2D NorthEast,double Elevation,Weather& Out) const;
    double FrontStrength() const { return weather.FrontStrength(); }
    FVector SurfaceWindMps() const { return weather.WindAtHeight(0.); }
    void SetSurfaceSiteOffset(const FVector& Offset);
    const FString& SurfaceMaterial() const { return surface_material; }
    double SurfaceSunIntensity() const { return surface_sun_intensity; }
    const FString& BiomeProfile() const { return biome_profile; }
    const FString& WeatherProfile() const { return weather_profile; }
    bool HasSurfaceSite() const { return SurfaceSiteOffset.IsSet(); }
    FVector SurfaceVectorToOrbital(const FVector& Vector) const;
    FVector OrbitalVectorToSurface(const FVector& Vector) const;
    static FVector JanekStationLocalPosition() { return FVector(-25000.0, 0.0, 0.0); }

	// accessors:
	const Text& PatchName()       const { return patch_name; }
	const Text& PatchTexture()    const { return patch_texture; }
	const Text& ApronName()       const { return apron_name; }
	const Text& ApronTexture()    const { return apron_texture; }
	const Text& WaterTexture()    const { return water_texture; }
	const Text& DetailTexture0()  const { return noise_tex0; }
	const Text& DetailTexture1()  const { return noise_tex1; }
	const Text& HazeName()        const { return haze_name; }
	const Text& CloudsHigh()      const { return clouds_high; }
	const Text& ShadesHigh()      const { return shades_high; }
	const Text& CloudsLow()       const { return clouds_low; }
	const Text& ShadesLow()       const { return shades_low; }
	const Text& EnvironmentTexture(int n) const;

	FColor            SunColor()        const { return sun_color; }
	FColor            SkyColor()        const { return sky_color; }
	FColor            FogColor()        const { return fog_color; }
	FColor            Ambient()         const { return ambient; }
	FColor            Overcast()        const { return overcast; }
	FColor            CloudColor()      const { return cloud_color; }
	FColor            ShadeColor()      const { return shade_color; }

	double            LateralScale()    const { return scale; }
	double            MountainScale()   const { return mtnscale; }
	double            FogDensity()      const { return fog_density; }
	double            FogScale()        const { return fog_scale; }
	double            DayPhase()        const { return day_phase; }
	double            HazeFade()        const { return haze_fade; }
	double            CloudAltHigh()    const { return clouds_alt_high; }
	double            CloudAltLow()     const { return clouds_alt_low; }
	Weather& GetWeather() { return weather; }
	const Weather& GetWeather() const { return weather; }
	List<TerrainLayer>& GetLayers() { return layers; }

	bool              IsEclipsed()      const { return eclipsed; }
	void              SetEclipsed(bool e) { eclipsed = e; }

	void              AddLayer(double h, const char* tile, const char* detail = 0);

protected:
    TOptional<FVector> SurfaceSiteOffset;
    FVector2D WeatherPosition = FVector2D::ZeroVector;
    double WeatherElevation = 0.;
    TOptional<double> WeatherTime;
    FString surface_material, biome_profile, weather_profile;
    double surface_sun_intensity = 4.0;
	Text              patch_name;
	Text              patch_texture;
	Text              apron_name;
	Text              apron_texture;
	Text              water_texture;
	Text              env_texture_positive_x;
	Text              env_texture_negative_x;
	Text              env_texture_positive_y;
	Text              env_texture_negative_y;
	Text              env_texture_positive_z;
	Text              env_texture_negative_z;
	Text              noise_tex0;
	Text              noise_tex1;
	Text              haze_name;
	Text              clouds_high;
	Text              clouds_low;
	Text              shades_high;
	Text              shades_low;

	FColor            sun_color = FColor::White;
	FColor            sky_color = FColor(64, 64, 64);
	FColor            fog_color = FColor(64, 64, 64);
	FColor            ambient = FColor(64, 64, 64);
	FColor            overcast = FColor(64, 64, 64);
	FColor            cloud_color = FColor::White;
	FColor            shade_color = FColor(64, 64, 64);

	double            scale;
	double            mtnscale;

	double            fog_density;
	double            fog_scale;
	double            day_phase;
	double            haze_fade;
	double            clouds_alt_high;
	double            clouds_alt_low;

	Weather           weather;
	bool              eclipsed;

	List<TerrainLayer> layers;
};
