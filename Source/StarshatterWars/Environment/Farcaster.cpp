/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Farcaster.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
*/

#include "Farcaster.h"
#include "FarcasterEffectActor.h"

#include "QuantumDrive.h"
#include "QuantumTravel.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Explosion.h"
#include "Sim.h"
#include "SimElement.h"
#include "Instruction.h"

#include "Game.h"
#include "Solid.h"
#include "SimLight.h"
#include "Sound.h"

// Unreal minimal includes for FVector + random:
#include "Math/Vector.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Matrix.h"

// +======================================================================+

Farcaster::Farcaster(double cap, double rate)
	: SimSystem(SYSTEM_CATEGORY::FARCASTER, 0, "Farcaster", 1, (float)cap, (float)cap, (float)rate),
	ship(0),
	dest(0),
	jumpship(0),
	cycle_time(10),
	active_state(QuantumDrive::ACTIVE_READY),
	warp_fov(1),
	no_dest(false)
{
	name = "Farcaster";
	abrv = "Farcaster";
}

// +----------------------------------------------------------------------+

Farcaster::Farcaster(const Farcaster& s)
	: SimSystem(s),
	ship(0),
	dest(0),
	jumpship(0),
	start_rel(s.start_rel),
	end_rel(s.end_rel),
	cycle_time(s.cycle_time),
	active_state(QuantumDrive::ACTIVE_READY),
	warp_fov(1),
	no_dest(false)
{
	Mount(s);
	SetAbbreviation(s.Abbreviation());

	for (int i = 0; i < NUM_APPROACH_PTS; i++)
		approach_rel[i] = s.approach_rel[i];
}

// +--------------------------------------------------------------------+

Farcaster::~Farcaster()
{
}

namespace
{
    constexpr double EntryRange = 1000.0;
    constexpr double LaneRadius = 350.0;
    constexpr double AlignmentCosine = 0.9659258263; // 15 degrees
}

FVector Farcaster::GetApproachTarget(const FVector& Position) const
{
    if (!HasValidApproach() || Position.ContainsNaN()) return StartPoint();
    const FVector Axis = (StartPoint() - ApproachPoint(0)).GetSafeNormal();

    const FVector Offset = Position - StartPoint();
    const double Along = FVector::DotProduct(Offset, Axis);
    const double ApproachLength = FVector::Distance(StartPoint(), ApproachPoint(0));
    const bool bInLane = Along >= -ApproachLength - LaneRadius && Along <= EntryRange &&
        (Offset - Along * Axis).SizeSquared() <= FMath::Square(LaneRadius * 0.5);
    return bInLane ? StartPoint() + Axis * EntryRange * 2.0 : ApproachPoint(0);
}

bool Farcaster::CanEnter(const Ship& Traveler) const
{
    return !AwaitingClearance.Contains(&Traveler) && CanEnterAt(Traveler.GetLocation(), Traveler.GetHeading(), Traveler.GetVelocity());
}

bool Farcaster::HasValidApproach() const
{
    return !StartPoint().ContainsNaN() && !ApproachPoint(0).ContainsNaN() &&
        !(StartPoint() - ApproachPoint(0)).IsNearlyZero();
}

bool Farcaster::CanEnterAt(const FVector& Position, const FVector& Heading, const FVector& Velocity) const
{
    // An unoriented or malformed gate must not silently waive the entry checks.
    if (!HasValidApproach() || Position.ContainsNaN() || Heading.ContainsNaN() || Velocity.ContainsNaN()) return false;
    const FVector Offset = Position - StartPoint();
    if (Offset.SizeSquared() >= FMath::Square(EntryRange)) return false;
    const FVector Axis = (StartPoint() - ApproachPoint(0)).GetSafeNormal();
    const double Along = FVector::DotProduct(Offset, Axis);
    if (Along > LaneRadius || (Offset - Along * Axis).SizeSquared() > FMath::Square(LaneRadius))
        return false;

    return FVector::DotProduct(Heading.GetSafeNormal(), Axis) >= AlignmentCosine &&
        FVector::DotProduct(Velocity, Axis) > 1.0 &&
        FVector::DotProduct(Velocity.GetSafeNormal(), Axis) >= AlignmentCosine;
}

// +--------------------------------------------------------------------+

void
Farcaster::ExecFrame(double seconds)
{
	SimSystem::ExecFrame(seconds);

	if (ship) {
		if (!dest) {
			SimElement* elem = ship->GetElement();

			if (elem && elem->NumObjectives()) {
				Sim* sim = Sim::GetSim();
				Instruction* obj = elem->GetObjective(0);

				if (sim && obj)
					SetDest(sim->FindShip(obj->GetTargetName()));
			}

			if (!dest)
				no_dest = true;
		}
		else {
			if (dest->IsDying() || dest->IsDead()) {
				SetDest(nullptr);
			}
		}
	}

	// if no destination, show red nav lights:
	if (no_dest)
		energy = 0.0f;

    for (auto It = AwaitingClearance.CreateIterator(); It; ++It)
    {
        Ship* Traveler = *It;
        if (!ship || Traveler->GetRegion() != ship->GetRegion() ||
            FVector::DistSquared(Traveler->GetLocation(), StartPoint()) >= FMath::Square(EntryRange))
        {
            Ignore(Traveler);
            It.RemoveCurrent();
        }
    }
    if (active_state == QuantumDrive::ACTIVE_PREWARP &&
        (!jumpship || jumpship->IsDead() || jumpship->IsDying() || !IsPowerOn() ||
         GetStatus() != SYSTEM_STATUS::NOMINAL || !dest ||
         !QuantumTravel::CanTransfer(jumpship->GetRegion(), dest->GetRegion(), ship, dest)))
    {
        ResetEntry();
        return;
    }

    if (active_state == QuantumDrive::ACTIVE_READY && IsPowerOn() && GetStatus() == SYSTEM_STATUS::NOMINAL && energy >= capacity &&
		ship && dest && QuantumTravel::CanTransfer(ship->GetRegion(), dest->GetRegion(), ship, dest)) {

		SimRegion* rgn = ship->GetRegion();
		ListIter<Ship> s_iter = rgn->GetShips();

		jumpship = 0;

		while (++s_iter) {
			Ship* s = s_iter.value();

			if (s == ship || s->IsStatic() || s->GetWarpFactor() > 1)
				continue;

			if (!s->IsDead() && !s->IsDying() && CanEnter(*s)) {
				active_state = QuantumDrive::ACTIVE_PREWARP;
				jumpship = s;
				Observe(jumpship);
				break;
			}
		}
	}

	if (active_state == QuantumDrive::ACTIVE_READY)
		return;

	if (ship) {
		bool warping = false;

		if (active_state == QuantumDrive::ACTIVE_PREWARP) {
			if (warp_fov < 5000) {
				warp_fov *= 1.5;
                if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
                    Effect->SetOpening(FMath::Loge(warp_fov) / FMath::Loge(5000.0));
			}
			else {
				Jump();
			}

			warping = true;
		}

		else if (active_state == QuantumDrive::ACTIVE_POSTWARP) {
			if (warp_fov > 1) {
				warp_fov *= 0.75;
                if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
                    Effect->SetOpening(FMath::Loge(warp_fov) / FMath::Loge(5000.0));
			}
			else {
				warp_fov = 1;
				active_state = QuantumDrive::ACTIVE_READY;
                if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
                    Effect->ClosePortal();
			}

			warping = true;
		}

		if (jumpship) {
			if (warping) {
				jumpship->SetWarp(warp_fov);

				SimRegion* r = ship->GetRegion();
				if (!r) { jumpship->SetWarp(1); warp_fov=1; active_state=QuantumDrive::ACTIVE_READY; return; }
				ListIter<Ship> neighbor = r->GetShips();

				while (++neighbor) {
					if (neighbor->IsDropship()) {
						Ship* s = neighbor.value();
						FVector d = s->GetLocation() - ship->GetLocation();

						if (d.Length() < 5e3)
							s->SetWarp(warp_fov);
					}
				}
			}
			else {
				warp_fov = 1;
				jumpship->SetWarp(warp_fov);
			}
		}
	}
}

void
Farcaster::Jump()
{
	Sim* sim = Sim::GetSim();
	if (!sim || !ship || !dest || !jumpship || !ship->GetRegion() || !dest->GetRegion())
		return;

    if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
        Effect->FlashDeparture();

	SimRegion* rgn = ship->GetRegion();
	SimRegion* dst = dest->GetRegion();

	sim->CreateExplosion(jumpship->GetLocation(), FVector::ZeroVector,
		EExplosionType::QUANTUM_FLASH, 1.0f, 0, rgn);

	// Queue map-space coordinates; ResolveHyperList converts them back to sim space.
	sim->RequestHyperJump(jumpship, dst, QuantumTravel::FarcasterMapLocation(dest->GetLocation()), 0, ship, dest);

	energy = 0.0f;

	Farcaster* f = dest->GetFarcaster();
	if (f)
		f->Arrive(jumpship);

	active_state = QuantumDrive::ACTIVE_READY;
	warp_fov = 1;
	jumpship = 0;
}

void
Farcaster::Arrive(Ship* s)
{
	energy = 0.0f;

	active_state = QuantumDrive::ACTIVE_POSTWARP;
	warp_fov = 5000;
	jumpship = s;
    if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
        Effect->FlashArrival();

	if (jumpship && jumpship->GetVelocity().Length() < 500.0f) {
		jumpship->SetVelocity(jumpship->GetHeading() * 500.0f);
	}
}

// +----------------------------------------------------------------------+

bool Farcaster::CanCancel(const Ship* Traveler) const
{
    return Traveler && jumpship == Traveler && active_state == QuantumDrive::ACTIVE_PREWARP;
}

bool Farcaster::CancelJump(Ship* Traveler)
{
    if (!CanCancel(Traveler)) return false;
    ResetEntry();
    return true;
}

void Farcaster::ResetEntry()
{
    if (jumpship)
    {
        jumpship->SetWarp(1);
        // Retain the observer until this craft leaves the aperture.
        AwaitingClearance.Add(jumpship);
        jumpship = nullptr;
    }
    if (ship && ship->GetRegion())
        for (int Index=0; Index<ship->GetRegion()->GetShips().size(); ++Index)
        {
            Ship* Neighbor = ship->GetRegion()->GetShips()[Index];
            if (Neighbor && Neighbor->IsDropship() && FVector::Distance(Neighbor->GetLocation(),ship->GetLocation())<5e3)
                Neighbor->SetWarp(1);
        }
    active_state = QuantumDrive::ACTIVE_READY;
    warp_fov = 1;
    if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
        Effect->ClosePortal();
}

void Farcaster::SetDest(Ship* Destination)
{
    if (dest == Destination) return;
    if (active_state == QuantumDrive::ACTIVE_PREWARP) ResetEntry();
    if (dest) Ignore(dest);
    dest = Destination;
    no_dest = dest == nullptr;
    if (dest) Observe(dest);
}

void
Farcaster::SetApproachPoint(int i, FVector loc)
{
	if (i >= 0 && i < NUM_APPROACH_PTS)
		approach_rel[i] = loc;
}

void
Farcaster::SetStartPoint(FVector loc)
{
	start_rel = loc;
}

void
Farcaster::SetEndPoint(FVector loc)
{
	end_rel = loc;
}

// +----------------------------------------------------------------------+

void
Farcaster::SetCycleTime(double t)
{
	cycle_time = t;
}

// +----------------------------------------------------------------------+

void
Farcaster::Orient(const Physical* rep)
{
	SimSystem::Orient(rep);

	const Matrix& legacyOrientation = rep->GetCam().Orientation();
	const FVector  loc = rep->GetLocation();

	const FMatrix Orientation(
		FPlane(legacyOrientation(0, 0), legacyOrientation(0, 1), legacyOrientation(0, 2), 0.0f),
		FPlane(legacyOrientation(1, 0), legacyOrientation(1, 1), legacyOrientation(1, 2), 0.0f),
		FPlane(legacyOrientation(2, 0), legacyOrientation(2, 1), legacyOrientation(2, 2), 0.0f),
		FPlane(0, 0, 0, 1)
	);

	start_point = Orientation.TransformPosition(start_rel) + loc;
	end_point = Orientation.TransformPosition(end_rel) + loc;

	for (int32 i = 0; i < NUM_APPROACH_PTS; ++i)
	{
		approach_point[i] =
			Orientation.TransformPosition(approach_rel[i]) + loc;
	}
}

// +----------------------------------------------------------------------+

bool
Farcaster::Update(SimObject* obj)
{
	if (obj && obj->GetType() == ESimObject::SHIP)
        AwaitingClearance.Remove(static_cast<Ship*>(obj));
    if (obj == dest) { dest = nullptr; no_dest = true; }
	if (obj == jumpship) {
        if (auto* Effect = AFarcasterEffectActor::FindFor(ship))
            Effect->ClosePortal();
        active_state = QuantumDrive::ACTIVE_READY;
        warp_fov = 1;
		jumpship->SetWarp(1);

		SimRegion* r = ship ? ship->GetRegion() : nullptr;
		if (!r) { jumpship = nullptr; return SimObserver::Update(obj); }
		ListIter<Ship> neighbor = r->GetShips();

		while (++neighbor) {
			if (neighbor->IsDropship()) {
				Ship* s = neighbor.value();
				FVector d = s->GetLocation() - ship->GetLocation();

				if (d.Length() < 5e3)
					s->SetWarp(1);
			}
		}

		jumpship = 0;
	}

	return SimObserver::Update(obj);
}

const char*
Farcaster::GetObserverName() const
{
	return GetName();
}
