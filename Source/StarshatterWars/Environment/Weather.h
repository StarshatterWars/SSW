/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	Original Author and Studio:
	John DiCamillo / Destroyer Studios LLC
	Copyright © 1997-2004. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Weather.h
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Manages local weather conditions according to the system stardate
*/

#pragma once

#include "Types.h"
#include "Text.h"

// +--------------------------------------------------------------------+

namespace PlanetFront { struct FSample; struct FSystems; }

class Weather
{
public:
	Weather();
	virtual ~Weather();

	enum STATE {
		CLEAR,
		HIGH_CLOUDS,
		MODERATE_CLOUDS,
		OVERCAST,
		FOG,
		STORM,

		NUM_STATES
	};

	virtual void      Update();
    void ApplyState(STATE NewState);

    // Immutable forcing shared by the simulation and orbital raster workers.
    struct FForcing
    {
        uint32 Seed;
        double Radius, Time, Rate, Humidity, Celsius, Declination;
        FVector Sun;
        bool bDust;
        double DatumHpa=1013.25, Gravity=9.80665, GasConstant=287.05;
        double SourceCelsius=15.;
    };
    static PlanetFront::FSample ForecastAt(const FForcing& Input, FVector Point,
        double Elevation = 0., const PlanetFront::FSystems* Prepared = nullptr);
    // Wind components are local north, up, east in metres per second.
    void ApplyForecast(const PlanetFront::FSample& Sample, bool bDust);
    double FrontStrength() const { return Strength; }
    double PressureOffset() const { return PressureDelta; }
    double CloudCover() const { return Cover; }
    double CirrusCover() const { return Cirrus; }
    double RelativeHumidity() const { return Moisture; }
    bool IsDust() const { return Dust; }
    FVector WindAtHeight(double MetresAboveGround) const;

	// accessors:
	STATE             State()           const { return state; }
	Text              Description()     const;
	double            Period()          const { return period; }
	double            Chance(STATE s)   const { return chances[(int)s]; }
	double            Ceiling()         const { return ceiling; }
	double            Visibility()      const { return visibility; }

	void              SetPeriod(double p) { period = p; }
	void              SetChance(int n, double c);

private:
    double PressureDelta=0.;
    double Strength = -1., Cover = 0., Cirrus = 0., Moisture = 0.;
    FVector GroundWind = FVector::ZeroVector;
    FVector UpperWind = FVector::ZeroVector;
    bool Dust = false;

protected:
	void              NormalizeChances();

	STATE             state;
	double            period;
	double            chances[NUM_STATES];
	double            ceiling;
	double            visibility;

	STATE             active_states[NUM_STATES];
	double            thresholds[NUM_STATES];
};

