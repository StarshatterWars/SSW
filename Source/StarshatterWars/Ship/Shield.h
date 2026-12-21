/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR AND STUDIO: John DiCamillo / Destroyer Studios LLC

	SUBSYSTEM:    Stars.exe
	FILE:         Shield.h
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Conventional Shield (system) class
*/

#pragma once

#include "Types.h"
#include "SimSystem.h"
#include "GameStructs_System.h"

class Ship;
enum class EShieldFacing : uint8 { Bow, Stern, Port, Starboard, Dorsal, Ventral };

// +--------------------------------------------------------------------+

class SimShot;
class USound;

// +--------------------------------------------------------------------+

class Shield : public SimSystem
{
public:

	Shield(EShieldType s);
	Shield(const Shield& rhs);
	virtual ~Shield();

	virtual void   ExecFrame(double seconds);
	double         DeflectDamage(SimShot* shot, double shot_damage, EShieldFacing Face=EShieldFacing::Bow);
    static EShieldFacing Facing(const FVector& Local);
    static EShieldFacing Incoming(Ship& Hull, SimShot* Shot, const FVector& Impact);
    double FacingLevel(EShieldFacing Face) const;
    FString FacingReport() const;
    double ReservePercent() const { return 50.*Reserve; }
    void RestoreFacings(const TArray<float>& Values);
    TArray<float> SaveFacings() const;
    void RefreshLevel();

	double         GetShieldLevel()              const { return shield_level * 100; }
	double         GetShieldFactor()             const { return shield_factor; }

	double         GetShieldCurve()				const { return shield_curve; }
	void           SetShieldFactor(double f)	{ shield_factor = (float)f; }
	
	void           SetShieldCurve(double c)		{ shield_curve = (float)c; }

	double         GetShieldCutoff()             const { return shield_cutoff; }
	void           SetShieldCutoff(double f)	 { shield_cutoff = (float)f; }

	double         GetCapacity()              const { return capacity; }

	double         GetConsumption()				const { return sink_rate; }
	void           SetConsumption(double r)		{ sink_rate = (float)r; }

	bool           GetShieldCapacitor()       const { return shield_capacitor; }
	void           SetShieldCapacitor(bool c);

	bool           GetShieldBubble()			const { return shield_bubble; }
	void           SetShieldBubble(bool b)		{ shield_bubble = b; }

	double         GetDeflectionCost()			const { return deflection_cost; }
	void           SetDeflectionCost(double c) { deflection_cost = (float)c; }

	// override from System:
	virtual void   SetPowerLevel(double level);
	virtual void   SetNetShieldLevel(int level);

	virtual void   Distribute(double delivered_energy, double seconds);
	virtual void   DoEMCON(int emcon);

protected:
    // Fractions of six equal portions of the original capacity.
    float Charge[6]{};
    float Supply = 0.f;
    // One unit is one full face. Two of eight units are held centrally.
    float Reserve = 2.f;
    void Reinforce(double Seconds);
	bool           shield_capacitor;
	bool           shield_bubble;
	float          shield_factor;
	float          shield_level;
	float          shield_curve;
	float          shield_cutoff;
	float          requested_power_level;
	float          deflection_cost;
};
