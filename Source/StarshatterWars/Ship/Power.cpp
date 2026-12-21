/*  Project STARSHATTER WARS
	Fractal Dev Studios
	Copyright � 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios

	SUBSYSTEM:    Stars.exe
	FILE:         Power.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Power generation and usage classes
*/

#include "Power.h"
#include "Ship.h"
#include "Thruster.h"
#include "ReturnCruise.h"
#include "Game.h"
#include "GameStructs_System.h"

// +----------------------------------------------------------------------+
 
 static const char* source_type[] = {
	"sys.power.battery",
	"sys.power.auxilliary",
	"sys.power.fusion"
};

static int source_value[] = {
	1, 2, 4
};

PowerSource::PowerSource(EPowerSource stype, double max_out, double f_ratio)
	: SimSystem(
		SYSTEM_CATEGORY::POWER_SOURCE,
		(int)stype,
		"Power",
		source_value[FMath::Clamp(static_cast<int>(stype) - 1, 0, 2)],
		0),
	max_output((float)max_out),
	fuel_ratio((float)f_ratio),
	route_changed(false),
	requested_power_level(1.0f)
{
	const int TypeIndex = (int)stype;

	if (fuel_ratio < 1)
	{
		switch (stype)
		{
		case EPowerSource::BATTERY:
			fuel_ratio = max_output * 5 * 3600 / 100;
			break;

		case EPowerSource::AUXILIARY:
			fuel_ratio = max_output * 50 * 3600 / 100;
			break;

		case EPowerSource::FUSION:
			fuel_ratio = max_output * 100 * 3600 / 100;
			break;

		default:
			fuel_ratio = 0.0f;
			break;
		}
	}

	capacity = 100.0f;

	if (stype != EPowerSource::BATTERY)
	{
		emcon_power[0] = 10;
		emcon_power[1] = 50;
		emcon_power[2] = 100;
	}
}

PowerSource::PowerSource(const PowerSource& p)
	: SimSystem(p),
	max_output(p.max_output),
	fuel_ratio(p.fuel_ratio),
	route_changed(false),
	requested_power_level(1.0f)
{
	Mount(p);
	SetAbbreviation(p.Abbreviation());
}

// +----------------------------------------------------------------------+

void
PowerSource::AddClient(SimSystem* client)
{
	if (client) {
		int old_src_index = client->GetSourceIndex();

		client->SetSourceIndex(GetID());
		clients.append(client);
		route_changed = true;
	}
}

void
PowerSource::RemoveClient(SimSystem* client)
{
	if (client && clients.contains(client)) {
		client->SetSourceIndex(-1);
		clients.remove(client);
		route_changed = true;
	}
}

// +----------------------------------------------------------------------+

int
PowerSource::GetCharge() const
{
	return FMath::Clamp(FMath::CeilToInt(capacity), 0, 100);
}

void
PowerSource::SetFuelRange(double hours)
{
	if (hours > 0)
		fuel_ratio = (float)(max_output * hours * 3600 / 100);
}

// +----------------------------------------------------------------------+

void
PowerSource::ExecFrame(double seconds)
{
	if (seconds < 0.001)
		seconds = 0.001;

	if (capacity <= 0)
		capacity = 0;

	const double InitialCapacity = capacity;
	FuelUsePerHour = 0.0;
	SimSystem::ExecFrame(seconds);

	const auto CombatBucket = [](SYSTEM_CATEGORY Category) -> int32
    {
        switch (Category)
        {
        case SYSTEM_CATEGORY::DRIVE: return 0;
        case SYSTEM_CATEGORY::WEAPON: return 1;
        case SYSTEM_CATEGORY::SHIELD: return 2;
        default: return INDEX_NONE;
        }
    };
    FVector CombatDemand = FVector::ZeroVector;
    const bool bRouteCombat = !CombatAllocation.IsNearlyZero();
    double energy_requested = 0;
	double energy_avail = 0;
	double total_distrib = 0;

	// fuel leak?
	if (availability < 0.4 && capacity > 0.0)
		capacity -= (float)(0.03 * seconds);

	if (IsPowerOn() && capacity > 0) {
		energy_avail = max_output * seconds * power_level * GetOperatingAvailability();

		if (power_level < requested_power_level) {
			power_level += (float)(seconds * 0.03);     // thirty seconds to charge up

			if (power_level > requested_power_level)
				power_level = (float)requested_power_level;
		}
		else if (power_level > requested_power_level) {
			power_level -= (float)(seconds * 0.10);     // ten seconds to power down

			if (power_level < requested_power_level)
				power_level = (float)requested_power_level;
		}
	}

    SimSystem* ReturnJets = nullptr;
    double JetRequest = 0.;
    ListIter<SimSystem> iter = clients;
    while (++iter) {
        SimSystem* sink = iter.value();

		if (sink->IsPowerOn()) {
			double joules = sink->GetRequest(seconds);

            if (joules > 0 && ship && sink == ship->GetThruster() && !sink->IsPowerCritical() &&
                SSWReturnCruise::Active(*ship))
            {
                ReturnJets = sink;
                JetRequest = joules;
                continue;
            }
            if (joules > 0) {
				if (sink->IsPowerCritical() && (!bRouteCombat || CombatBucket(sink->GetType()) == INDEX_NONE)) {

					if (joules > energy_avail)
						joules = energy_avail;

					energy_avail -= joules;
					total_distrib += joules;
					sink->Distribute(joules, seconds);
				}
				else {
					const int32 Bucket = bRouteCombat ? CombatBucket(sink->GetType()) : INDEX_NONE;
                    if (Bucket != INDEX_NONE) CombatDemand[Bucket] += joules;
                    else energy_requested += joules;
				}
			}
		}
		else {
			sink->Distribute(-0.2 * sink->GetCapacity() * seconds, seconds);
		}
	}

    const double CombatBudget = FMath::Max(0., energy_avail - energy_requested);
    if (ReturnJets)
    {
        const double Delivery = bRouteCombat
            ? SSWReturnCruise::JetBudget(CombatBudget * CombatAllocation.X, CombatDemand.X, JetRequest)
            : SSWReturnCruise::JetBudget(energy_avail, energy_requested, JetRequest);
        ReturnJets->Distribute(Delivery, seconds);
        total_distrib += Delivery;
        energy_avail -= Delivery;
    }

    // Deliver zero as well so a watt-based sink cannot retain last frame's power.
    if (bRouteCombat)
    {
        iter.reset();
        while (++iter)
        {
            SimSystem* Sink = iter.value();
            if (Sink == ReturnJets || !Sink->IsPowerOn()) continue;
            const int32 Bucket = CombatBucket(Sink->GetType());
            if (Bucket == INDEX_NONE || CombatDemand[Bucket] <= 0.0) continue;
            const double Request = Sink->GetRequest(seconds);
            const double Delivery = Request * FMath::Min(1.0, CombatBudget * CombatAllocation[Bucket] / CombatDemand[Bucket]);
            Sink->Distribute(Delivery, seconds);
            total_distrib += Delivery;
            energy_avail -= Delivery;
        }
    }

    if (energy_avail > 0) {

		// enough to go around:
		if (energy_requested <= energy_avail) {
			iter.reset();

			while (++iter) {
				SimSystem* sink = iter.value();

				if (sink != ReturnJets && sink->IsPowerOn() && !sink->IsPowerCritical() &&
                    (!bRouteCombat || CombatBucket(sink->GetType()) == INDEX_NONE)) {
					double joules = sink->GetRequest(seconds);
					total_distrib += joules;
					sink->Distribute(joules, seconds);
				}
			}
		}

		// load balancing:
		else {
			iter.reset();
			while (++iter) {
				SimSystem* sink = iter.value();

				if (sink != ReturnJets && sink->IsPowerOn() && !sink->IsPowerCritical() &&
                    (!bRouteCombat || CombatBucket(sink->GetType()) == INDEX_NONE)) {
					double request = sink->GetRequest(seconds);
					double delivery = 0;

					if (request > 0)
						delivery = energy_avail * (request / energy_requested);

					if (delivery > 0) {
						total_distrib += delivery;
						sink->Distribute(delivery, seconds);
					}
				}
			}
		}
	}

	if (IsPowerOn() && capacity > 0 && !Game::Paused()) {
		// reactors always burn at least 10% of max (to maintain operating temp):
		if (UsesFuel()) {
			double baseline = 0.1 * max_output * seconds;

			if (total_distrib < baseline)
				total_distrib = baseline;
		}

		// expend fuel:
		if (total_distrib > 0) {
			double effective_fuel_ratio = fuel_ratio;

			switch (Ship::GetFlightModel()) {
			default:
			case Ship::FM_STANDARD:
				effective_fuel_ratio = 1 * fuel_ratio * (0.25 + 0.75 * availability);
				break;

			case Ship::FM_RELAXED:
				effective_fuel_ratio = 3 * fuel_ratio * (0.25 + 0.75 * availability);
				break;

			case Ship::FM_ARCADE:
				effective_fuel_ratio = 4 * fuel_ratio * (0.25 + 0.75 * availability);
				break;
			}

			if (effective_fuel_ratio > UE_SMALL_NUMBER)
				capacity = static_cast<float>(FMath::Max(0.0, capacity - total_distrib / effective_fuel_ratio));
		}
	}

	else if (capacity <= 0) {
		capacity = 0.0f;
		SetPowerOff();
	}
	if (UsesFuel()) FuelUsePerHour = FMath::Max(0.0, InitialCapacity - capacity) * 3600.0 / seconds;
}

// +--------------------------------------------------------------------+

void
PowerSource::SetPowerLevel(double level)
{
	if (level > 100)
		level = 100;
	else if (level < 0)
		level = 0;

	level /= 100;

	if (requested_power_level != level) {
		// if the system is on emergency override power,
		// do not let the EMCON system use this method
		// to drop it back to normal power:
		if (requested_power_level > 1 && level == 1) {
			requested_power_level = 1.2f;
		}
		else {
			requested_power_level = (float)level;
		}
	}
}

void
PowerSource::SetOverride(bool over)
{
	bool changed = false;

	if (over && requested_power_level != 1.2f) {
		requested_power_level = 1.2f;
		changed = true;
	}

	else if (!over && requested_power_level > 1) {
		requested_power_level = 1.0f;
		changed = true;
	}

	if (changed) {
		//NetUtil::SendSysStatus(ship, this);
	}
}

void
PowerSource::DrainPower(double to_level)
{
	if (to_level >= 0 && to_level < power_level)
		power_level = (float)to_level;
}

