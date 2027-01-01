/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	Original Author and Studio:
	John DiCamillo / Destroyer Studios LLC
	Copyright © 1997-2007. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Weather.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Manages local weather conditions according to the system stardate
*/

#include "Weather.h"
#include "PlanetFront.h"
#include "FieldPressure.h"
#include "StarSystem.h"
#include "Game.h"

#include "Math/UnrealMathUtility.h" // FMath::Sin, PI

// +--------------------------------------------------------------------+

Weather::Weather()
{
	state = CLEAR;
	period = 7 * 20 * 3600;
	ceiling = 0;
	visibility = 1;

	for (int i = 0; i < NUM_STATES; i++)
		chances[i] = 0;

	chances[0] = 1;
}

// +--------------------------------------------------------------------+

Weather::~Weather()
{
}

// +--------------------------------------------------------------------+

void
Weather::SetChance(int n, double c)
{
	if (n >= 0 && n < NUM_STATES) {
		if (c > 1 && c <= 100)
			chances[n] = c / 100;

		else if (c < 1)
			chances[n] = c;
	}
}

void
Weather::NormalizeChances()
{
	double total = 0;

	for (int i = 1; i < NUM_STATES; i++)
		total += chances[i];

	if (total <= 1) {
		chances[0] = 1 - total;
	}
	else {
		chances[0] = 0;

		for (int i = 1; i < NUM_STATES; i++)
			chances[i] /= total;
	}

	int    index = 0;
	double level = 0;

	for (int i = 0; i < NUM_STATES; i++) {
		if (chances[i] > 0) {
			level += chances[i];

			active_states[index] = (STATE)i;
			thresholds[index] = level;

			index++;
		}
	}

	while (index < NUM_STATES)
		thresholds[index++] = 10;
}

// +--------------------------------------------------------------------+

void
Weather::Update()
{
	NormalizeChances();

	// Legacy fallback for scripted regions. Both clocks use seconds.
	const double stardate = StarSystem::GetStardate();
	const double omega = period > 0. ? 2.0 * PI / period : 0.;

	const double w = (FMath::Sin(stardate * omega) + 1.0) * 0.5;

	state = active_states[0];

	for (int i = 1; i < NUM_STATES; i++) {
		if (w > thresholds[i - 1] && w <= thresholds[i]) {
			state = active_states[i];
			break;
		}
	}

	ApplyState(state);
}

PlanetFront::FSample Weather::ForecastAt(const FForcing& Input, FVector Point,
    double Elevation, const PlanetFront::FSystems* Prepared)
{
    if (Point.ContainsNaN() || !Point.Normalize() || !FMath::IsFinite(Input.Radius) ||
        Input.Radius<=0. || !FMath::IsFinite(Input.Time) || !FMath::IsFinite(Elevation)) return {};
    if (!(Input.DatumHpa>0.)) return {};
    auto Front=PlanetFront::Evaluate(Input.Seed,Point,Input.Radius,Input.Time,
        Input.Humidity,Input.Celsius,Input.Declination,
        FMath::Clamp(FVector::DotProduct(Point,Input.Sun),0.,1.),Elevation,Input.bDust,Input.Rate,Prepared);
    const auto Field=FieldPressure::Calculate(Input.Gravity,Input.Radius,Elevation,Input.Celsius,
        Input.DatumHpa,Input.GasConstant,Front.PressureDelta);
    if(!Input.bDust && Field.StationHpa>0.)
    {
        const auto Air=FieldPressure::Lift(Front.Humidity,Input.SourceCelsius,Input.DatumHpa,
                                            Input.Celsius,Field.StationHpa);
        Front.Humidity=Air.Relative;
        Front.Condensate=Air.CondensedKgPerKg;
        const double Lift=FMath::SmoothStep(0.,.0015,Front.Condensate);
        const double Vapour=FMath::SmoothStep(0.,.001,Air.VapourKgPerKg+Front.Condensate);
        Front.Cloud=FMath::Lerp(Front.Cloud,1.,Lift)*Vapour;
        Front.Cirrus*=Vapour;
        Front.Strength=FMath::Clamp(Front.Strength+.15*Lift,0.,1.)*Vapour;
        if(Front.Strength>=.62) Front.State=STORM;
        else if(Front.Humidity>.95 && Front.Strength<.18 && Front.WindMps.SizeSquared()<25.) Front.State=FOG;
        else if(Front.Cloud>=.60) Front.State=OVERCAST;
        else if(Front.Cloud>=.40) Front.State=MODERATE_CLOUDS;
        else if(Front.Cloud>=.24) Front.State=HIGH_CLOUDS;
        else Front.State=CLEAR;
    }
    if (Input.bDust) Front.Cirrus=0.;
    if (Front.State==CLEAR && Front.Cirrus>.27) Front.State=HIGH_CLOUDS;
    return Front;
}

FVector Weather::WindAtHeight(double Height) const
{
    return FMath::Lerp(GroundWind,UpperWind,FMath::SmoothStep(1500.,10000.,Height));
}

void Weather::ApplyForecast(const PlanetFront::FSample& Sample, bool bDust)
{
    ApplyState(Sample.State);
    PressureDelta=Sample.PressureDelta;
    Strength=Sample.Strength;
    Cover=Sample.Cloud;
    Cirrus=Sample.Cirrus;
    Moisture=Sample.Humidity;
    GroundWind=Sample.WindMps;
    UpperWind=Sample.UpperWindMps;
    Dust=bDust;
    if (state==STORM)
    {
        visibility=FMath::Lerp(.5,.25,FMath::SmoothStep(.62,1.,Strength));
        ceiling=FMath::Lerp(7500.,2200.,FMath::SmoothStep(.62,1.,Strength));
    }
}

void Weather::ApplyState(STATE NewState)
{
    // A scripted transition must not inherit an earlier storm.
    PressureDelta=0.;
    Strength=-1.;
    Cover=Cirrus=Moisture=0.;
    GroundWind=UpperWind=FVector::ZeroVector;
    Dust=false;
    state = NewState;
    switch (state) {
	default:
	case CLEAR:
		ceiling = 0;
		visibility = 1.0;
		break;

	case HIGH_CLOUDS:
		ceiling = 0;
		visibility = 0.9;
		break;

	case MODERATE_CLOUDS:
		ceiling = 0;
		visibility = 0.8;
		break;

	case OVERCAST:
		ceiling = 6000;
		visibility = 0.7;
		break;

	case FOG:
		ceiling = 3500;
		visibility = 0.6;
		break;

	case STORM:
		ceiling = 7500;
		visibility = 0.5;
		break;
	}
}

// +--------------------------------------------------------------------+

Text
Weather::Description() const
{
	Text description;

	switch (state) {
	default:
	case CLEAR:
		description = "Clear";
		break;

	case HIGH_CLOUDS:
		description = "High Clouds";
		break;

	case MODERATE_CLOUDS:
		description = "Moderate Clouds";
		break;

	case OVERCAST:
		description =	"Overcast";
		break;

	case FOG:
		description = "Fog";
		break;

	case STORM:
		description = "Storm";
		break;
	}

	return description;
}
