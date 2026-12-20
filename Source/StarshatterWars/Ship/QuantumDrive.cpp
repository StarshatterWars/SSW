/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         QuantumDrive.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Quantum Drive class
*/

#include "QuantumDrive.h"
#include "QuantumTravel.h"

#include "Drive.h"
#include "Random.h"
#include "Explosion.h"
#include "Game.h"
#include "Ship.h"
#include "Sim.h"
#include "SimEvent.h"
#include "StarSystem.h"

// Unreal minimal includes for randomness:
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

// +----------------------------------------------------------------------+

static int qdrive_value = 3;

// +----------------------------------------------------------------------+
// Local UE-friendly random helpers (no global rand()).
// Keeps Starshatter core types intact while using UE RNG.
// +----------------------------------------------------------------------+

static inline double RandomRangeDouble(double Min, double Max)
{
	return RandomDouble(Min,Max);
}

static inline FVector RandomDirectionUE()
{
	return RandomDirection();
}

static inline FVector RandomDirectionPoint()
{
	const FVector V = RandomDirectionUE();
	return Point(V.X, V.Y, V.Z);
}

// +----------------------------------------------------------------------+

QuantumDrive::QuantumDrive(SUBTYPE s, double cap, double rate)
	: 
    SimSystem(SYSTEM_CATEGORY::DRIVE, s, "Quantum", qdrive_value, (float)cap, (float)cap, (float)rate),
    active_state(ACTIVE_READY),
    ship(nullptr),
    warp_fov(1),
    jump_time(0),
    countdown(5),
    dst_rgn(0),
    dst_loc(FVector::ZeroVector)
{
	name = "Quantum Drive";
	abrv = "QD";

	emcon_power[0] = 0;
	emcon_power[1] = 0;
	emcon_power[2] = 100;
}

// +----------------------------------------------------------------------+

QuantumDrive::QuantumDrive(const QuantumDrive& d)
	: 
    SimSystem(d),
    active_state(ACTIVE_READY),
    ship(nullptr),
    warp_fov(1),
    jump_time(0),
    countdown(d.countdown),
    dst_rgn(0),
    dst_loc(FVector::ZeroVector)
{
	Mount(d);
	SetAbbreviation(d.Abbreviation());

	energy = capacity;
}

// +--------------------------------------------------------------------+

QuantumDrive::~QuantumDrive()
{
}

// +--------------------------------------------------------------------+

void
QuantumDrive::SetDestination(SimRegion* rgn, const FVector& loc)
{
	dst_rgn = rgn;
	dst_loc = loc;
    bPointDestination=false;
}

// +--------------------------------------------------------------------+

bool
QuantumDrive::Engage(bool immediate)
{
	if (active_state == ACTIVE_READY && ship != 0 && QuantumTravel::SameSystem(ship->GetRegion(), dst_rgn) &&
		IsPowerOn() && GetStatus() == SYSTEM_STATUS::NOMINAL && energy == capacity) {

		active_state = ACTIVE_COUNTDOWN;
		if (immediate) {
			jump_time = 1;
			return true;
		}

		jump_time = countdown;

		SimRegion* rgn = ship->GetRegion();

		ListIter<Ship> s_iter = rgn->GetShips();
		while (++s_iter) {
			Ship* s = s_iter.value();

			if (s != ship) {
				double dist = FVector(s->GetLocation() - ship->GetLocation()).Length();

				if (dist < 25e3)
					jump_time += 5;

				else if (dist < 50e3)
					jump_time += 2;

				else if (dist < 100e3)
					jump_time += 1;

				else if (dist < 200e3)
					jump_time += 0.5;
			}
		}

		return true;
	}

	return false;
}

void
QuantumDrive::SetPowerOff()
{
	SimSystem::SetPowerOff();
	AbortJump();
}

void
QuantumDrive::AbortJump()
{
	active_state = ACTIVE_READY;
	jump_time = 0;
	energy = 0;
	warp_fov = 1;

	if (!ship) return;
	ship->SetWarp(warp_fov);

	SimRegion* r = ship->GetRegion();
	if (!r) return;
	ListIter<Ship> neighbor = r->GetShips();

	while (++neighbor) {
		if (neighbor->IsDropship()) {
			Ship* s = neighbor.value();
			FVector delta = s->GetLocation() - ship->GetLocation();

			if (delta.Length() < 5e3)
				s->SetWarp(warp_fov);
		}
	}
}

// +--------------------------------------------------------------------+

void
QuantumDrive::ExecFrame(double seconds)
{
	SimSystem::ExecFrame(seconds);

    if ((active_state == ACTIVE_COUNTDOWN || active_state == ACTIVE_PREWARP) &&
        (!ship || ship->IsDying() || ship->IsDead() || !IsPowerOn() ||
         GetStatus() != SYSTEM_STATUS::NOMINAL || !QuantumTravel::SameSystem(ship->GetRegion(), dst_rgn)))
    {
        AbortJump();
        return;
    }

	if (active_state == ACTIVE_READY)
		return;

	if (ship) {
		bool warping = false;

		if (active_state == ACTIVE_COUNTDOWN) {
			if (jump_time > 0) {
				jump_time -= seconds;
			}
			else {
				jump_time = 0;
				active_state = ACTIVE_PREWARP;
			}
		}

		else if (active_state == ACTIVE_PREWARP) {
			if (warp_fov < 5000) {
				warp_fov *= 1.5;
			}
			else {
				Jump();
				energy = 0.0f;
			}

			warping = true;
		}

		else if (active_state == ACTIVE_POSTWARP) {
			if (warp_fov > 1) {
				warp_fov *= 0.75;
			}
			else {
				warp_fov = 1;
				active_state = ACTIVE_READY;
			}

			warping = true;
		}

		if (warping) {
			ship->SetWarp(warp_fov);

			SimRegion* r = ship->GetRegion();
			if (!r) { AbortJump(); return; }
			ListIter<Ship> neighbor = r->GetShips();

			while (++neighbor) {
				if (neighbor->IsDropship()) {
					Ship* s = neighbor.value();
					FVector delta = s->GetLocation() - ship->GetLocation();

					if (delta.Length() < 5e3)
						s->SetWarp(warp_fov);
				}
			}
		}
	}
}

// +--------------------------------------------------------------------+

void
QuantumDrive::Jump()
{
	Sim* sim = Sim::GetSim();

	if (ship && sim && dst_rgn) {
        if (!QuantumTravel::SameSystem(ship->GetRegion(), dst_rgn)) { AbortJump(); return; }
		const double dist = 150e3 + RandomRangeDouble(0.0, 60e3);

        OrbitalRegion* Orbital = dst_rgn->GetOrbitalRegion();
        if (!Orbital || !Orbital->Primary()) { AbortJump(); return; }
		FVector esc_vec = Orbital->Location() - Orbital->Primary()->Location();

		esc_vec.Normalize();
		esc_vec *= dist;

		// Replace RandomDirection() * Random(15e3, 22e3) with UE RNG:
		esc_vec += RandomDirectionPoint() * RandomRangeDouble(15e3, 22e3);

		if (subtype == HYPER)
			sim->CreateExplosion(ship->GetLocation(), FVector::ZeroVector, EExplosionType::HYPER_FLASH, 1, 1, ship->GetRegion());
		else
		{
			// The departure envelope must read at the scale of the jumping hull.
			const float FlashScale = static_cast<float>(FMath::Clamp(ship->GetRadius() / 110.0, 1.0, 18.0));
			sim->CreateExplosion(ship->GetLocation(), FVector::ZeroVector, EExplosionType::QUANTUM_FLASH, FlashScale, 0, ship->GetRegion());
		}

		sim->RequestHyperJump(ship, dst_rgn, bPointDestination ? dst_loc : esc_vec,0,nullptr,nullptr,bPointDestination);

		ShipStats* stats = ShipStats::Find(ship->GetName());
		if (stats)
			stats->AddEvent(ESimEvent::QUANTUM_JUMP, dst_rgn->GetName());
	}

	dst_rgn = 0;
	dst_loc = FVector::ZeroVector;
    bPointDestination=false;

	active_state = ACTIVE_POSTWARP;
}
