/*  Project STARSHATTER WARS
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios

	SUBSYSTEM:    Stars.exe
	FILE:         Power.h
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Power generation and usage classes
*/

#pragma once

#include "Types.h"
#include "SimSystem.h"
#include "List.h"
#include "GameStructs_System.h"

// +--------------------------------------------------------------------+

class PowerSource : public SimSystem
{
public:
    bool IsPowerSource() const override { return true; }
	enum SUBTYPE { BATTERY, AUX, FUSION };

	PowerSource(EPowerSource s, double max_output, double fuel_ratio = 0);
	PowerSource(const PowerSource& rhs);

	virtual void ExecFrame(double seconds);

	double GetRatedOutput() const { return max_output * GetPerformanceMultiplier(); }
    void AddClient(SimSystem* client);
	void RemoveClient(SimSystem* client);

	void SetCombatAllocation(FVector Shares) { CombatAllocation = Shares; }
	List<SimSystem>& Clients() { return clients; }

	virtual int    GetCharge() const;
    bool UsesFuel() const { return GetSubtype() != int(EPowerSource::BATTERY) && fuel_ratio > 0; }
    double GetFuelUsePerHour() const { return FuelUsePerHour; }

	virtual void   SetFuelRange(double hours);

	bool           RouteChanged() const { return route_changed; }
	void           RouteScanned() { route_changed = false; }

	// override from System:
	virtual void   SetPowerLevel(double level);
	virtual void   SetOverride(bool over);
	virtual bool   IsOverrideActive() const override { return requested_power_level > 1.0f; }

	// for power drain damage:
	virtual void   DrainPower(double to_level);

protected:
    FVector CombatAllocation = FVector::ZeroVector;
    double FuelUsePerHour = 0.0;
	float				max_output;
	float				fuel_ratio;
	List<SimSystem>		clients;
	bool				route_changed;
	float				requested_power_level;
};
