/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         SimContact.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Integrated (Passive and Active) Sensor Package class implementation
*/

#include "SimContact.h"
#include "FleetDefense.h"

#include "Drone.h"
#include "Sensor.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Sim.h"
#include "WeaponDesign.h"
#include "Game.h"

#include "Logging/LogMacros.h"
#include "Math/Vector.h"

DEFINE_LOG_CATEGORY_STATIC(LogTempSimContact, Log, All);

// +----------------------------------------------------------------------+

SimContact::SimContact()
	: ship(nullptr),
	shot(nullptr),
	loc(FVector::ZeroVector),
	acquire_time(0),
	time(0),
	track(nullptr),
	ntrack(0),
	track_time(0),
	d_pas(0.0f),
	d_act(0.0f),
	probe(false)
{
	acquire_time = Game::GetGameTime();
}

SimContact::SimContact(Ship* s, float p, float a)
	: ship(s),
	shot(nullptr),
	loc(FVector::ZeroVector),
	acquire_time(0),
	time(0),
	track(nullptr),
	ntrack(0),
	track_time(0),
	d_pas(p),
	d_act(a),
	probe(false)
{
	acquire_time = Game::GetGameTime();
	ObservedId = s ? s->GetIdentity() : 0;
    Observe(ship);
}

SimContact::SimContact(SimShot* s, float p, float a)
	: ship(nullptr),
	shot(s),
	loc(FVector::ZeroVector),
	acquire_time(0),
	time(0),
	track(nullptr),
	ntrack(0),
	track_time(0),
	d_pas(p),
	d_act(a),
	probe(false)
{
	acquire_time = Game::GetGameTime();
	ObservedId = s ? s->GetIdentity() : 0;
    Observe(shot);
}

// +----------------------------------------------------------------------+

SimContact::~SimContact()
{
	delete[] track;
	track = nullptr;
}

// +----------------------------------------------------------------------+

int
SimContact::operator == (const SimContact& c) const
{
	if (ship)
		return ship == c.ship;

	else if (shot)
		return shot == c.shot;

	return 0;
}

// +----------------------------------------------------------------------+

bool
SimContact::Update(SimObject* obj)
{
	if (obj == ship || obj == shot) {
		ship = nullptr;
		shot = nullptr;
		d_act = 0;
		d_pas = 0;

		ClearTrack();
	}

	return SimObserver::Update(obj);
}

const char*
SimContact::GetObserverName() const
{
	static char name[128];

	if (ship) {
		sprintf_s(name, "SimContact Ship='%s'", ship->GetName());
	}
	else if (shot) {
		sprintf_s(name, "SimContact Shot='%s' %s", shot->GetName(), shot->GetDesignName());
	}
	else {
		sprintf_s(name, "SimContact (unknown)");
	}

	return name;
}

// +----------------------------------------------------------------------+

// A passive report is a bearing with the existing 25 km range bins.
// Retain the bin centre only. Never recover range from a live target.
FVector SimContact::BearingEstimate(FVector Origin, FVector Point)
{
    const FVector Delta = Point - Origin;
    const double Bin = FMath::FloorToDouble(Delta.Size() / 25000.);
    return Origin + Delta.GetSafeNormal() * ((Bin + .5) * 25000.);
}

double SimContact::MaskReturn(double Return, double Range, int Decoys)
{
    // Close-range burn-through. Only deployed countermeasures contribute.
    const double Loss = FMath::Clamp((Range - 2000.) / 18000., 0., 1.);
    return Return / (1. + Loss * FMath::Clamp(Decoys, 0, 3));
}

double SimContact::ChannelReturn(float Strength, uint32 Stamp) const
{
    if (!sampled) return Strength;
    if (Strength <= 0.f) return 0.;
    return Strength * Freshness(Game::GetGameTime(), Stamp, 2.);
}

double SimContact::ErrorRadius(double Initial, double Seconds)
{
    return Initial + 25. * Seconds * Seconds;
}

double SimContact::Uncertainty() const
{
    return ErrorRadius(error, uint32(Game::GetGameTime() - time) * .001);
}

bool SimContact::HasFix() const
{
    return sampled && error == 0. && uint32(Game::GetGameTime() - time) <= 1000;
}

FVector SimContact::Location() const
{
    const double Elapsed = FMath::Min(Game::DefaultTrackAge, uint32(Game::GetGameTime() - time) * .001);
    return loc + velocity * Elapsed;
}

double SimContact::Freshness(uint32 Now, uint32 Observed, double Lifetime)
{
    if (Lifetime <= 0.) return 0.;
    return FMath::Max(0., 1. - static_cast<uint32>(Now - Observed) / (1000. * Lifetime));
}

double SimContact::Age() const
{
    return (ship || shot) && sampled ? Freshness(Game::GetGameTime(), time, Game::DefaultTrackAge) : 0.;
}

int
SimContact::GetIFF(const Ship* observer) const
{
	int i = 0;

	if (ship) {
		i = ship->GetIFF();

		// if the contact is on our side or has locked us up,
		// we know whose side he's on.
		// Otherwise:
		if (i != observer->GetIFF() && !Threat(observer)) {
			if (PasReturn() < 2 * Game::SensorThreshold && ActReturn() < Game::SensorThreshold && !Visible(observer))
				i = -1000;   // indeterminate iff reading
		}
	}

	else if (shot && shot->Owner()) {
		i = shot->Owner()->GetIFF();
	}

	return i;
}

bool
SimContact::ActLock() const
{
	return HasFix() && ActReturn() >= Game::SensorThreshold;
}

bool
SimContact::PasLock() const
{
	return PasReturn() >= Game::SensorThreshold;
}

// +----------------------------------------------------------------------+

void
SimContact::GetBearing(const Ship* observer, double& az, double& el, double& rng) const
{
	// translate:
	const FVector TargPt = Location() - observer->GetLocation();

	// rotate:
	const Camera* cam = &observer->GetCam();

	const double tx = FVector::DotProduct(TargPt, cam->vrt());
	const double ty = FVector::DotProduct(TargPt, cam->vup());
	const double tz = FVector::DotProduct(TargPt, cam->vpn());
	// convert to spherical coords:
	rng = TargPt.Length();
	az = asin(fabs(tx) / rng);
	el = asin(fabs(ty) / rng);

	if (tx < 0) az = -az;
	if (ty < 0) el = -el;

	// correct az/el for back hemisphere:
	if (tz < 0) {
		if (az < 0) az = -PI - az;
		else        az = PI - az;
	}
}

double
SimContact::Range(const Ship* observer, double limit) const
{
	double r = FVector(Location() - observer->GetLocation()).Length();

	// if passive only, return approximate range:
	if (!ActLock()) {
		const int chunk = 25000;

		if (!PasLock()) {
			r = (int)limit;
		}
		else if (r <= chunk) {
			r = chunk;
		}
		else {
			const int r1 = (int)(r + chunk / 2) / chunk;
			r = r1 * chunk;
		}
	}

	return r;
}

// +----------------------------------------------------------------------+

bool SimContact::InFront(const Ship* observer) const
{
	// translate:
	const FVector targ_pt = Location() - observer->GetLocation();

	// rotate:
	const Camera* cam = &observer->GetCam();
	const double tz = FVector::DotProduct(targ_pt, cam->vpn());

	return tz > 1.0;
}

bool
SimContact::Threat(const Ship* observer) const
{
	bool threat = false;

	if (observer && observer->GetLife() != 0)
	{
		if (ship && ship->GetLife() != 0)
		{

			threat =
				(ship->GetIFF() &&
					ship->GetIFF() != observer->GetIFF() &&
					ship->GetEMCON() > 2 &&
					ship->IsTracking((Ship*)observer) &&
					ship->GetWeapons().size() > 0);

			if (threat && observer->GetIFF() == 0)
			{
				threat = ship->GetIFF() > 1;
			}

			UE_LOG(LogTemp, VeryVerbose,
				TEXT("[SimContact::Threat] Observer='%hs' Contact='%hs' Threat=%d ContactIFF=%d ObserverIFF=%d EMCON=%d Tracking=%d Weapons=%d"),
				observer ? observer->GetName() : "NULL",
				ship ? ship->GetName() : "NULL",
				threat ? 1 : 0,
				ship ? ship->GetIFF() : -1,
				observer ? observer->GetIFF() : -1,
				ship ? ship->GetEMCON() : -1,
				ship ? (ship->IsTracking((Ship*)observer) ? 1 : 0) : 0,
				ship ? ship->GetWeapons().size() : -1);
		}

		else if (shot)
		{
			threat = shot->IsTracking((Ship*)observer);

            // Fleet defense destroyers can cover a friendly hull from a fresh shared track.
            // Individual batteries still enforce their own range and arc.
            if (!threat && shot->GetLife()>0 && shot->GetRegion()==observer->GetRegion() &&
                observer->Design() && SSWFleetDefense::CoversFleet(observer->Design()->name) &&
                HasFix() && observer->CanShareTracks() && observer->IsHostileTo(shot)) {
                const SimObject* Aim=shot->GetTarget();
                if (Aim && Aim->GetType()==ESimObject::SHIP) {
                    const auto* Protected=static_cast<const Ship*>(Aim);
                    threat=Protected->GetRegion()==observer->GetRegion() &&
                        Protected->GetIFF()==observer->GetIFF() && !Protected->IsDead() && !Protected->IsDying();
                }
            }

			if (!threat &&
				shot->GetDesign()->probe &&
				shot->GetIFF() != observer->GetIFF())
			{
				const FVector probe_pt =
					Location() - observer->GetLocation();

				const double prng =
					probe_pt.Length();

				threat =
					(prng < shot->GetDesign()->lethal_radius);
			}
		}
	}

	return threat;
}

bool
SimContact::Visible(const Ship* observer) const
{
	if (!HasFix()) return false;
	const FVector targ_pt = Location() - observer->GetLocation();
	double radius = 0;

	if (ship)
		radius = ship->GetRadius();
	else if (shot)
		radius = shot->GetRadius();

	// rotate:
	const double rng = targ_pt.Length();

	return (rng > 0.0) ? (radius / rng > 0.002) : false;
}

// +----------------------------------------------------------------------+

void SimContact::Reset()
{
    // Raw returns can also be advanced manually. Timestamped measurements
    // already decay on the simulation clock and must not decay twice.
    if (sampled || Game::Paused()) return;
    const float Step = static_cast<float>(Game::FrameTime() / Game::DefaultTrackAge);
    d_pas = FMath::Max(0.f, d_pas - Step);
    d_act = FMath::Max(0.f, d_act - Step);
}

void SimContact::Merge(SimContact* c)
{
    if (!c || !c->sampled || c->ship != ship || c->shot != shot) return;
    if (sampled && static_cast<int32>(c->time - time) < 0) return;
    const bool simultaneous = sampled && time == c->time;
    time = c->time;
    sampled = true;
    if (!simultaneous || c->error < error || (c->error == error &&
        (c->loc.X < loc.X || (c->loc.X == loc.X && (c->loc.Y < loc.Y ||
        (c->loc.Y == loc.Y && c->loc.Z < loc.Z)))))) {
        loc = c->loc;
        velocity = c->velocity;
        error = c->error;
    }
    probe = (simultaneous && probe) || c->probe;
    if (c->d_pas > 0.f) {
        d_pas = passiveTime == time ? FMath::Max(d_pas, c->d_pas) : c->d_pas;
        passiveTime = time;
    }
    if (c->d_act > 0.f) {
        d_act = activeTime == time ? FMath::Max(d_act, c->d_act) : c->d_act;
        activeTime = time;
    }
    AppendHistory();
}

void
SimContact::ClearTrack()
{
	delete[] track;
	track = nullptr;
	ntrack = 0;
}

void
SimContact::UpdateTrack()
{
    // Capture both components of a precise measurement at the same scan.
    // Bearing-only contacts retain the range bin supplied by the sensor.
    if (!ship && !shot) return;
    if (error == 0.) {
        loc = ship ? ship->GetLocation() : shot->GetLocation();
        velocity = ship ? ship->GetVelocity() : shot->GetVelocity();
    }
    else velocity = FVector::ZeroVector;
    time = Game::GetGameTime();
    if (d_pas > 0.f) passiveTime = time;
    if (d_act > 0.f) activeTime = time;
    sampled = pending = true;
    AppendHistory();
}

void SimContact::AppendHistory()
{
    if (shot || (ship && ship->IsGroundUnit()))
		return;

	if (!track) {
		track = new  FVector[Game::DefaultTrackLength];
		track[0] = loc;
		ntrack = 1;
		track_time = time;
	}

	else if (time - track_time > (DWORD)Game::DefaultTrackUpdate) {
		if (loc != track[0]) {
			for (int i = Game::DefaultTrackLength - 2; i >= 0; i--)
				track[i + 1] = track[i];

			track[0] = loc;
			if (ntrack < Game::DefaultTrackLength) ntrack++;
		}

		track_time = time;
	}
}

// +----------------------------------------------------------------------+

FVector
SimContact::TrackPoint(int i) const
{
	if (track && i < ntrack)
		return track[i];

	return FVector::ZeroVector;
}
