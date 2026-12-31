/*  Project STARSHATTER WARS
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios

	SUBSYSTEM:    Stars.exe
	FILE:         ShipAI.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Starship Artificial Intelligence class
*/

#include "ShipAI.h"
#include "TransportDefense.h"
#include "ScreenStation.h"
#include "HAL/IConsoleManager.h"
#include "SimRegion.h"
#include "Weapon.h"
#include "WeaponDesign.h"
#include "Geometry.h"

// Unreal (minimal, for FVector and UE_LOG)
#include "Math/Vector.h"
#include "Logging/LogMacros.h"

// Starshatter core / sim:
#include "TacticalAI.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "SimShot.h"
#include "SimElement.h"
#include "NavLight.h"
#include "Instruction.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "SimContact.h"
#include "WeaponGroup.h"
#include "Drive.h"
#include "Shield.h"
#include "Sim.h"
#include "PlayerCharacter.h"
#include "StarSystem.h"
#include "FlightComputer.h"
#include "Farcaster.h"
#include "QuantumDrive.h"
#include "Debris.h"
#include "Asteroid.h"
#include "ShipActor.h"
#include "ShipUtils.h"
#include "GameStructs.h"

#include "Game.h"
#include "Random.h"

// +----------------------------------------------------------------------+

// If your project already defines a central log category, replace this with it.
DEFINE_LOG_CATEGORY_STATIC(LogTempAI, Log, All);

// +--------------------------------------------------------------------+

ShipAI::ShipAI(SimObject* s)
	: 
    SteerAI(s),
    support(0),
    rumor(0),
    threat(0),
    threat_missile(0),
    navpt(0),
    tactical(0),
    farcaster(0),
    engaged_ship_id(0),
    splash_count(0),
    throttle(0),
    old_throttle(0),
    drop_time(0),
    last_avoid_time(0),
    last_call_time(0),
    element_index(1),
    too_close(0),
    bracket(false),
    identify(false),
    hold(false),
    takeoff(false),
    patrol(0),
    ai_level(2)
{
	ship = (Ship*)self;

	Sim* sim = Sim::GetSim();
	Ship* pship = sim ? sim->GetPlayerShip() : nullptr;
	int   player_team = 1;

	if (pship)
		player_team = pship->GetIFF();

	PlayerCharacter* player = PlayerCharacter::GetCurrentPlayer();
	if (player) {
		if (ship && ship->GetIFF() && ship->GetIFF() != player_team) {
			ai_level = player->AILevel();
		}
		else if (player->AILevel() == 0) {
			ai_level = 1;
		}
	}

	// evil alien ships are *always* smart:
	if (ship && ship->GetIFF() > 1 && ship->Design()->auto_roll > 1) {
		ai_level = 2;
	}
}

// +--------------------------------------------------------------------+

ShipAI::~ShipAI()
{
	delete tactical;
}

void
ShipAI::ClearTactical()
{
	delete tactical;
	tactical = 0;
}

// +--------------------------------------------------------------------+

Ship*
ShipAI::GetWard() const
{
	return ship->GetWard();
}

void
ShipAI::SetWard(Ship* s)
{
	if (ship == nullptr)
	{
		return;
	}

	UE_LOG(LogTemp, VeryVerbose,
		TEXT("[ShipAI::SetWard] Ship='%hs' OldWard='%hs' NewWard='%hs' Element=%p ElementIndex=%d"),
		ship ? ship->GetName() : "NULL",
		ship && ship->GetWard() ? ship->GetWard()->GetName() : "NULL",
		s ? s->GetName() : "NULL",
		ship ? ship->GetElement() : nullptr,
		ship ? ship->GetElementIndex() : -1);

	if (s != ship->GetWard()) {
        ScreenInvestigation = FVector::ZeroVector;
        ScreenReviewed = false;
        AssignedSector = -1;
    }
	if (s == ship->GetWard())
	{
		return;
	}

	ship->SetWard(s);

	const FVector form = s ? SSWEscort::Station(ship->GetElementIndex(),
        s->GetNavigationHullRadius() + ship->GetNavigationHullRadius()) : FVector::ZeroVector;
    SetFormationDelta(form);

	UE_LOG(LogTemp, VeryVerbose,
		TEXT("[ShipAI::SetWard] Ship='%hs' Ward='%hs' FormationDelta=%s"),
		ship ? ship->GetName() : "NULL",
		ship && ship->GetWard() ? ship->GetWard()->GetName() : "NULL",
		*formation_delta.ToString());
}

void
ShipAI::SetSupport(Ship* s)
{
	if (support == s)
		return;

	support = s;

	if (support)
		Observe(support);
}

void
ShipAI::SetRumor(Ship* s)
{
	if (!s || rumor == s)
		return;

	rumor = s;

	if (rumor)
		Observe(rumor);
}

void
ShipAI::ClearRumor()
{
	rumor = 0;
}

void
ShipAI::SetThreat(Ship* s)
{
	if (threat == s)
		return;

	threat = s;

	if (threat)
		Observe(threat);
}

void
ShipAI::SetThreatMissile(SimShot* s)
{
	if (threat_missile == s)
		return;

	threat_missile = s;

	if (threat_missile)
		Observe(threat_missile);
}

bool
ShipAI::Update(SimObject* obj)
{
	if (obj == support)
		support = 0;

	if (obj == threat)
		threat = 0;

	if (obj == threat_missile)
		threat_missile = 0;

	if (obj == rumor)
		rumor = 0;

	return SteerAI::Update(obj);
}

const char*
ShipAI::GetObserverName() const
{
	static char name[64];
	sprintf_s(name, "ShipAI(%s)", self->GetName());
	return name;
}

// +--------------------------------------------------------------------+

FVector
ShipAI::GetPatrol() const
{
	return patrol_loc;
}

void
ShipAI::SetPatrol(const FVector& p)
{
	patrol = 1;
	patrol_loc = p;
}

void
ShipAI::ClearPatrol()
{
	patrol = 0;
}

// +--------------------------------------------------------------------+

void
ShipAI::ExecFrame(double secs)
{
	seconds = secs;

	if (drop_time > 0)
	{
		drop_time -= seconds;
	}

	if (!ship)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[ShipAI::ExecFrame] NULL ship"));
		return;
	}

	ship->SetDirectorInfo(" ");

	//-------------------------------------------------------------
	// ALWAYS refresh current navpoint.
	//
	// Previous code only refreshed navpt if navpt already existed:
	//
	// if (navpt)
	// {
	//     navpt = ship->GetNextNavPoint();
	// }
	//
	// That prevented ships from ever acquiring their FIRST navpoint.
	//-------------------------------------------------------------

	navpt =
		ship->GetNextNavPoint();

	UE_LOG(LogTemp, VeryVerbose,
		TEXT("[ShipAI::ExecFrame NAV] Ship='%hs' Navpt=%p NavAction=%d NavStatus=%d NavTarget='%hs' NavRegion='%hs'"),
		ship ? ship->GetName() : "NULL",
		navpt,
		navpt ? (int32)navpt->GetAction() : -1,
		navpt ? (int32)navpt->GetStatus() : -1,
		(navpt && navpt->GetTargetName())
		? navpt->GetTargetName()
		: "NULL",
		(navpt && navpt->GetRegion())
		? navpt->GetRegion()->GetName()
		: "NULL");

	if (ship->GetFlightPhase() == EOPSMode::TAKEOFF ||
		ship->GetFlightPhase() == EOPSMode::LAUNCH)
	{
		takeoff = true;
	}

	if (takeoff)
	{
		FindObjective();

		//---------------------------------------------------------
		// Navigator owns helm/throttle behavior.
		//---------------------------------------------------------

		Navigator();

		if (ship->GetMissionClockMS() > 10000)
		{
			takeoff = false;
		}

		return;
	}

	const int32 ClockMS =
		ship->GetMissionClockMS();

	if (ClockMS < 5000)
	{
		return;
	}

	element_index =
		ship->GetElementIndex();

	NavlightControl();


	CheckTarget();

	if (tactical)
	{
		tactical->ExecFrame(seconds);
	}
	else
	{
		UE_LOG(LogTemp, Error,
			TEXT("[ShipAI::ExecFrame] NULL Tactical Ship='%hs'"),
			ship ? ship->GetName() : "NULL");
	}

	if (target && target != ship->GetTarget())
	{
		ship->LockTarget(target);

		if (target == ship->GetTarget() &&
			target->GetType() == ESimObject::SHIP)
		{
			if (target->GetIdentity() != engaged_ship_id &&
				Game::GetGameTime() - last_call_time > 10000)
			{
				RadioMessage* msg =
					new RadioMessage(
						ship->GetElement(),
						ship,
						RadioMessageAction::CALL_ENGAGING);

				msg->AddTarget(target);

				RadioTraffic::Transmit(msg);

				last_call_time =
					Game::GetGameTime();

				engaged_ship_id =
					target->GetIdentity();
			}
		}
	}
	else if (!target)
	{
		target =
			ship->GetTarget();

		if (engaged_ship_id && !target)
		{
			engaged_ship_id =
				0;
		}
	}

	FindObjective();

	//-------------------------------------------------------------
	// Navigator owns helm/throttle behavior.
	//
	// Completion advances the route without disabling tactical assessment.
	//-------------------------------------------------------------

	Navigator();
}

// +--------------------------------------------------------------------+

FVector
ShipAI::ClosingVelocity()
{
	if (ship && target) {
		if (ship->GetPrimaryDesign()) {
			WeaponDesign* guns = ship->GetPrimaryDesign();
			FVector       delta = (FVector)(target->GetLocation() - ship->GetLocation());

			// fighters need to aim the ship so that the guns will hit the target
			if (guns->firing_cone < 10 * DEGREES && guns->max_range <= delta.Size()) {
				FVector aim_vec = ship->GetHeading();
				aim_vec.Normalize();

				FVector shot_vel = ship->GetVelocity() + aim_vec * (float)guns->speed;
				return shot_vel - target->GetVelocity();
			}

			// ships with turreted weapons just need to worry about actual closing speed
			else {
				return ship->GetVelocity() - target->GetVelocity();
			}
		}
		else {
			return ship->GetVelocity();
		}
	}

	return FVector(1, 0, 0);
}

// +--------------------------------------------------------------------+

void
ShipAI::FindObjective()
{
    if (!ship) return;
	distance = 0;

	const RadioMessageAction order = ship->GetRadioOrders() ? ship->GetRadioOrders()->GetRadioAction() : RadioMessageAction::NONE;

	if (order == RadioMessageAction::QUANTUM_TO ||
			order == RadioMessageAction::FARCAST_TO) {

		FindObjectiveQuantum();
		objective = Transform(obj_w);
		return;
	}

	bool  form  = (order == RadioMessageAction::WEP_HOLD)    ||
	(order == RadioMessageAction::FORM_UP)     ||
	(order == RadioMessageAction::MOVE_PATROL) ||
	(order == RadioMessageAction::RTB)         ||
	(order == RadioMessageAction::DOCK_WITH)   ||
	(order == RadioMessageAction::NONE && !target)                  ||
	(farcaster);

	Ship* ward  = ship->GetWard();

	// if not the element leader, stay in formation:
	if (form && element_index > 1) {
		ship->SetDirectorInfo("Formation");

		if (navpt && navpt->GetAction() == EInstruction::Launch) {
			FindObjectiveNavPoint();
		}
		else {
			navpt = 0;
			FindObjectiveFormation();
		}

		// transform into camera coords:
		objective = Transform(obj_w);
		return;
	}

	// under orders?
	bool directed = false;
	if (tactical)
	directed = (tactical->RulesOfEngagement() == TacticalAI::DIRECTED);

	// threat processing:
	if (threat && !directed) {
		double d_threat = FVector(threat->GetLocation() - ship->GetLocation()).Size();

		// seek support:
		if (support) {
			double d_support = FVector(support->GetLocation() - ship->GetLocation()).Size();
			if (d_support > 35e3) {
				ship->SetDirectorInfo("Regroup");
				FindObjectiveTarget(support);
				objective = Transform(obj_w);
				return;
			}
		}

		// run away:
		else if (threat != target) {
			ship->SetDirectorInfo("Retreat");
			obj_w = ship->GetLocation() + FVector(ship->GetLocation() - threat->GetLocation()) * 100;
			objective = Transform(obj_w);
			return;
		}
	}

	// normal processing:
	if (target) {
		ship->SetDirectorInfo("Seek Target");
		FindObjectiveTarget(target);
		objective = AimTransform(obj_w);
	}

	else if (patrol) {
		ship->SetDirectorInfo("Patrol");
		FindObjectivePatrol();
		objective = Transform(obj_w);
	}

	else if (ward) {
		ship->SetDirectorInfo("Seek Ward");
		FindObjectiveFormation();
		objective = Transform(obj_w);
	}

	else if (navpt && form) {
		ship->SetDirectorInfo("Seek Navpoint");
		FindObjectiveNavPoint();
		objective = Transform(obj_w);
	}

	else if (rumor) {
		ship->SetDirectorInfo("Search");
		FindObjectiveTarget(rumor);
		objective = Transform(obj_w);
	}

	else {
		obj_w     = FVector::ZeroVector;
		objective = FVector::ZeroVector;
	}
}

// +--------------------------------------------------------------------+

void
ShipAI::FindObjectiveTarget(SimObject* tgt)
{
    if (!ship) return;
	if (!tgt) {
		obj_w = FVector::ZeroVector;
		return;
	}

	navpt = 0; // this tells fire control that we are chasing a target,
	// instead of a navpoint!

	FVector  cv   = ClosingVelocity();
	double cvl  = cv.Size();
	double time = 0;

	if (cvl > 50) {
		// distance from self to target:
		distance = FVector(tgt->GetLocation() - self->GetLocation()).Size();

		// time to reach target:
		time = distance / cvl;

		// where the target will be when we reach it:
		if (time < 15) {
			FVector run_vec = tgt->GetVelocity();
			obj_w   = tgt->GetLocation() + (run_vec * time);


			if (time < 10)
			obj_w += (tgt->GetAcceleration() * 0.33 * time * time);
		}
		else {
			obj_w = tgt->GetLocation();
		}
	}

	else {
		obj_w = tgt->GetLocation();
	}

	distance = FVector(obj_w - self->GetLocation()).Size();

	if (cvl > 50) {
		time = distance / cvl;

		// where we will be when the target gets there:
		if (time < 15) {
			FVector self_dest = self->GetLocation() + cv * time;
			FVector err = obj_w - self_dest;

			obj_w += err;
		}
	}

	FVector approach = obj_w - self->GetLocation();
	distance = approach.Size();

	if (bracket && distance > 25e3) {
		FVector offset = FVector::CrossProduct(approach,FVector(0,1,0));
		offset.Normalize();
		offset *= 15e3;

		Ship* s = (Ship*) self;
		if (s->GetElementIndex() & 1)
		obj_w -= offset;
		else
		obj_w += offset;
	}
}

// +--------------------------------------------------------------------+

void
ShipAI::FindObjectivePatrol()
{
	navpt = 0;

	FVector npt = patrol_loc;
	obj_w = npt;

	// distance from self to navpt:
	distance = ((FVector)(obj_w - self->GetLocation())).Size();

	if (distance < 1000) {
		ship->ClearRadioOrders();
		ClearPatrol();
	}
}

// +--------------------------------------------------------------------+


void
ShipAI::FindObjectiveNavPoint()
{
    if (!ship || !navpt) return;
	SimRegion*     self_rgn = ship->GetRegion();
	SimRegion*     nav_rgn  = navpt->GetRegion();
	QuantumDrive*  qdrive   = ship->GetQuantumDrive();

	if (!self_rgn)
	return;

	if (!nav_rgn) {
		nav_rgn = self_rgn;
		navpt->SetRegion(nav_rgn);
	}

	bool use_farcaster      = self_rgn != nav_rgn &&
	(navpt->GetFarcast() ||
	!qdrive ||
	!qdrive->IsPowerOn() ||
	qdrive->GetStatus() < SYSTEM_STATUS::DEGRADED
	);

	if (use_farcaster) {
		FindObjectiveFarcaster(self_rgn, nav_rgn);
	}

	else {
		if (farcaster) {
			if (farcaster->GetShip() && farcaster->GetDest() && farcaster->GetShip()->GetRegion() != self_rgn)
			farcaster = farcaster->GetDest()->GetFarcaster();

			if (farcaster) obj_w = farcaster->EndPoint();
		}

		else {
			// transform from starsystem to world coordinates:
			FVector npt = navpt->GetRegion()->GetLocation() + navpt->GetLocation();

			SimRegion* active_region = ship->GetRegion();

			if (active_region)
			npt -= active_region->GetLocation();

			npt = OtherHand(npt);

			obj_w = npt;
		}

		// distance from self to navpt:
		distance = FVector(obj_w - ship->GetLocation()).Size();

		if (farcaster && distance < 1000)
		farcaster = 0;

		// Recovery orders stay active until FighterAI obtains a landing slot.
		// Completing them as vector waypoints discards the inbound request.
		const bool RecoveryOrder = navpt->GetAction() == EInstruction::RTB ||
		    navpt->GetAction() == EInstruction::Dock;
		if (!RecoveryOrder && (distance < 1000 ||
		    (navpt->GetAction() == EInstruction::Launch && distance > 25000)))
		    ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
	}
}

// +--------------------------------------------------------------------+

void
ShipAI::FindObjectiveQuantum()
{
	Instruction* Orders =
		ship ? ship->GetRadioOrders() : nullptr;

	SimRegion* SelfRgn =
		ship ? ship->GetRegion() : nullptr;

	SimRegion* NavRgn =
		Orders ? Orders->GetRegion() : nullptr;

	QuantumDrive* QDrive =
		ship ? ship->GetQuantumDrive() : nullptr;

	if (!ship || !Orders || !SelfRgn || !NavRgn)
	{
		return;
	}

	const bool bUseFarcaster =
		(SelfRgn != NavRgn) &&
		(Orders->GetFarcast() ||
			!QDrive ||
			!QDrive->IsPowerOn() ||
			QDrive->GetStatus() < SYSTEM_STATUS::DEGRADED);

	if (bUseFarcaster)
	{
		FindObjectiveFarcaster(
			SelfRgn,
			NavRgn);

		return;
	}

	//-------------------------------------------------------------
	// Legacy non-farcaster routing
	//-------------------------------------------------------------

	if (farcaster)
	{
		if (farcaster->GetShip() &&
			farcaster->GetShip()->GetRegion() != SelfRgn)
		{
			if (farcaster->GetDest())
			{
				farcaster =
					farcaster->GetDest()->GetFarcaster();
			}
		}

		if (farcaster)
		{
			obj_w =
				farcaster->EndPoint();
		}
	}

	//-------------------------------------------------------------
	// Standard quantum objective
	//-------------------------------------------------------------

	if (!farcaster)
	{
		FVector Npt =
			Orders->GetRegion()->GetLocation() +
			Orders->GetLocation();

		SimRegion* ActiveRegion =
			ship->GetRegion();

		if (ActiveRegion)
		{
			Npt -=
				ActiveRegion->GetLocation();
		}

		//---------------------------------------------------------
		// Preserve legacy handedness conversion.
		//---------------------------------------------------------

		Npt =
			OtherHand(Npt);

		obj_w =
			Npt;

		if (QDrive &&
			QDrive->ActiveState() ==
			QuantumDrive::ACTIVE_READY)
		{
			QDrive->SetDestination(
				NavRgn,
				Orders->GetLocation());

			QDrive->Engage();

			return;
		}
	}

	distance =
		(obj_w - ship->GetLocation()).Size();

	if (farcaster)
	{
		if (distance < 1000.0)
		{
			farcaster =
				nullptr;

			ship->ClearRadioOrders();
		}
	}
	else if (SelfRgn == NavRgn)
	{
		ship->ClearRadioOrders();
	}

	UE_LOG(LogTemp, Warning,
		TEXT("[ShipAI::FindObjectiveQuantum] Ship='%hs' SelfRgn='%hs' NavRgn='%hs' ObjW=%s ShipLoc=%s Dist=%.2f Farcast=%d"),
		ship ? ship->GetName() : "NULL",
		SelfRgn ? SelfRgn->GetName() : "NULL",
		NavRgn ? NavRgn->GetName() : "NULL",
		*obj_w.ToString(),
		*ship->GetLocation().ToString(),
		distance,
		farcaster ? 1 : 0);
}

void
ShipAI::FindObjectiveFarcaster(
	SimRegion* src_rgn,
	SimRegion* dst_rgn)
{
	if (!ship ||
		!src_rgn ||
		!dst_rgn)
	{
		obj_w =
			FVector::ZeroVector;

		objective =
			FVector::ZeroVector;

		distance =
			0.0;

		return;
	}

	//-------------------------------------------------------------
	// Acquire farcaster in source region whose destination is dst_rgn
	//-------------------------------------------------------------

	if (!farcaster)
	{
		ListIter<Ship> s =
			src_rgn->GetShips();

		while (++s && !farcaster)
		{
			Ship* Candidate =
				s.value();

			if (!Candidate)
			{
				continue;
			}

			if (Candidate->GetFarcaster())
			{
				const Ship* Dest =
					Candidate->GetFarcaster()->GetDest();

				if (Dest &&
					Dest->GetRegion() == dst_rgn)
				{
					farcaster =
						Candidate->GetFarcaster();
				}
			}
		}
	}

	//-------------------------------------------------------------
	// Legacy approach/start point routing
	//-------------------------------------------------------------

	if (farcaster)
	{
		const FVector ApproachPoint =
			farcaster->ApproachPoint(0);

		const FVector StartPoint =
			farcaster->StartPoint();

		const double DistanceToStart =
			(ship->GetLocation() - StartPoint).Size();

		if (DistanceToStart > 50e3)
		{
			obj_w =
				ApproachPoint;

			distance =
				DistanceToStart;
		}
		else
		{
			const double DistanceToApproach =
				(ship->GetLocation() - ApproachPoint).Size();

			const double StartToApproach =
				(StartPoint - ApproachPoint).Size();

			if (DistanceToStart + DistanceToApproach <
				1.2 * StartToApproach)
			{
				obj_w =
					StartPoint;

				distance =
					DistanceToStart;
			}
			else
			{
				obj_w =
					ApproachPoint;

				distance =
					DistanceToApproach;
			}
		}

		//---------------------------------------------------------
		// Steering consumes camera-relative simulation coordinates.
		objective = Transform(obj_w);
	}

	UE_LOG(LogTemp, Warning,
		TEXT("[ShipAI::FindObjectiveFarcaster] Ship='%hs' SrcRgn='%hs' DstRgn='%hs' Farcaster=%p ObjW=%s Objective=%s ShipLoc=%s Distance=%.2f"),
		ship ? ship->GetName() : "NULL",
		src_rgn ? src_rgn->GetName() : "NULL",
		dst_rgn ? dst_rgn->GetName() : "NULL",
		farcaster,
		*obj_w.ToString(),
		*objective.ToString(),
		*ship->GetLocation().ToString(),
		distance);
}
// +--------------------------------------------------------------------+

void
ShipAI::SetFormationDelta(const FVector& point)
{
	formation_delta = point;
}

void
ShipAI::ReviewScreen(Ship* Lead)
{
    ScreenReviewed = true;
    LastScreenReview = Game::GetGameTime();
    AssignedSector = -1;
    if (!Lead || !Lead->GetRegion() || !Lead->CanShareTracks() || !ship->CanShareTracks()) return;
    TArray<Ship*,TInlineAllocator<16>> Earlier;
    for (ListIter<Ship> It=Lead->GetRegion()->GetShips(); ++It;) {
        Ship* Other=It.value();
        if (Other && Other!=ship && Other->GetWard()==Lead && Other->IsStarship() &&
            Other->GetIFF()==ship->GetIFF() && Other->GetIdentity()<ship->GetIdentity() &&
            !Other->IsDead() && !Other->IsDying() && !Other->IsPlayer() && !Other->HasNetworkPilot())
            Earlier.Add(Other);
    }
    uint16 Covered=0;
    bool HasScreen=false;
    for (ListIter<WeaponGroup> Groups=Lead->GetWeapons(); ++Groups;) {
        for (ListIter<Weapon> Guns=Groups->GetWeapons(); ++Guns;) {
            const auto* Spec=Guns->Design();
            if (!Spec || !Spec->turret.length() || Guns->GetFiringOrders()!=WeaponsOrders::POINT_DEFENSE ||
                !Guns->CanTarget(uint32(CLASSIFICATION::DRONE))) continue;
            HasScreen=true;
            if (!Guns->Enabled() || !Guns->IsPowerOn() || !Guns->Ammo() || Guns->GetOperatingAvailability()<=0.) continue;
            Camera Frame;
            Frame.Yaw(Guns->GetAzimuth());
            Frame.Pitch(Guns->GetElevation());
            for (int I=0; I<16; ++I) {
                if (Covered & (1u<<I)) continue;
                const auto V=SSWEscort::Sector(I);
                const FVector Local(FVector::DotProduct(V,Frame.vrt()),FVector::DotProduct(V,Frame.vup()),FVector::DotProduct(V,Frame.vpn()));
                if (SSWEscort::SectorInArc(Local,0.,Guns->GetAzimuthMin(),Guns->GetAzimuthMax(),
                    Guns->GetElevationMin(),Guns->GetElevationMax()) && Guns->GetMountRelativeLocation().Y*V.Y>=0.)
                    Covered |= uint16(1u<<I);
            }
        }
    }
    if (HasScreen || Lead->GetClassification()==CLASSIFICATION::CARRIER) {
        Earlier.Sort([](const Ship& A,const Ship& B){return A.GetIdentity()<B.GetIdentity();});
        uint16 Taken=0;
        for (Ship* Other:Earlier) SSWEscort::ReserveStation(*Other,Covered,Taken);
        AssignedSector=SSWEscort::ReserveStation(*ship,Covered,Taken);
    }
}

static TAutoConsoleVariable<int32> CVarAdaptiveScreen(TEXT("ssw.AI.AdaptiveScreen"),1,
    TEXT("Assign AI escorts to uncovered carrier sectors. Set to 0 for fixed stations."));

void
ShipAI::FindObjectiveFormation()
{
    // Port of legacy ShipAI::FindObjectiveFormation; retain null guards.
    const double prediction = 5.0;
    if (!ship) { obj_w = FVector::ZeroVector; distance = 0.0; return; }
    SimElement* elem = ship->GetElement();
    Ship* lead = elem ? elem->GetShip(1) : nullptr;
    Ship* ward = ship->GetWard();
    const auto* Radio = ship->GetRadioOrders();
    const bool Screen = ward && ward != ship && ward->GetRegion() == ship->GetRegion() &&
        (!Radio || Radio->GetFormation() < INSTRUCTION_FORMATION::DIAMOND);
    if (Screen)
        lead = ward;
    else if (!lead || lead == ship)
    {
        lead = ward;
        if (!lead || lead == ship) { obj_w = ship->GetLocation(); distance = 0.0; return; }
        distance = (lead->GetLocation() - self->GetLocation()).Size();
        if (distance < 30e3 && lead->GetVelocity().Size() < 50.0)
        {
            obj_w = self->GetLocation() + lead->GetHeading() * 1e6;
            distance = -1.0;
            return;
        }
    }
    obj_w = lead->GetLocation() + lead->GetVelocity() * prediction;
    Matrix m;
    m.Rotate(0, 0, lead->GetCompassHeading() - PI);
    // Legacy Point * Matrix is a row-vector product. Matrix * FVector
    // in the port has different semantics, so spell out the original product.
    const auto* Orders = ship->GetRadioOrders();
    const bool bGroupFlight = Orders && Orders->GetFormation() >= INSTRUCTION_FORMATION::DIAMOND &&
        ship->GetFlightPhase() == EOPSMode::ACTIVE && lead->GetFlightPhase() == EOPSMode::ACTIVE;
    if (Screen && !ship->IsAirborne()) obj_w += ScreenInvestigation;
    FVector f = Screen ? SSWEscort::Station(ship->GetElementIndex(),
        lead->GetNavigationHullRadius() + ship->GetNavigationHullRadius()) : formation_delta * (bGroupFlight ? Orders->GetIntervalScale() : 1.);
    if (Screen && ship->IsStarship() && lead->IsStarship() && !ship->IsAirborne() &&
        !ship->IsPlayer() && !ship->HasNetworkPilot() && ship->GetIFF()==lead->GetIFF() &&
        ScreenInvestigation.IsNearlyZero() && CVarAdaptiveScreen.GetValueOnAnyThread()!=0) {
        if (!ScreenReviewed || uint32(Game::GetGameTime()-LastScreenReview)>=5000u)
            ReviewScreen(lead);
        if (AssignedSector>=0) {
            const auto D=SSWEscort::StationOffset(*ship,*lead,AssignedSector,f.Size());
            const auto& Basis=lead->GetCam();
            obj_w += (Basis.vrt()*D.X + Basis.vup()*D.Y + Basis.vpn()*D.Z);
            f=FVector::ZeroVector;
        }
    }
    obj_w += FVector(m(0,0)*f.X + m(1,0)*f.Y + m(2,0)*f.Z,
                     m(0,1)*f.X + m(1,1)*f.Y + m(2,1)*f.Z,
                     m(0,2)*f.X + m(1,2)*f.Y + m(2,2)*f.Z);
    if (ship->IsAirborne() &&
        (ship->GetAltitudeAGL() < 3000 || lead->GetAltitudeAGL() < 3000))
        obj_w.Y += 500;
    const FVector dst_w = self->GetLocation() + self->GetVelocity() * prediction;
    FVector dlt_w = obj_w - dst_w;
    distance = dlt_w.Size();
    dlt_w += ship->GetLocation();
    slot_dist = Transform(dlt_w).Z;

    SimDirector* lead_dir = lead->GetDirector();
    if (lead_dir && (lead_dir->GetType() == ESteerAIType::FIGHTER ||
                     lead_dir->GetType() == ESteerAIType::STARSHIP))
    {
        ShipAI* lead_ai = static_cast<ShipAI*>(lead_dir);
        farcaster = lead_ai->GetFarcaster();
    }
    else
    {
        Instruction* next = elem ? elem->GetNextNavPoint() : nullptr;
        if (!next) { farcaster = nullptr; return; }
        SimRegion* self_rgn = ship->GetRegion();
        SimRegion* nav_rgn = next->GetRegion();
        QuantumDrive* qdrive = ship->GetQuantumDrive();
        if (!self_rgn) return;
        if (!nav_rgn) { nav_rgn = self_rgn; next->SetRegion(nav_rgn); }
        const bool use_farcaster = self_rgn != nav_rgn &&
            (next->GetFarcast() || !qdrive || !qdrive->IsPowerOn() ||
             qdrive->GetStatus() < SYSTEM_STATUS::DEGRADED);
        if (use_farcaster)
        {
            ListIter<Ship> ships = self_rgn->GetShips();
            while (++ships && !farcaster)
            {
                if (ships->GetFarcaster())
                {
                    const Ship* dest = ships->GetFarcaster()->GetDest();
                    if (dest && dest->GetRegion() == nav_rgn) farcaster = ships->GetFarcaster();
                }
            }
        }
        else if (farcaster)
        {
            if (farcaster->GetShip()->GetRegion() != self_rgn)
            {
                const Ship* dest = farcaster->GetDest();
                farcaster = dest ? dest->GetFarcaster() : nullptr;
                if (!farcaster) return;
            }
            obj_w = farcaster->EndPoint();
            distance = (obj_w - ship->GetLocation()).Size();
            if (distance < 1000) farcaster = nullptr;
        }
    }
}

// +--------------------------------------------------------------------+

void ShipAI::Splash(const Ship* targ)
{
	if (splash_count > 6)
		splash_count = 4;

	RadioTraffic::SendQuickMessage(
		ship,
		static_cast<RadioMessageAction>(
			static_cast<int32>(RadioMessageAction::SPLASH_1) + splash_count
			)
	);

	splash_count++;
}

// +--------------------------------------------------------------------+

void
ShipAI::SetTarget(SimObject* targ, SimSystem* sub)
{
	if (targ != target) {
		bracket = false;
	}

	SteerAI::SetTarget(targ, sub);
}

void
ShipAI::DropTarget(double dtime)
{
	SetTarget(0);
	drop_time = dtime;    // seconds until we can re-acquire

	ship->DropTarget();
}

void
ShipAI::SetBracket(bool b)
{
	bracket = b;
	identify = false;
}

void
ShipAI::SetIdentify(bool i)
{
	identify = i;
	bracket = false;
}

// +--------------------------------------------------------------------+

void
ShipAI::Navigator()
{
    if (!ship) return;
	accumulator.Clear();
	magnitude = 0;

	hold = false;
	if ((ship->GetElement() && ship->GetElement()->GetHoldTime() > 0) ||
			(navpt && navpt->GetStatus() == INSTRUCTION_STATUS::COMPLETE && navpt->GetHoldTime() > 0))
	hold = true;

	ship->SetFLCSMode(EFLCSMode::HELM);

	if (target)
	ship->SetDirectorInfo("seek-target");
	else if (rumor)
	ship->SetDirectorInfo("seek-rumor");
	else
	ship->SetDirectorInfo("none");

	Accumulate(AvoidCollision());
	Accumulate(AvoidTerrain());

	if (!hold)
	Accumulate(SeekTarget());

	HelmControl();
	ThrottleControl();
	FireControl();
	AdjustDefenses();
}
// +--------------------------------------------------------------------+

void ShipAI::HelmControl()
{
	if (!ship)
	{
		return;
	}

	double trans_x = 0.0;
	double trans_y = 0.0;
	double trans_z = 0.0;

	//-------------------------------------------------------------
	// Legacy behavior:
	// accumulator.yaw is an ABSOLUTE desired helm heading.
	//
	// Do NOT call ApplyHelmYaw(accumulator.yaw) here.
	// ApplyHelmYaw expects relative yaw input, not absolute heading.
	//-------------------------------------------------------------
	ship->SetHelmHeading(accumulator.yaw);

	if (FMath::Abs(accumulator.pitch) < 5.0 * DEGREES ||
		FMath::Abs(accumulator.pitch) > 45.0 * DEGREES)
	{
		trans_z = objective.Y;
		ship->SetHelmPitch(0.0);
	}
	else
	{
		ship->SetHelmPitch(accumulator.pitch);
	}

	UE_LOG(LogTemp, Warning,
		TEXT("[ShipAI::HelmControl] Ship='%hs' ")
		TEXT("HelmHeading=%.6f Compass=%.6f AccumYaw=%.6f AccumPitch=%.6f ")
		TEXT("ShipLoc=%s Objective=%s Delta=%s Trans=(%.3f %.3f %.3f)"),
		ship->GetName(),
		ship->GetHelmHeading(),
		ship->GetCompassHeading(),
		accumulator.yaw,
		accumulator.pitch,
		*ship->GetLocation().ToString(),
		*objective.ToString(),
		*(objective - ship->GetLocation()).ToString(),
		trans_x,
		trans_y,
		trans_z);

	ship->SetTransX(trans_x);
	ship->SetTransY(trans_y);
	ship->SetTransZ(trans_z);

    ship->ExecFLCSFrame();
}

void
ShipAI::ThrottleControl()
{
    if (!ship) return;
	if (navpt && !threat && !target) {     // lead only, get speed from navpt
		double speed = navpt->GetSpeed();

		if (speed > 0 && ship->GetVelocityLimit()>0)
		throttle = speed / ship->GetVelocityLimit() * 100;
		else
		throttle = 50;
	}

	else if (patrol && !threat && !target) { // lead only, get speed from navpt
		double speed = 200;

		if (distance > 5000)
		speed = 500;

		if (ship->GetVelocity().Size() > speed)
		throttle = 0;
		else
		throttle = 50;
	}

	else {
		if (threat || target || element_index < 2) { // element lead
			throttle = 100;

			if (!threat && !target)
			throttle = 50;

			if (accumulator.brake > 0) {
				throttle *= (1 - accumulator.brake);
			}
		}

		else {                                       // wingman
			Ship* lead = ship->GetElement() ? ship->GetElement()->GetShip(1) : nullptr;
            if (!lead) return;
			double lv = lead->GetVelocity().Size();
			double sv = ship->GetVelocity().Size();
			double dv = lv-sv;
			double dt = 0;

			if (dv > 0)       dt = dv * 1e-2 * seconds;
			else if (dv < 0)  dt = dv * 1e-2 * seconds;

			throttle = old_throttle + dt;
		}
	}

	old_throttle = throttle;
	ship->SetThrottle(static_cast<int>(throttle));
}

// +--------------------------------------------------------------------+

void
ShipAI::NavlightControl()
{
	Ship* leader = ship->GetLeader();

	if (leader && leader != ship) {
		bool navlight_enabled = false;

		if (leader->GetNavLights().size() > 0)
			navlight_enabled = leader->GetNavLights().at(0)->IsEnabled();

		for (int i = 0; i < ship->GetNavLights().size(); i++) {
			if (navlight_enabled)
				ship->GetNavLights().at(i)->Enable();
			else
				ship->GetNavLights().at(i)->Disable();
		}
	}
}

// +--------------------------------------------------------------------+

Steer
ShipAI::AvoidTerrain()
{
	Steer avoid;
	return avoid;
}

// +--------------------------------------------------------------------+

Steer
ShipAI::AvoidCollision()
{
    return AvoidCollision(false);
}

Steer
ShipAI::AvoidCollision(bool bTightAsteroidClearance)
{
	Steer avoid;

	if (!ship || !ship->GetRegion() || !ship->GetRegion()->IsActive())
	{
		return avoid;
	}

	if (other && (other->GetLife() == 0 || other->GetIntegrity() < 1))
	{
		other = nullptr;
		last_avoid_time = 0;
	}

	if (!other && Game::GetGameTime() - last_avoid_time < 500)
	{
		return avoid;
	}

	brake = 0.0;

	double avoid_dist = 5.0 * ship->GetRadius();

	if (avoid_dist < 1e3)
	{
		avoid_dist = 1e3;
	}
	else if (avoid_dist > 12e3)
	{
		avoid_dist = 12e3;
	}

	double avoid_time = 15.0;

	if (ship->Design()->avoid_time > 0)
	{
		avoid_time = ship->Design()->avoid_time;
	}
	else if (ship->IsStarship())
	{
		avoid_time *= 1.5;
	}

	FVector bearing = ship->GetVelocity();

	if (!bearing.IsNearlyZero())
	{
		bearing.Normalize();
	}
	else
	{
		bearing = ship->GetHeading();
		bearing.Normalize();
	}

    const auto TestAsteroid = [&](Asteroid* Rock)
    {
        // Legacy asteroid padding is wide enough to cover most of a dense field.
        const double Padding = FMath::Clamp(ship->GetRadius(), 40.0, 200.0);
        const FVector Offset = Rock->GetLocation() - ship->GetLocation();
        const FVector RelativeVelocity = ship->GetVelocity() - Rock->GetVelocity();
        const double Time = FVector::DotProduct(Offset, RelativeVelocity) /
            FMath::Max(RelativeVelocity.SizeSquared(), 1.0);
        const double Clearance = ship->GetRadius() + Rock->GetRadius() + Padding;
        if (Time <= 0.0 || Time > 8.0 ||
            (Offset - RelativeVelocity * Time).SizeSquared() >= FMath::Square(Clearance))
        {
            if (other == Rock) other = nullptr;
            return false;
        }

        const FVector Local = AimTransform(Rock->GetLocation() + Rock->GetVelocity() * Time);
        if (other != Rock) { other = Rock; Observe(other); }
        avoid = Avoid(Local, static_cast<float>(Clearance));
        avoid.brake = 0.5;
        return true;
    };

	bool found = false;

	ListIter<SimContact> contact = ship->GetContactList();

    if (bTightAsteroidClearance && other && other->AsAsteroid())
    {
        found = TestAsteroid(other->AsAsteroid());
    }
	else if (other)
	{
		found =
			AvoidTestSingleObject(
				other,
				bearing,
				avoid_dist,
				avoid_time,
				avoid);
	}

	if (!found)
	{
		while (++contact && !found)
		{
			Ship* c_ship = contact->GetShip();

			if (c_ship && c_ship != ship && c_ship->IsStarship())
			{
				found =
					AvoidTestSingleObject(
						c_ship,
						bearing,
						avoid_dist,
						avoid_time,
						avoid);
			}
		}

		if (!found)
		{
			ListIter<Debris> iter =
				ship->GetRegion()->GetRocks();

			while (++iter && !found)
			{
				Debris* debris = iter.value();

				if (debris->GetMass() > ship->GetMass())
				{
					found =
						AvoidTestSingleObject(
							debris,
							bearing,
							avoid_dist,
							avoid_time,
							avoid);
				}
			}
		}

		if (!found)
		{
			avoid_dist *= 8.0;

			ListIter<Asteroid> iter =
				ship->GetRegion()->GetRoids();

			while (++iter && !found)
			{
				Asteroid* roid = iter.value();

				found = bTightAsteroidClearance ? TestAsteroid(roid) :
					AvoidTestSingleObject(
						roid,
						bearing,
						avoid_dist,
						avoid_time,
						avoid);
			}

			if (!found)
			{
				avoid_dist /= 8.0;
			}
		}

		if (other)
		{
			avoid =
				Avoid(
					Transform(obstacle),
					(float)(
						ship->GetRadius() +
						other->GetRadius() +
						avoid_dist * 0.9));

			avoid.brake = brake;

			ship->SetDirectorInfo(
				"AI Avoid Collision");
		}
	}

	last_avoid_time = Game::GetGameTime();

	return avoid;
}

bool
ShipAI::AvoidTestSingleObject(
	SimObject* obj,
	const FVector& bearing,
	double avoid_dist,
	double& avoid_time,
	Steer& avoid)
{
	if (!ship || !obj)
	{
		return false;
	}

	if (too_close == obj->GetIdentity())
	{
		const double dist =
			(ship->GetLocation() - obj->GetLocation()).Size();

		const double closure =
			FVector::DotProduct(
				ship->GetVelocity() - obj->GetVelocity(),
				bearing);

		if (closure > 1 && dist < avoid_dist)
		{
			avoid = AvoidCloseObject(obj);
			return true;
		}
		else
		{
			too_close = 0;
		}
	}

	const double time =
		ClosestApproachTime(
			ship->GetLocation(),
			ship->GetVelocity(),
			obj->GetLocation(),
			obj->GetVelocity());

	if (time <= 0)
	{
		if (other == obj)
		{
			other = nullptr;
		}

		return false;
	}

	const FVector CurrentRelation =
		ship->GetLocation() - obj->GetLocation();

	const double current_distance =
		CurrentRelation.Size() -
		ship->GetRadius() -
		obj->GetRadius();

	if (current_distance > 25e3)
	{
		if (other == obj)
		{
			other = nullptr;
		}

		return false;
	}

	if (obj->GetType() == ESimObject::SHIP)
	{
		Ship* c_ship = static_cast<Ship*>(obj);

		if (c_ship && c_ship->GetFarcaster())
		{
			FVector dir = ship->GetVelocity();

			if (!dir.IsNearlyZero())
			{
				dir.Normalize();

				double angle_off =
					FMath::Abs(
						FMath::Acos(
							(double)FVector::DotProduct(
								dir,
								obj->GetCam().vpn())));

				if (angle_off > 90 * DEGREES)
				{
					angle_off =
						180 * DEGREES - angle_off;
				}

				if (angle_off < 35 * DEGREES)
				{
					const FVector d =
						ship->GetLocation() +
						dir * static_cast<float>(
							current_distance +
							ship->GetRadius() +
							obj->GetRadius());

					const double err =
						(obj->GetLocation() - d).Size();

					if (err < 0.667 * obj->GetRadius())
					{
						return false;
					}
				}
			}
		}
	}

	const double closing_velocity =
		FVector::DotProduct(
			ship->GetVelocity() - obj->GetVelocity(),
			bearing);

	if (current_distance < (avoid_dist * 0.35))
	{
		if (closing_velocity > 1 ||
			current_distance < ship->GetRadius())
		{
			avoid = AvoidCloseObject(obj);
			return true;
		}
	}

	const double separation =
		avoid_dist + obj->GetRadius();

	if (closing_velocity <= 0)
	{
		if (other == obj)
		{
			other = nullptr;
		}

		return false;
	}

	if ((current_distance - separation) / closing_velocity > avoid_time)
	{
		if (other == obj)
		{
			other = nullptr;
		}

		return false;
	}

	const FVector selfpt =
		ship->GetLocation() +
		ship->GetVelocity() * static_cast<float>(time);

	const FVector testpt =
		obj->GetLocation() +
		obj->GetVelocity() * static_cast<float>(time);

	const double dist =
		(testpt - selfpt).Size() -
		ship->GetRadius() -
		obj->GetRadius();

	if (dist < avoid_dist)
	{
		if (dist < avoid_dist * 0.25 &&
			time < avoid_time * 0.5)
		{
			avoid = AvoidCloseObject(obj);
			return true;
		}

		obstacle = testpt;

		FVector LocalObstacle =
			Transform(obstacle);

		/*
		 * Legacy avoidance assumes:
		 *
		 * Local Z = forward
		 */

		if (LocalObstacle.Z > 0)
		{
			other = obj;

			avoid_time =
				time;

			avoid =
				Avoid(
					LocalObstacle,
					static_cast<float>(
						avoid_dist +
						obj->GetRadius()));

			avoid.brake =
				0.5;

			brake =
				0.5;

			Observe(other);

			if (ship)
			{
				ship->SetDirectorInfo(
					"Avoid collision");
			}

			UE_LOG(LogTemp, VeryVerbose,
				TEXT("[ShipAI::AvoidTestSingleObject] Ship='%hs' Obstacle='%hs' Time=%.3f Dist=%.3f Local=%s Brake=%.2f"),
				ship ? ship->GetName() : "NULL",
				obj ? obj->GetName() : "NULL",
				time,
				dist,
				*LocalObstacle.ToString(),
				avoid.brake);

			return true;
		}
	}
	else if (other == obj &&
		dist > avoid_dist * 1.25)
	{
		other = nullptr;
	}

	return false;
}

// +--------------------------------------------------------------------+

Steer
ShipAI::AvoidCloseObject(SimObject* obj)
{
	if (!ship || !obj)
	{
		return Steer();
	}

	too_close = obj->GetIdentity();
	obstacle = obj->GetLocation();
	other = obj;

	Observe(other);

	const FVector LocalObstacle =
		Transform(obstacle);

	Steer avoid =
		Flee(LocalObstacle);

	avoid.brake = 0.3;

	ship->SetDirectorInfo("Avoid collision");

	return avoid;
}

// +--------------------------------------------------------------------+

Steer
ShipAI::SeekTarget()
{
	Steer NoSteer;

	if (!ship)
		return NoSteer;

	Ship* ward = ship->GetWard();

	if (!target && !ward && !navpt && !patrol)
	{
		if (element_index > 1)
			return Seek(objective);

		if (farcaster)
			return Seek(objective);

		if (rumor)
			return Seek(objective);

		return NoSteer;
	}

	if (patrol)
	{
		Steer Result = Seek(objective);

		if (distance < 2000.0)
			Result.brake = 1.0f;

		return Result;
	}

	if (target && too_close == target->GetIdentity())
	{
		drop_time = 4.0f;
		return Avoid(objective, 0.0f);
	}
	else if (drop_time > 0.0f)
	{
		return NoSteer;
	}

	return Seek(objective);
}

// +--------------------------------------------------------------------+

Steer
ShipAI::EvadeThreat()
{
	return Steer();
}

// +--------------------------------------------------------------------+

void
ShipAI::FireControl()
{
}

// +--------------------------------------------------------------------+

void
ShipAI::AdjustDefenses()
{
	Shield* shield = ship->GetShield();

	if (shield) {
		double desire = 50;

		if (threat_missile || threat)
			desire = 100;

		shield->SetPowerLevel(desire);
	}
}

// +--------------------------------------------------------------------+

void
ShipAI::CheckTarget()
{
	if (target) {
		if (target->GetLife() == 0)
			target = 0;

		else if (target->GetType() == ESimObject::SHIP) {
			Ship* tgt_ship = (Ship*)target;

			if (tgt_ship->GetIFF() == ship->GetIFF() && !tgt_ship->IsRogue())
				target = 0;
		}
	}
}

FVector ShipAI::DefendRoute(Ship& Craft,FVector Route)
{
    const auto Type=Craft.GetClassification();
    if (Type!=CLASSIFICATION::COURIER && Type!=CLASSIFICATION::FREIGHTER && Type!=CLASSIFICATION::CARGO) return Route;
    auto* World=Sim::GetSim();
    auto* Director=Craft.GetDirector();
    if (!World || !Director || !World->HasSimulationAuthority() || World->GetPlayerShip()==&Craft ||
        Craft.HasNetworkPilot() || Craft.IsAirborne() || Craft.InTransition() || Craft.IsDying() || Craft.IsDead())
        return Route;
    const auto Mode=Director->GetType();
    if (Mode!=ESteerAIType::NAV && Mode!=ESteerAIType::STARSHIP && Mode!=ESteerAIType::FIGHTER) return Route;
    auto& AI=*static_cast<ShipAI*>(Director);
    const uint32 Now=Game::GetGameTime();
    if (!AI.TransportReview || Now-AI.TransportReview>=250)
    {
        AI.TransportReview=Now;
        const bool WasEvading=AI.TransportPressure>0.;
        AI.TransportPressure=0.;
        bool Missile=false;
        FVector Attackers = FVector::ZeroVector;
        double Earliest = TNumericLimits<double>::Max();
        for(ListIter<SimContact> It=Craft.GetContactList();++It;)
        {
            if (!It->HasFix() || Now-It->ObservationTime()>3000) continue;
            auto* Attacker=It->GetShip();
            auto* Shot=It->GetShot();
            if (Shot)
            {
                if (Shot->GetTarget()!=&Craft || Shot->GetLife()<=0 || Shot->GetIFF()==Craft.GetIFF()) continue;
            }
            else if (!Attacker || It->GetIFF(&Craft)<=0 || !Craft.IsHostileTo(Attacker) ||
                Attacker->IsDead() || Attacker->IsDying() ||
                (Attacker->GetTarget()!=&Craft && !It->Threat(&Craft))) continue;
            const FVector Relative=It->Location()-Craft.GetLocation();
            const double Range=Relative.Size();
            if (Range>18000. || Range<1.) continue;
            const FVector Approach=It->EstimatedVelocity()-Craft.GetVelocity();
            const double Closing=-(Relative|Approach)/Range;
            if (Shot && Closing<0.) continue;
            const double Arrival = Range/FMath::Max(1.,Closing);
            const FVector Predicted = Relative + Approach * FMath::Min(Arrival*.5,2.);
            if (Shot)
            {
                if (Arrival >= Earliest) continue;
                Earliest = Arrival;
                Missile = true;
                AI.TransportPressure = 1.;
                AI.TransportDanger = Predicted;
            }
            else if (!Missile)
            {
                // Blend attackers rather than reversing the break as their distances swap.
                const double Score = .65*(1.-Range/18000.);
                Attackers += Predicted.GetSafeNormal() * Score;
                if (Score > AI.TransportPressure)
                {
                    AI.TransportPressure = Score;
                    AI.TransportDanger = Predicted;
                }
            }
        }
        if (!Missile && Attackers.SizeSquared() > .01)
            AI.TransportDanger = Attackers;
        if (Missile && Craft.GetDecoy() && (!AI.LastFlare || Now-AI.LastFlare>=3000))
        {
            AI.LastFlare=Now;
            Craft.FireDecoy();
        }
        if (!WasEvading && AI.TransportPressure>0.)
            UE_LOG(LogTemp,Verbose,TEXT("[TransportDefense] %hs avoiding %s"),Craft.GetName(),Missile?TEXT("missile"):TEXT("attacker"));
    }
    return TransportDefense::Course(Route,AI.TransportDanger,AI.TransportPressure);
}
