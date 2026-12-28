/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (c) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         CameraManager.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Camera Manager singleton manages the main view camera based on the current ship
	(Renamed from CameraDirector to avoid Unreal Engine filename collisions)
*/

#include "CameraManager.h"
#include "CarrierActor.h"
#include "EngineUtils.h"
#include "Engine/World.h"

#include "Ship.h"
#include "SimElement.h"
#include "FlightDeck.h"
#include "ShipDesign.h"
#include "SimContact.h"
#include "Sim.h"
#include "JanekStationShipActor.h"
#include "StarSystem.h"
#include "Terrain.h"
#include "HUDView.h"
#include "DetailSet.h"
#include "Starshatter.h"
#include "Game.h"

// Minimal Unreal types used by this implementation:
#include "Math/UnrealMathUtility.h"   // FMath::Sin/Cos/Abs, PI
#include "Math/Vector.h"             // FVector
#include "Math/RotationMatrix.h"

// +----------------------------------------------------------------------+

CameraManager* CameraManager::instance = 0;

static double range_max_limit = 300e3;

// +----------------------------------------------------------------------+

CameraManager*
CameraManager::GetInstance()
{
	if (!instance)
		instance = new CameraManager;

	return instance;
}

// +----------------------------------------------------------------------+

CameraManager::CameraManager()
	: mode(MODE_COCKPIT),
	requested_mode(MODE_NONE),
	old_mode(MODE_NONE),
	camera(),
	ship(0),
	region(0),
	external_body(0),
	external_ship(0),
	external_point(FVector::ZeroVector),
	base_loc(FVector::ZeroVector),
	virt_az(0),
	virt_el(0),
	virt_x(0),
	virt_y(0),
	virt_z(0),
	azimuth(PI / 4),
	elevation(PI / 4),
	az_rate(0),
	el_rate(0),
	range_rate(0),
	range(0),
	range_min(100),
	range_max(range_max_limit),
	base_range(0),
	transition(0),
	sim(0),
	hud(0)
{
	instance = this;
}

// +--------------------------------------------------------------------+

CameraManager::~CameraManager()
{
	if (instance == this)
		instance = 0;
}

// +--------------------------------------------------------------------+

void
CameraManager::Reset()
{
	mode = MODE_COCKPIT;
	requested_mode = MODE_NONE;
	old_mode = MODE_NONE;

	sim = 0;
	ship = 0;
	region = 0;
	external_ship = 0;
	external_body = 0;
	scripted_view_ship = nullptr;
	bPlanetaryCinematicOrbit = false;
	bCarrierLaunchCameraHeld = false;
	bLaunchBayAnchorValid = false;
	LaunchBayAnchorCarrier = nullptr;
	transition = 0;
	hud = 0;
}

// +--------------------------------------------------------------------+

void
CameraManager::SetShip(Ship* s)
{
	sim = Sim::GetSim();
	hud = HUDView::GetInstance();

	// can't take control of a dead ship:
	if (s && (s->GetLife() == 0 || s->IsDying() || s->IsDead()))
		return;

	// leaving the old ship, so make sure it is visible:
	if (ship && ship != s) {
		ship->ShowRep();
		ship->HideCockpit();
	}

	// taking control of the new ship:
	if (ship != s) {
		scripted_view_ship = nullptr;
		bCarrierLaunchCameraHeld = false;
		bLaunchBayAnchorValid = false;
		LaunchBayAnchorCarrier = nullptr;
	}
	ship = s;

	if (ship) {
		Observe(ship);
		region = ship->GetRegion();

		if (sim && ship->GetRegion() != sim->GetActiveRegion())
			sim->ActivateRegion(ship->GetRegion());

		range = ship->GetRadius() * 4;

		if (mode == MODE_COCKPIT)
			mode = MODE_CHASE;

		SetMode(MODE_COCKPIT);
		ExecFrame(0);
	}
}

void
CameraManager::SetMode(int m, double t)
{
	if (m != MODE_CHASE)
		scripted_chase_offset.Reset();
	if (requested_mode == m)
		return;

	external_point = FVector::ZeroVector;

	// save current mode for after transition:
	if (m == MODE_DROP && mode != MODE_DROP)
		old_mode = mode;

	// if manually leaving drop mode, forget about restoring the previous mode:
	else if (m != MODE_DROP && mode == MODE_DROP)
		old_mode = MODE_NONE;

	if (m == MODE_VIRTUAL && ship && !ship->GetCockpit())
		return;

	// Leaving orbital mode explicitly ends planet-only camera ownership.
	// The next authored planetary SetViewOrbital() may acquire it again.
	if (m != MODE_ORBIT && m != MODE_TRANSLATE && m != MODE_ZOOM && m != MODE_NONE)
		bPlanetaryCinematicOrbit = false;

	if (mode == m) {
		if (mode == MODE_TARGET || mode == MODE_ORBIT)
			CycleViewObject();
		return;
	}

	if (m > MODE_NONE && m < MODE_LAST) {
		if (m <= MODE_VIRTUAL) {
			requested_mode = m;
			transition = t;
			external_ship = nullptr;
			ClearGroup();

			// no easy way to do a smooth transition between certain modes, so go immediately:
			if ((mode == MODE_TARGET && m == MODE_CHASE) ||
				(mode == MODE_COCKPIT && m == MODE_VIRTUAL) ||
				(mode == MODE_VIRTUAL && m == MODE_COCKPIT))
			{
				mode = m;
				requested_mode = 0;
				transition = 0;
			}
		}
		else if (m == MODE_TRANSLATE || m == MODE_ZOOM) {
			requested_mode = m;
			transition = t;
			base_range = range;
		}
		else if (m >= MODE_DOCKING) {
			mode = m;
			transition = 0;
			external_ship = nullptr;
			ClearGroup();
		}

		virt_az = 0;
		virt_el = 0;
		virt_x = 0;
		virt_y = 0;
		virt_z = 0;
	}
}

// +--------------------------------------------------------------------+

static const char* get_camera_mode_name(int m)
{
	switch (m) {
	default:
	case CameraManager::MODE_NONE:      return "";
	case CameraManager::MODE_COCKPIT:   return "";
	case CameraManager::MODE_CHASE:     return "Chase Cam";
	case CameraManager::MODE_TARGET:    return "Padlock";
	case CameraManager::MODE_THREAT:    return "Threatlock";
	case CameraManager::MODE_VIRTUAL:   return "Virtual";
	case CameraManager::MODE_ORBIT:
	case CameraManager::MODE_TRANSLATE:
	case CameraManager::MODE_ZOOM:      return "Orbit Cam";
	case CameraManager::MODE_DOCKING:   return "Dock Cam";
	case CameraManager::MODE_DROP:      return "";
	}
}

const char*
CameraManager::GetModeName()
{
	const int m = GetCameraMode();

	if (m != CameraManager::MODE_VIRTUAL) {
		return get_camera_mode_name(m);
	}
	else if (instance) {
		if (instance->virt_az > 30 * DEGREES && instance->virt_az < 100 * DEGREES)
			return "RIGHT";
		else if (instance->virt_az >= 100 * DEGREES)
			return "RIGHT-AFT";
		else if (instance->virt_az < -30 * DEGREES && instance->virt_az > -100 * DEGREES)
			return "LEFT";
		else if (instance->virt_az <= -100 * DEGREES)
			return "LEFT-AFT";
		else if (instance->virt_el > 15 * DEGREES)
			return "UP";
		else if (instance->virt_el < -15 * DEGREES)
			return "DOWN";

		return get_camera_mode_name(m);
	}

	return "";
}

int
CameraManager::GetCameraMode()
{
	if (instance) {
		int op_mode = instance->mode;
		if (instance->requested_mode > instance->mode)
			op_mode = instance->requested_mode;
		return op_mode;
	}

	return 0;
}

void
CameraManager::SetCameraMode(int m, double t)
{
	if (instance)
		instance->SetMode(m, t);
}

// +--------------------------------------------------------------------+

void
CameraManager::ClearGroup()
{
	external_group.clear();
}

// +--------------------------------------------------------------------+

void
CameraManager::CycleViewObject()
{
	if (!ship) return;
	Ship* const Current = external_ship;
	external_ship = nullptr;

	ListIter<SimContact> iter = ship->GetContactList();
	while (++iter && !external_ship) {
		SimContact* c = iter.value();
		Ship* c_ship = c ? c->GetShip() : nullptr;

		if (c_ship && !Current) {
			external_ship = c_ship;
		}
		else if (Current && c_ship == Current) {
			while (++iter && !external_ship) {
				c = iter.value();
				if (c && c->ActLock())
					external_ship = c->GetShip();
			}
		}
	}

	if (external_ship != Current) {
		if (external_ship) {
			if (external_ship->GetLife() == 0 || external_ship->IsDying() || external_ship->IsDead()) {
				external_point = external_ship->GetLocation(); // FVector in UE port
				external_ship = nullptr;
			}
			else {
				Observe(external_ship);
			}
		}

		if (mode == MODE_ORBIT) {
			SetMode(MODE_TRANSLATE);
			ExternalRange(1);
		}
	}
}

// +--------------------------------------------------------------------+

void
CameraManager::CommitScriptedOrbit()
{
    // Legacy SetMode(MODE_ORBIT) may be ignored if a matching request is
    // pending, or may leave old_mode armed after a DropCam transition.
    // Only a scripted camera event calls this method. Gameplay SetMode retains
    // its original transition/restore semantics.
    const int PreviousMode = mode;
    const int PreviousRequest = requested_mode;
    const int PreviousRestore = old_mode;
    mode = MODE_ORBIT;
    requested_mode = MODE_NONE;
    old_mode = MODE_NONE;
    transition = 0;
    base_loc = FVector::ZeroVector;
    external_point = FVector::ZeroVector;
    UE_LOG(LogTemp, Display,
        TEXT("[Phase9CinematicOrbitCommit] Previous=%d Requested=%d Restore=%d Effective=%d"),
        PreviousMode, PreviousRequest, PreviousRestore, GetMode());
}

// +---------------------------------------------------------------------+

void CameraManager::SetScriptedCockpitView(Ship* target)
{
	if (!ship || !target)
		return;

	SetViewObject(target, true, true);
	mode = MODE_COCKPIT;
	requested_mode = MODE_NONE;
	old_mode = MODE_NONE;
	transition = 0;
}

void
CameraManager::SetViewOrbital(Orbital* orb)
{
	scripted_view_ship = nullptr;
	external_body = orb;
	// A selected planet owns only its own cinematic orbit. Clearing the body
	// immediately restores original ship/Blockade Runner transition behavior.
	bPlanetaryCinematicOrbit = (orb != nullptr);

	if (external_body) {
		range_min = external_body->Radius() * 2.5;
		ClearGroup();
		external_ship = 0;

		if (sim) {
			region = sim->FindNearestSpaceRegion(orb);
			if (region)
				sim->ActivateRegion(region);
		}

		if (ship && !region)
			region = ship->GetRegion();
	}
}

// +--------------------------------------------------------------------+

void
CameraManager::SetViewObject(Ship* obj, bool quick, bool bScriptedCameraEvent)
{
	UE_LOG(LogTemp, Warning,
		TEXT("[Phase9SetViewObject] Target='%s' CameraShip='%s' Mode=%d"),
		obj ? ANSI_TO_TCHAR(obj->GetName()) : TEXT("<null>"),
		ship ? ANSI_TO_TCHAR(ship->GetName()) : TEXT("<null>"), mode);
	if (!ship) return;
	// Script authorization belongs to the current camera target, not to every external camera.
	if (!bScriptedCameraEvent) scripted_view_ship = nullptr;
	scripted_chase_offset.Reset();

	if (!obj) {
		obj = ship;
		region = ship->GetRegion();
	}

	external_body = nullptr;
	bPlanetaryCinematicOrbit = false;
	external_point = FVector::ZeroVector;

	Starshatter* stars = Starshatter::GetInstance();

	if (!bScriptedCameraEvent && obj->GetIFF() != ship->GetIFF() && (!stars || !stars->InCutscene())) {
		// only view solid contacts:
		SimContact* c = ship->FindContact(obj);
		if (!c || !c->ActLock())
			return;
	}

	if (mode == MODE_TARGET) {
		ClearGroup();
		external_ship = nullptr;
	}
	else if (mode >= MODE_ORBIT) {
		if (quick) {
			mode = MODE_ORBIT;
			transition = 0;
			// Phase 9: a scripted quick orbit supersedes any unfinished
			// cockpit/drop transition.  Otherwise GetMode() continues to
			// report requested_mode (often MODE_COCKPIT) even while the
			// actual camera is orbiting a station. This skips the UE
			// station projection/framing path for Trellis-Solus.
			if (bScriptedCameraEvent) {
				requested_mode = MODE_NONE;
				UE_LOG(LogTemp, Display,
					TEXT("[Phase9QuickOrbitModeResolved] Target='%s' EffectiveMode=%d"),
					obj ? ANSI_TO_TCHAR(obj->GetName()) : TEXT("<null>"), GetMode());
			}
		}
		else {
			SetMode(MODE_TRANSLATE);
		}

		if (external_group.size()) {
			ClearGroup();
			external_ship = nullptr;
		}
		else {
			if ((obj == external_ship) || (obj == ship && external_ship == nullptr)) {
				if (!quick)
					SetMode(MODE_ZOOM);
			}
			else if (external_ship) {
				external_ship = nullptr;
			}
		}
	}

	if (external_ship != obj) {
		external_ship = obj;

		if (external_ship) {
			region = external_ship->GetRegion();

			if (external_ship->GetLife() == 0 || external_ship->IsDying() || external_ship->IsDead()) {
				external_ship = nullptr;
				range_min = 100;
			}
			else {
				Observe(external_ship);

				if (sim)
					sim->ActivateRegion(external_ship->GetRegion());

				range_min = external_ship->GetRadius() * 1.5;
			}
		}

		Observe(external_ship);
		ExternalRange(1);
	}
	if (bScriptedCameraEvent) {
		scripted_view_ship = (external_ship == obj) ? obj : nullptr;
		UE_LOG(LogTemp, Warning, TEXT("[Phase9ScriptedStationBind] Requested='%s' Bound='%s' Mode=%d"),
			obj ? ANSI_TO_TCHAR(obj->GetName()) : TEXT("<null>"),
			external_ship ? ANSI_TO_TCHAR(external_ship->GetName()) : TEXT("<null>"), mode);
	}
}

// +--------------------------------------------------------------------+

bool
CameraManager::Update(SimObject* obj)
{
	if (!obj)
		return SimObserver::Update(obj);

	if (obj->GetType() == ESimObject::SHIP) {
		Ship* s = (Ship*)obj;

		if (ship == s)
			ship = nullptr;

		if (scripted_view_ship == s) scripted_view_ship = nullptr;

		if (external_ship == s) {
			external_point = s->GetLocation(); // FVector
			external_ship = nullptr;
		}

		if (external_group.contains(s))
			external_group.remove(s);
	}

	return SimObserver::Update(obj);
}

// +--------------------------------------------------------------------+

void
CameraManager::ExecFrame(double seconds)
{
	if (!ship)
		return;

	hud = HUDView::GetInstance();

	// Planet-only camera ownership: preserve the authored orbit while a real
	// Orbital is focused. Ship/Blockade Runner/DropCam sequences keep the
	// original flight-phase transitions below, byte-for-byte.
	const bool bKeepPlanetOrbit = bPlanetaryCinematicOrbit && external_body != nullptr;
	if (!bKeepPlanetOrbit) {
	const EOPSMode flight_phase = ship->GetFlightPhase();

	// Launch-camera ownership is latched for the current player fighter. Do not
	// surrender the view merely because the hangar detaches the deck pointer or
	// changes the flight phase on the button press.
	FlightDeck* LaunchViewDeck = ship->GetDock();
	const bool bOnCarrierLaunchDeck = LaunchViewDeck && LaunchViewDeck->IsLaunchDeck();
	const Ship* LaunchCarrier = bOnCarrierLaunchDeck ? LaunchViewDeck->GetCarrier() : ship->GetCarrier();
	if (!LaunchCarrier && ship->GetElement())
		LaunchCarrier = ship->GetElement()->GetCarrier();
	if (!LaunchCarrier && bCarrierLaunchCameraHeld)
		LaunchCarrier = LaunchBayAnchorCarrier;

	// First sight of an ALERT fighter establishes a physical starting point.
	// ACTIVE is a state, not a geometric proof the ship has cleared the bay.
    // The simulation keeps the fighter in LAUNCH until it clears the tube.
    const bool bLaunchCompleted = bCarrierLaunchCameraHeld && flight_phase >= EOPSMode::ACTIVE;
    if (bLaunchCompleted || ship->IsDead() || ship->IsDying())
	{
		// Retract only as the held launch view hands off to the flight camera.
		if (bLaunchCompleted && bCarrierLaunchCameraHeld && !ship->IsDead() && !ship->IsDying())
		{
			ship->RaiseGear();
			UE_LOG(LogTemp, Display, TEXT("[CarrierLaunch][GEAR_CAMERA_HANDOFF] Fighter='%hs'"), ship->GetName());
		}
		bCarrierLaunchCameraHeld = false;
		bLaunchBayAnchorValid = false;
		LaunchBayAnchorCarrier = nullptr;
		UE_LOG(LogTemp, Display, TEXT("[CarrierLaunch][CAMERA_RELEASE] Fighter='%hs' Clear=%d"),
			ship->GetName(), bLaunchCompleted ? 1 : 0);
	}
	else if ((LaunchCarrier || bCarrierLaunchCameraHeld) &&
		((flight_phase >= EOPSMode::ALERT && flight_phase < EOPSMode::ACTIVE) || bCarrierLaunchCameraHeld) &&
		!ship->IsDead())
	{
		bCarrierLaunchCameraHeld = true;
	}

	const bool bFollowLaunchingFighter =
		bCarrierLaunchCameraHeld && !bKeepPlanetOrbit;

	if (bFollowLaunchingFighter)
	{
		// Commit rather than request a mode transition. Otherwise the
		// flight-phase camera policy below can replace CHASE with DOCKING
		// or COCKPIT before the fighter leaves the bay.
		mode = MODE_CHASE;
		requested_mode = MODE_NONE;
		old_mode = MODE_NONE;
		transition = 0.0;
		external_ship = nullptr;
	}
	else if (flight_phase < EOPSMode::LOCKED)
		SetMode(MODE_DOCKING);

	if (!bFollowLaunchingFighter && ship->IsAirborne()) {
		if (flight_phase >= EOPSMode::DOCKING)
			SetMode(MODE_DOCKING);
	}
	else if (!bFollowLaunchingFighter) {
		if (flight_phase >= EOPSMode::RECOVERY)
			SetMode(MODE_DOCKING);
	}

	if (!bFollowLaunchingFighter && flight_phase >= EOPSMode::LOCKED && flight_phase < EOPSMode::ACTIVE) {
		const int m = GetMode();
		if (m != MODE_COCKPIT && m != MODE_VIRTUAL)
			SetMode(MODE_COCKPIT);
	}

	if (!bFollowLaunchingFighter && ship->InTransition()) {
		SetMode(MODE_DROP);
	}
	// automatically restore mode after transition:
	else if (!bFollowLaunchingFighter && old_mode != MODE_NONE) {
		mode = old_mode;
		requested_mode = old_mode;
		old_mode = MODE_NONE;
	}

	} else if (mode != MODE_ORBIT || requested_mode != MODE_NONE || old_mode != MODE_NONE) {
		// Gameplay flight-phase state may not steal a scripted planetary orbit.
		mode = MODE_ORBIT;
		requested_mode = MODE_NONE;
		old_mode = MODE_NONE;
		transition = 0.0;
	}

	int op_mode = mode;
	if (requested_mode > mode)
		op_mode = requested_mode;

	Starshatter* stars = Starshatter::GetInstance();

	// if we are in padlock, and have not locked a ship, try to padlock the current target:
	if (op_mode == MODE_TARGET && !external_ship) {
		SimObject* tgt = ship->GetTarget();
		if (tgt && tgt->GetType() == ESimObject::SHIP)
			SetViewObject((Ship*)tgt);
	}
	// if in an external mode, check the external ship:
	else if (op_mode >= MODE_TARGET && op_mode <= MODE_ZOOM) {
		if (external_ship && external_ship != ship && !stars->InCutscene() && external_ship != scripted_view_ship) {
			SimContact* c = ship->FindContact(external_ship);
			if (!c || !c->ActLock()) {
				SetViewObject(ship);
			}
		}
	}

	if (scripted_view_ship && external_ship == scripted_view_ship) {
		static Ship* LastReportedScriptedView = nullptr;
		if (LastReportedScriptedView != scripted_view_ship) {
			UE_LOG(LogTemp, Warning, TEXT("[Phase9ScriptedStationRetained] Target='%s' Mode=%d"),
				ANSI_TO_TCHAR(scripted_view_ship->GetName()), op_mode);
			LastReportedScriptedView = scripted_view_ship;
		}
	}

	if (ship->GetRep()) {
		if (op_mode == MODE_COCKPIT) {
			ship->HideRep();
			ship->HideCockpit();
		}
		else if (op_mode == MODE_VIRTUAL || op_mode == MODE_TARGET) {
			if (ship->GetCockpit()) {
				ship->HideRep();
				ship->ShowCockpit();
			}
			else {
				ship->ShowRep();
			}
		}
		else {
			ship->GetRep()->SetForeground(op_mode == MODE_DOCKING);
			ship->ShowRep();
			ship->HideCockpit();
		}
	}

    // Native cockpits also exist when the legacy Solid representation is absent.
    ship->SetNativeCockpitRequested(op_mode==MODE_COCKPIT || op_mode==MODE_VIRTUAL || op_mode==MODE_TARGET);

	if (hud && hud->Ambient() != FColor::Black)
		sim->GetScene()->SetAmbient(hud->Ambient());
	else
		sim->GetScene()->SetAmbient(sim->GetStarSystem()->GetAmbient());

	switch (op_mode) {
	default:
	case MODE_COCKPIT:      Cockpit(seconds);    break;
	case MODE_CHASE: {
		// Keep the runway view until the fighter reaches the ground camera handoff altitude.
		constexpr double GroundCameraHandoffMSL = 1000.0;
		if (bCarrierLaunchCameraHeld &&
			(ship->GetFlightPhase() != EOPSMode::TAKEOFF || ship->GetAltitudeMSL() < GroundCameraHandoffMSL))
			LaunchBayChase(seconds);
		else
			Chase(seconds);
		break;
	}
	case MODE_TARGET:       Target(seconds);     break;
	case MODE_THREAT:       Threat(seconds);     break;
	case MODE_VIRTUAL:      Virtual(seconds);    break;
	case MODE_ORBIT:
	case MODE_TRANSLATE:
	case MODE_ZOOM:         Orbit(seconds);      break;
	case MODE_DOCKING:      Docking(seconds);    break;
	case MODE_DROP:         Drop(seconds);       break;
	}

	if (ship->GetShake() > 0 &&
		(op_mode < MODE_ORBIT || (op_mode == MODE_VIRTUAL && ship->GetCockpit())))
	{
		const FVector Vib = ship->GetVibration() * 0.2f;
		camera.MoveBy(Vib);
		camera.Aim(0, Vib.Y, Vib.Z);
	}

	Transition(seconds);

	{
		const FVector Cam = camera.Pos();
		DetailSet::SetReference(region, Cam);
	}
}

// +--------------------------------------------------------------------+

void
CameraManager::Cockpit(double seconds)
{
	camera.Clone(ship->GetCam());

	const FVector Bridge = ship->GetBridgeLocation();

	const FVector Cpos =
		camera.Pos() +
		camera.vrt() * Bridge.X +
		camera.vpn() * Bridge.Y +
		camera.vup() * Bridge.Z;

	camera.MoveTo(Cpos);
}

// +--------------------------------------------------------------------+

void
CameraManager::Virtual(double seconds)
{
	camera.Clone(ship->GetCam());

	const FVector Bridge = ship->GetBridgeLocation();

	const FVector Cpos =
		camera.Pos() +
		camera.vrt() * (float)(Bridge.X + virt_x) +
		camera.vpn() * (float)(Bridge.Y + virt_z) +
		camera.vup() * (float)(Bridge.Z + virt_y);

	camera.MoveTo(Cpos);

	camera.Yaw(virt_az);
	camera.Pitch(-virt_el);

	const double fvaz = FMath::Abs(virt_az);
	const double fvel = FMath::Abs(virt_el);

	if (fvaz > 0.01 * DEGREES && fvaz < 15 * DEGREES) {
		const double bleed = fvaz * 2;
		virt_az += (virt_az > 0 ? -1.0 : 1.0) * bleed * seconds;
	}

	if (fvel > 0.01 * DEGREES && fvel < 15 * DEGREES) {
		const double bleed = fvel;
		virt_el += (virt_el > 0 ? -1.0 : 1.0) * bleed * seconds;
	}
}

// +--------------------------------------------------------------------+

void CameraManager::SetScriptedChaseView(Ship* target, const FVector& offset)
{
	mode = MODE_CHASE;
	requested_mode = MODE_NONE;
	transition = 0;
	SetViewObject(target, true, true);
	scripted_chase_offset = offset;
	scripted_chase_orientation.Reset();
}

void
CameraManager::Chase(double seconds)
{
	double step = 1.0;

	if (requested_mode == MODE_COCKPIT)
		step = transition;
	else if (requested_mode == MODE_CHASE)
		step = 1.0 - transition;

	const bool bScriptedChase = scripted_view_ship && scripted_chase_offset.IsSet();
	auto* subject = bScriptedChase ? scripted_view_ship : ship;
	camera.Clone(subject->GetCam());

	if (bScriptedChase)
	{
		const FQuat Desired = FRotationMatrix::MakeFromXZ(camera.vpn(), camera.vup()).ToQuat();
		if (scripted_chase_orientation.IsSet())
		{
			const double Arc = scripted_chase_orientation->AngularDistance(Desired);
			const double Dt = FMath::Clamp(seconds, 0.0, 0.1);
			const double Alpha = FMath::Min(1.0 - FMath::Exp(-Dt / .45),
				FMath::DegreesToRadians(14.0) * Dt / FMath::Max(Arc, UE_DOUBLE_SMALL_NUMBER));
			scripted_chase_orientation = FQuat::Slerp(*scripted_chase_orientation, Desired, Alpha);
		}
		else
		{
			scripted_chase_orientation = Desired;
		}
		const FVector Eye = camera.Pos();
		camera.LookAt(Eye + scripted_chase_orientation->GetForwardVector(), Eye,
			scripted_chase_orientation->GetUpVector());
	}

	FVector VelocityDir = camera.vpn();

	const FVector ShipVel = subject->GetVelocity();
	if (ShipVel.Length() > 10.0f) {
		VelocityDir = ShipVel.GetSafeNormal();
		VelocityDir *= 0.25f;
		VelocityDir += camera.vpn() * 2.0f;
		VelocityDir = VelocityDir.GetSafeNormal();
	}

	const bool bAuthoredOffset = bScriptedChase && !scripted_chase_offset->IsNearlyZero();
	FVector Chase = bAuthoredOffset
		? scripted_chase_offset.GetValue() : subject->GetChaseLocation();
	if (bScriptedChase)
	{
		InboundSlot* Inbound = subject->GetInbound();
		const FlightDeck* Deck = Inbound ? Inbound->GetDeck() : nullptr;
		const Ship* Carrier = Deck ? Deck->GetCarrier() : nullptr;
		const auto* CarrierActor = Carrier ? Cast<ACarrierActor>(Carrier->GetNativePresentation()) : nullptr;
		if (CarrierActor && CarrierActor->HasRecoveryBay(Deck->GetIndex()))
		{
			const FVector Final = (Deck->EndPoint() - Deck->StartPoint()).GetSafeNormal();
			const double ToThreshold = (Deck->StartPoint() - subject->GetLocation()) | Final;
			const double BayBlend = 1.0 - FMath::SmoothStep(900.0, 1700.0, ToThreshold);
			// Bring the camera below the bay roof before crossing the sill. Once
			// on final, use the deck heading so arrest does not jerk the offset.
			Chase = FMath::Lerp(Chase, FVector(8.0, -95.0, 12.0), BayBlend);
			VelocityDir = FMath::Lerp(VelocityDir, Final, BayBlend).GetSafeNormal();
		}
	}
	const FVector Bridge = subject->GetBridgeLocation();

	const FVector Cpos =
		camera.Pos() +
		camera.vrt() * (Bridge.X * (float)(1.0 - step)) +
		camera.vrt() * (bAuthoredOffset ? Chase.X * step : 0.0) +
		camera.vpn() * (Bridge.Y * (float)(1.0 - step)) +
		camera.vup() * (Bridge.Z * (float)(1.0 - step)) +
		VelocityDir * (Chase.Y * (float)step) +
		camera.vup() * (Chase.Z * (float)step);

	camera.MoveTo(Cpos);
}

// +--------------------------------------------------------------------+
// Third-person launch-bay presentation. Do not use the carrier bay camera
// position here: a bay camera can look at the rear wall instead of the ship.
// Both the camera and fighter are expressed in the same legacy camera frame.
void
CameraManager::LaunchBayChase(double seconds)
{
    if (!ship)
        return;

    FlightDeck* Deck = ship->GetDock();
    const Ship* Carrier = Deck && Deck->IsLaunchDeck()
        ? Deck->GetCarrier() : ship->GetCarrier();
    if (!Carrier && ship->GetElement())
        Carrier = ship->GetElement()->GetCarrier();
    if (!Carrier && bCarrierLaunchCameraHeld)
        Carrier = LaunchBayAnchorCarrier;

    if (const auto* Base=Carrier ? Cast<AJanekStationShipActor>(Carrier->GetNativePresentation()) : nullptr)
    {
        FVector Eye,Target;
        if (Base->DepartureCamera(*ship,Eye,Target))
        {
            camera.LookAt(Target,Eye,Carrier->GetCam().vup());
            return;
        }
    }
    // Same presentation converter as the 3D carrier/fighter. Do not alter
    // authored coordinates or translate/rotate the fighter itself.
    FVector Focus = ship->GetLocation();
    if (Carrier && GWorld)
    {
        for (TActorIterator<ACarrierActor> It(GWorld); It; ++It)
        {
            ACarrierActor* Actor = *It;
            if (IsValid(Actor) && Actor->GetCarrierSimulation() == Carrier)
            {
                Focus = Actor->ConvertDeckFighterToLegacyCamera(ship);
                break;
            }
        }
    }

    // Capture the known-good 180-degree view ONCE while staged. The old
    // implementation moved this camera with the fighter each frame and
    // thereby immediately left the carrier bay when LAUNCH was pressed.
    // Presentation binding can complete after the first ALERT tick. Refresh the
    // parked anchor until launch begins; then hold it fixed through departure.
    if (!bLaunchBayAnchorValid || LaunchBayAnchorCarrier != Carrier ||
        ship->GetFlightPhase() == EOPSMode::ALERT)
    {
        const FVector Forward = ship->GetCam().vpn().GetSafeNormal();
        const FVector Up = ship->GetCam().vup().GetSafeNormal();
        const FVector ChaseOffset = ship->GetChaseLocation();
        const double Radius = FMath::Max(static_cast<double>(ship->GetRadius()), 1.0);
        const double Back = FMath::Max(FMath::Abs(static_cast<double>(ChaseOffset.Y)), Radius * 3.0);
        const double Height = FMath::Max(FMath::Abs(static_cast<double>(ChaseOffset.Z)), Radius * 1.25);
        const FVector InitialLocation = Focus - Forward * Back + Up * Height;

        LaunchBayAnchorCarrier = Carrier;
        if (Carrier)
        {
            const FVector Delta = InitialLocation - Carrier->GetLocation();
            LaunchBayAnchorLocal = FVector(
                FVector::DotProduct(Delta, Carrier->GetCam().vpn().GetSafeNormal()),
                FVector::DotProduct(Delta, Carrier->GetCam().vrt().GetSafeNormal()),
                FVector::DotProduct(Delta, Carrier->GetCam().vup().GetSafeNormal()));
        }
        else
        {
            LaunchBayAnchorLocal = InitialLocation;
        }
        bLaunchBayAnchorValid = true;
        UE_LOG(LogTemp, VeryVerbose, TEXT("[CarrierLaunch][BAY_CAMERA_ANCHORED] Fighter='%hs' Carrier='%hs'"),
            ship->GetName(), Carrier ? Carrier->GetName() : "<none>");
    }

    FVector CameraLocation = LaunchBayAnchorLocal;
    if (Carrier)
    {
        CameraLocation = Carrier->GetLocation()
            + Carrier->GetCam().vpn().GetSafeNormal() * LaunchBayAnchorLocal.X
            + Carrier->GetCam().vrt().GetSafeNormal() * LaunchBayAnchorLocal.Y
            + Carrier->GetCam().vup().GetSafeNormal() * LaunchBayAnchorLocal.Z;
    }

    // Remain physically inside the carrier bay while tracking the moving
    // fighter. Normal chase resumes only after the authored launch exit.
    const FVector ViewUp = Carrier ? Carrier->GetCam().vup() : ship->GetCam().vup();
    camera.LookAt(Focus, CameraLocation, ViewUp);
}

// +--------------------------------------------------------------------+
void
CameraManager::Target(double seconds)
{
	// If external_point is already an FVector in your UE port, just use it.
	// If it's still a legacy Point type, ensure it can convert to FVector, or keep this explicit mapping.
	FVector TargetLoc(external_point.X, external_point.Y, external_point.Z);

	if (external_ship) {
		TargetLoc = external_ship->GetLocation();
	}

	// If we have no meaningful external target (or it's our own ship), fall back:
	if (!external_ship || external_ship == ship) {
		if (external_point.IsZero()) {
			if (ship && ship->GetCockpit())
				Virtual(seconds);
			else
				Orbit(seconds);

			return;
		}
	}

	// transition step:
	double Step = 1.0;

	if (requested_mode == MODE_COCKPIT)
		Step = transition;
	else if (requested_mode == MODE_TARGET)
		Step = 1.0 - transition;

	if (ship && ship->GetCockpit()) {
		// internal padlock:
		Cockpit(seconds);

		// If camera.Padlock takes FVector and radians, this is fine.
		// If it takes legacy Point, convert TargetLoc back to that type (but prefer FVector in UE).
		camera.Padlock(TargetLoc, 3.0 * PI / 4.0, PI / 8.0, PI / 3.0);
	}
	else {
		// external padlock:
		const FVector ShipLoc = ship ? ship->GetLocation() : FVector::ZeroVector;

		FVector Delta = TargetLoc - ShipLoc;
		Delta = Delta.GetSafeNormal(); // UE-safe normalize (handles zero length)

		const double Radius = ship ? ship->GetRadius() : 0.0;

		Delta *= (float)(-5.0 * Radius * Step);
		Delta.Y += (float)(Radius * Step);

		camera.MoveTo(ShipLoc + Delta);
		camera.LookAt(TargetLoc);
	}
}


// +--------------------------------------------------------------------+

void
CameraManager::Threat(double seconds)
{
	Chase(seconds);
}

// +--------------------------------------------------------------------+

void
CameraManager::Orbit(double seconds)
{
	// UE: clamp delta-time
	if (seconds < 0.0)        seconds = 0.0;
	else if (seconds > 0.2)   seconds = 0.2;

	// Use UE vectors for spatial math in this function:
	FVector Cpos = ship ? ship->GetLocation() : FVector::ZeroVector;
	const int32 OpMode = GetCameraMode();
	(void)OpMode; // retained for parity / potential future use

	// auto rotate
	azimuth += az_rate * seconds;
	elevation += el_rate * seconds;
	range *= (1.0 + range_rate * seconds);

	// Determine orbit focus + min range
	if (external_body && external_body->Rep()) {
		range_min = external_body->Radius() * 2.5;
		Cpos = external_body->Rep()->Location();
	}
	else if (external_group.size()) {
		FVector Neg(1e9, 1e9, 1e9);
		FVector Pos(-1e9, -1e9, -1e9);

		ListIter<Ship> iter(external_group);
		while (++iter) {
			const FVector Loc = iter->GetLocation();

			if (Loc.X < Neg.X) Neg.X = Loc.X;
			if (Loc.X > Pos.X) Pos.X = Loc.X;
			if (Loc.Y < Neg.Y) Neg.Y = Loc.Y;
			if (Loc.Y > Pos.Y) Pos.Y = Loc.Y;
			if (Loc.Z < Neg.Z) Neg.Z = Loc.Z;
			if (Loc.Z > Pos.Z) Pos.Z = Loc.Z;
		}

		const double dx = (double)(Pos.X - Neg.X);
		const double dy = (double)(Pos.Y - Neg.Y);
		const double dz = (double)(Pos.Z - Neg.Z);

		// UE: compute max extent cleanly
		const double maxExtent = FMath::Max(dx, FMath::Max(dy, dz));
		range_min = maxExtent * 1.2;

		// focus on median location:
		Cpos = Neg + FVector((float)(dx * 0.5), (float)(dy * 0.5), (float)(dz * 0.5));
	}
	else if (external_ship) {
		range_min = external_ship->GetRadius() * 1.5;
		Cpos = external_ship->GetLocation();
	}
	else if (ship) {
		range_min = ship->GetRadius() * 1.5;
		Cpos = ship->GetLocation();
	}

	if (range < range_min)
		range = range_min;

	double er = range;
	double az = azimuth;
	double el = elevation;

	// MODE_TRANSLATE: blend focus point toward base_loc
	if (requested_mode == MODE_TRANSLATE) {
		Cpos = (Cpos * (float)(1.0 - transition)) + (base_loc * (float)transition);
	}
	else if (requested_mode == MODE_ZOOM) {
		er = base_range * transition;

		if (er < range_min) {
			er = range_min;
			range = range_min;
			transition = 0;
			requested_mode = 0;
		}
	}
	// transitions:
	else if (mode < MODE_ORBIT || (requested_mode > 0 && requested_mode < MODE_ORBIT)) {
		double az0 = ship ? ship->GetCompassHeading() : 0.0;
		if (FMath::Abs(az - az0) > PI) az0 -= 2.0 * PI;

		double r0 = 0.0;
		double z0 = 0.0;

		if (ship &&
			(mode == MODE_CHASE || requested_mode == MODE_CHASE ||
				mode == MODE_TARGET || requested_mode == MODE_TARGET)) {
			r0 = (double)ship->GetChaseLocation().Length();
			z0 = 20.0 * DEGREES;
		}

		// pull out:
		if (mode < MODE_ORBIT) {
			er *= (1.0 - transition);
			az *= (1.0 - transition);
			el *= (1.0 - transition);

			er += r0 * transition;
			az += az0 * transition;
			el += z0 * transition;
		}
		// push in:
		else {
			er *= transition;
			az *= transition;
			el *= transition;

			er += r0 * (1.0 - transition);
			az += az0 * (1.0 - transition);
			el += z0 * (1.0 - transition);
		}
	}
	else {
		// save base location for next time we re-focus
		base_loc = Cpos;
	}

	// UE: use trig with FVector output
	const double dx = er * FMath::Sin(az) * FMath::Cos(el);
	const double dy = er * FMath::Cos(az) * FMath::Cos(el);
	const double dz = er * FMath::Sin(el);

	// NOTE: Original mapping was Point(dx, dz, dy) (swapped Y/Z for engine coords)
	FVector Cloc = Cpos + FVector((float)dx, (float)dz, (float)dy);

	// Terrain AGL clamp (keep original axis usage: Height(x, z) and compare against .Y)
	Terrain* terrain = (ship && ship->GetRegion()) ? ship->GetRegion()->GetTerrain() : nullptr;
	if (terrain) {
		const double ground = terrain->Height((double)Cloc.X, (double)Cloc.Z);
		const double cam_agl = (double)Cloc.Y - ground;

		if (cam_agl < 100.0)
			Cloc.Y = (float)(ground + 100.0);
	}

	if (!external_ship && ship && ship->GetRep() && er < 0.5 * ship->GetRadius())
		ship->GetRep()->Hide();

	// camera API assumed Starshatter-style; feed UE-space values
	camera.MoveTo((double)Cloc.X, (double)Cloc.Y, (double)Cloc.Z);
	camera.LookAt(Cpos);
}

// +--------------------------------------------------------------------+

void
CameraManager::Docking(double seconds)
{
	FlightDeck* dock = ship ? ship->GetDock() : nullptr;

	if (!dock) {
		Cockpit(seconds);
		return;
	}

	if (auto* Host=dock->GetCarrier())
        if (const auto* Base=Cast<AJanekStationShipActor>(Host->GetNativePresentation()))
        {
            FVector Eye,Focus;
            if (Base->DepartureCamera(*ship,Eye,Focus))
            {
                camera.LookAt(Focus,Eye,Host->GetCam().vup());
                return;
            }
        }
    // If you still have legacy sim/scene/color plumbing, keep it.
	// Otherwise, replace with your UE scene/PPV/lighting pipeline later.
	if (ship && !ship->IsAirborne() && sim && sim->GetScene()) {
		sim->GetScene()->SetAmbient(FColor(120, 130, 140));
	}

	const EOPSMode flight_phase = ship ? ship->GetFlightPhase() : EOPSMode::NONE;

	// --- Bridge focus point (look-at) ---
	// Convert Point math to FVector math locally for UE compatibility.
	const FVector Bridge = ship ? ship->GetBridgeLocation() : FVector::ZeroVector;

	// NOTE: Cam().vrt/vpn/vup are assumed to return axis vectors (legacy camera basis).
	// If they return Point/Vec3, ensure implicit conversion or update those accessors to FVector.
	const FVector ShipLoc = ship ? ship->GetLocation() : FVector::ZeroVector;

	const FVector Vrt = ship ? ship->GetCam().vrt() : FVector::RightVector;
	const FVector Vpn = ship ? ship->GetCam().vpn() : FVector::ForwardVector;
	const FVector Vup = ship ? ship->GetCam().vup() : FVector::UpVector;
	FVector Cloc = ShipLoc
		+ (Vrt * Bridge.X)
		+ (Vpn * Bridge.Y)
		+ (Vup * Bridge.Z);

	// --- Camera position (from flight deck) ---
	FVector Cpos = dock->CamLoc();

    // One presentation converter for both camera and fighter. The camera
    // stays at the .def-authored deck camera point, transformed by exactly
    // the same hull frame used by the fighter. Never invent bay offsets.
    if (flight_phase < EOPSMode::LOCKED && dock->IsLaunchDeck())
    {
        const Ship* Carrier = dock->GetCarrier();
        if (Carrier)
        {
            if (UWorld* World = GWorld)
            {
                for (TActorIterator<ACarrierActor> It(World); It; ++It)
                {
                    ACarrierActor* Actor = *It;
                    if (IsValid(Actor) && Actor->GetCarrierSimulation() == Carrier)
                    {
                        Cpos = Actor->ConvertDeckWorldToLegacyCamera(dock->CamLoc());
                        Cloc = Actor->ConvertDeckFighterToLegacyCamera(ship);
                        const FVector FocusOffset = (Vrt * Bridge.X) + (Vpn * Bridge.Y) + (Vup * Bridge.Z);
                        Cloc += FocusOffset;
                        break;
                    }
                }
            }
        }
    }

	// preflight:
	if (flight_phase < EOPSMode::LOCKED) {
		base_loc = Cpos;
	}
	else if (flight_phase == EOPSMode::LOCKED) {
		if (hud)
			hud->SetHUDMode(EHUDMode::Tactical);

		// NOTE: preserve original lerp direction:
		// cpos = base*transition + cloc*(1-transition)
		Cpos = (base_loc * (float)transition) + (Cloc * (float)(1.0 - transition));
	}
	// recovery:
	else if (flight_phase > EOPSMode::APPROACH) {
		if (hud)
			hud->SetTacticalMode(1);
	}

	// If your camera API has FVector overloads, use them:
	camera.MoveTo(Cpos);
	camera.LookAt(Cloc);
}
// +--------------------------------------------------------------------+

void
CameraManager::Drop(double seconds)
{
	// orbital transitions use "drop cam" at transition_loc
	camera.MoveTo(ship->GetTransitionLocation());
	camera.LookAt(ship->GetLocation());
}

// ---------------------------------------------------------------------
// Static range limit accessors (legacy parity)
// ---------------------------------------------------------------------

double CameraManager::GetRangeLimit()
{
	return range_max_limit;
}

void CameraManager::SetRangeLimit(double r)
{
	if (r >= 1e3)
		range_max_limit = r;
}

void CameraManager::SetRangeLimits(double min, double max)
{
	if (instance) {
		instance->range_min = min;
		instance->range_max = max;
	}
}

// ---------------------------------------------------------------------
// View centered check (legacy parity)
// ---------------------------------------------------------------------

bool CameraManager::IsViewCentered()
{
	if (instance) {
		const double fvaz = FMath::Abs(instance->virt_az);
		const double fvel = FMath::Abs(instance->virt_el);
		return fvaz < 15 * DEGREES && fvel < 15 * DEGREES;
	}

	return true;
}

// ---------------------------------------------------------------------
// Virtual head / padlock controls (legacy parity)
// ---------------------------------------------------------------------

void CameraManager::VirtualHead(double az, double el)
{
	if (mode == MODE_VIRTUAL || mode == MODE_TARGET || mode == MODE_COCKPIT) {
		const double alimit = 3 * PI / 4;
		const double e_lo = PI / 8;
		const double e_hi = PI / 3;
		const double escale = e_hi;

		virt_az = az * alimit;
		virt_el = el * escale;

		if (virt_az > alimit) virt_az = alimit;
		if (virt_az < -alimit) virt_az = -alimit;

		if (virt_el > e_hi)   virt_el = e_hi;
		if (virt_el < -e_lo)   virt_el = -e_lo;
	}
}

void CameraManager::VirtualHeadOffset(double x, double y, double z)
{
	if (mode == MODE_VIRTUAL || mode == MODE_TARGET || mode == MODE_COCKPIT) {
		virt_x = x;
		virt_y = y;
		virt_z = z;
	}
}

void CameraManager::VirtualAzimuth(double delta)
{
	if (mode == MODE_VIRTUAL || mode == MODE_TARGET || mode == MODE_COCKPIT) {
		virt_az += delta;

		const double alimit = 3 * PI / 4;
		if (virt_az > alimit) virt_az = alimit;
		if (virt_az < -alimit) virt_az = -alimit;
	}
}

void CameraManager::VirtualElevation(double delta)
{
	if (mode == MODE_VIRTUAL || mode == MODE_TARGET || mode == MODE_COCKPIT) {
		virt_el += delta;

		const double e_lo = PI / 8;
		const double e_hi = PI / 3;

		if (virt_el > e_hi) virt_el = e_hi;
		if (virt_el < -e_lo) virt_el = -e_lo;
	}
}

// ---------------------------------------------------------------------
// External orbit controls (legacy parity)
// ---------------------------------------------------------------------

void CameraManager::ExternalAzimuth(double delta)
{
	azimuth += delta;

	if (azimuth > PI)  azimuth = -2 * PI + azimuth;
	if (azimuth < -PI)  azimuth = 2 * PI + azimuth;
}

void CameraManager::ExternalElevation(double delta)
{
	elevation += delta;

	const double limit = (0.43 * PI);

	if (elevation > limit) elevation = limit;
	if (elevation < -limit) elevation = -limit;
}

void CameraManager::ExternalRange(double delta)
{
	range *= delta;

	if (ship && ship->IsAirborne())
		range_max = 30e3;
	else
		range_max = range_max_limit;

	if (range < range_min) range = range_min;
	if (range > range_max) range = range_max;
}

void CameraManager::SetOrbitPoint(double a, double e, double r)
{
	azimuth = a;
	elevation = e;
	range = r;

	if (external_body) {
		const double r2 = external_body->Radius() * 2.0;
		const double r6 = external_body->Radius() * 6.0;

		if (range < r2) range = r2;
		if (range > r6) range = r6;
	}
	else {
		if (range < range_min) range = range_min;
		if (range > range_max) range = range_max;
	}
}

void CameraManager::SetOrbitRates(double ar, double er, double rr)
{
	az_rate = ar;
	el_rate = er;
	range_rate = rr;
}

// ---------------------------------------------------------------------
// Group viewing (legacy parity)
// ---------------------------------------------------------------------

void CameraManager::SetViewObjectGroup(ListIter<Ship> group, bool quick)
{
	if (!ship)
		return;

	Starshatter* stars = Starshatter::GetInstance();

	if (!stars->InCutscene()) {
		// only view solid contacts:
		while (++group) {
			Ship* s = group.value();
			if (!s)
				return;

			if (s->GetIFF() != ship->GetIFF()) {
				SimContact* c = ship->FindContact(s);
				if (!c || !c->ActLock())
					return;
			}

			if (s->GetLife() == 0 || s->IsDying() || s->IsDead())
				return;
		}
	}

	group.reset();

	if (external_group.size() > 1 &&
		external_group.size() == group.size()) {

		bool same = true;

		for (int i = 0; same && i < external_group.size(); i++) {
			if (external_group[i] != group.container()[i])
				same = false;
		}

		if (same) {
			SetMode(MODE_ZOOM);
			return;
		}
	}

	ClearGroup();

	if (quick) {
		mode = MODE_ORBIT;
		transition = 0;
	}
	else {
		SetMode(MODE_TRANSLATE);
	}

	external_group.append(group.container());

	ListIter<Ship> iter = external_group;
	while (++iter) {
		Ship* s = iter.value();
		if (!s) continue;

		region = s->GetRegion();
		Observe(s);
	}
}

// ---------------------------------------------------------------------
// Transition (legacy parity)
// ---------------------------------------------------------------------

void CameraManager::Transition(double seconds)
{
	if (transition > 0)
		transition -= seconds * 1.5;

	if (transition <= 0) {
		transition = 0;

		if (requested_mode && requested_mode != mode)
			mode = requested_mode;

		requested_mode = 0;

		if (mode == MODE_TRANSLATE || mode == MODE_ZOOM) {
			if (mode == MODE_ZOOM)
				range = range_min;

			mode = MODE_ORBIT;
		}
	}
}

// ---------------------------------------------------------------------
// SimObserver name (legacy parity)
// ---------------------------------------------------------------------

const char* CameraManager::GetObserverName() const
{
	return "CameraManager";
}
