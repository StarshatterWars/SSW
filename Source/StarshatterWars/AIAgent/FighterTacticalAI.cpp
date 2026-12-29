/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         FighterTacticalAI.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Fighter-specific mid-level (tactical) AI class
*/

#include "FighterTacticalAI.h"
#include "ShipTactics.h"
#include "SimRegion.h"

#include "ShipAI.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "SimShot.h"
#include "SimElement.h"
#include "Instruction.h"
#include "RadioMessage.h"
#include "Sensor.h"
#include "SimContact.h"
#include "WeaponGroup.h"
#include "Drive.h"
#include "Weapon.h"
#include "WeaponDesign.h"
#include "QuantumDrive.h"
#include "EscortTactics.h"
#include "Sim.h"
#include "StarSystem.h"
#include "GameStructs.h"

#include "Game.h"

// Minimal Unreal include for UE RNG and UE integer types:
#include "Math/UnrealMathUtility.h"

// +----------------------------------------------------------------------+

static const int WINCHESTER_FIGHTER = 0;
static const int WINCHESTER_ASSAULT = 1;
static const int WINCHESTER_STRIKE = 2;
static const int WINCHESTER_STATIC = 3;

// +----------------------------------------------------------------------+

FighterTacticalAI::FighterTacticalAI(ShipAI* ai)
	: TacticalAI(ai), secondary_selection_time(0)
{
	for (int i = 0; i < 4; i++)
		winchester[i] = false;

	ai_level = ai->GetAILevel();

	switch (ai_level) {
	default:
	case 2:  THREAT_REACTION_TIME = 1000; break;
	case 1:  THREAT_REACTION_TIME = 3000; break;
	case 0:  THREAT_REACTION_TIME = 6000; break;
	}
}


// +--------------------------------------------------------------------+

FighterTacticalAI::~FighterTacticalAI()
{
}

// +--------------------------------------------------------------------+

bool
FighterTacticalAI::CheckFlightPlan()
{
	navpt = ship->GetNextNavPoint();

	EInstruction order = EInstruction::Patrol;
	roe = FLEXIBLE;

	if (navpt) {
		order = navpt->GetAction();
        SimObject* Protected = (order == EInstruction::Escort || order == EInstruction::Defend)
            ? navpt->GetTarget() : nullptr;
        Ship* Ward = Protected && Protected->GetType() == ESimObject::SHIP ? static_cast<Ship*>(Protected) : nullptr;
        if (ship_ai)
            ship_ai->SetWard(Ward && Ward != ship && Ward->GetIFF() == ship->GetIFF() &&
                Ward->GetRegion() == ship->GetRegion() && !Ward->IsDead() && !Ward->IsDying() ? Ward : nullptr);

		switch (order) {
		case EInstruction::Launch:
		case EInstruction::Dock:
		case EInstruction::RTB:     
			roe = NONE;
			break;

		case EInstruction::Vector:
			roe = SELF_DEFENSIVE;
			if (element_index > 1)
				roe = DEFENSIVE;
			break;

		case EInstruction::Defend:
		case EInstruction::Escort: 
			roe = DEFENSIVE;
			break;

		case EInstruction::Intercept:
			if (element_index > 1)
				roe = DEFENSIVE;
			else
				roe = DIRECTED;
			break;

		case EInstruction::Recon:
		case EInstruction::Strike:
		case EInstruction::Assault: 
			roe = DIRECTED;
			break;

		case EInstruction::Patrol:
		case EInstruction::Sweep:   
			roe = FLEXIBLE;
			break;

		default: break;
		}

		if (order == EInstruction::Strike) {
			ship->SetSensorMode(ESensorMode::GM);

			if (IsStrikeComplete(navpt)) {
				ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
			}
		}

		else if (order == EInstruction::Assault) {
			if (ship->GetSensorMode() == ESensorMode::GM)
				ship->SetSensorMode(ESensorMode::STD);

			if (IsStrikeComplete(navpt)) {
				ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
			}
		}

		else {
			if (ship->GetSensorMode() == ESensorMode::GM)
				ship->SetSensorMode(ESensorMode::STD);
		}
	}

	switch (roe) {
	case NONE:              ship->SetDirectorInfo("Cruise");
		break;
	case SELF_DEFENSIVE:    ship->SetDirectorInfo("SELF DEF"); 
		break;
	case DEFENSIVE:         ship->SetDirectorInfo("DEFENSE");
		break;
	case DIRECTED:          ship->SetDirectorInfo("DIRECT");
		break;
	case FLEXIBLE:          ship->SetDirectorInfo("FLEX");
		break;
	default:                ship->SetDirectorInfo("???");
		break;
	}

	return (navpt != 0);
}

// +--------------------------------------------------------------------+

namespace SSWEscort
{
    SimSystem* SelectFighterAimPoint(Ship* Victim, Ship* Ward)
    {
        if (!Victim) return nullptr;
        // QuantumDrive has a distinct owner field. Resolve ownership on the concrete type.
        auto Usable = [Victim](auto* Part)
        {
            return Part && Part->GetShip() == Victim && Part->IsPowerOn() &&
                (Part->GetStatus() == SYSTEM_STATUS::NOMINAL || Part->GetStatus() == SYSTEM_STATUS::DEGRADED) &&
                !Part->GetMountLocation().ContainsNaN() &&
                FVector::DistSquared(Part->GetMountLocation(), Victim->GetLocation()) <=
                    FMath::Square(2. * Victim->GetNavigationHullRadius());
        };
        QuantumDrive* Jump = Victim->GetQuantumDrive();
        if (Usable(Jump) && (Jump->ActiveState() == QuantumDrive::ACTIVE_COUNTDOWN ||
                             Jump->ActiveState() == QuantumDrive::ACTIVE_PREWARP))
            return Jump;
        ListIter<WeaponGroup> Groups = Victim->GetWeapons();
        SimSystem* Gun = nullptr;
        while (++Groups)
        {
            ListIter<Weapon> Weapons = Groups->GetWeapons();
            while (++Weapons)
            {
                if (!Usable(Weapons.value())) continue;
                if (Ward && Weapons->GetTarget() == Ward) return Weapons.value();
                if (!Gun) Gun = Weapons.value();
            }
        }
        ListIter<Drive> Engines = Victim->GetDrives();
        while (++Engines)
            if (Usable(Engines.value())) return Engines.value();
        return Gun;
    }
}

void
FighterTacticalAI::SelectTarget()
{
	TacticalAI::SelectTarget();

	SimObject* target = ship_ai->GetTarget();

	if (target && (target->GetType() == ESimObject::SHIP) &&
		(Game::GetGameTime() - secondary_selection_time) > FSSWElementDoctrine::Delay(
            ship->GetElement() ? ship->GetElement()->Doctrine.TargetingMs : -1, THREAT_REACTION_TIME)) {
		Ship* Victim = static_cast<Ship*>(target);
        if (!ship->IsPlayer() && !ship->HasNetworkPilot() && Victim->IsStarship() && ship->GetTarget() == Victim &&
            Victim->GetIFF() != ship->GetIFF() && !Victim->IsDying() && !Victim->IsDead())
        {
            SimSystem* Aim = SSWEscort::SelectFighterAimPoint(Victim, ship->GetWard());
            ship_ai->SetTarget(Victim, Aim);
            if (ship->GetSubTarget() != Aim)
                ship->SetTarget(Victim, Aim);
        }
        SelectSecondaryForTarget(Victim);
		secondary_selection_time = Game::GetGameTime();
	}
}

// +--------------------------------------------------------------------+

void
FighterTacticalAI::SelectTargetDirected(Ship* tgt)
{
	Ship* potential_target = tgt;

	if (!tgt) {
		// try to target one of the element's objectives
		// (if it shows up in the contact list)

		SimElement* elem = ship->GetElement();

		if (elem) {
			Instruction* objective = elem->GetTargetObjective();

			if (objective) {
				SimObject* obj_sim_obj = objective->GetTarget();
				Ship* obj_tgt = 0;

				if (obj_sim_obj && obj_sim_obj->GetType() == ESimObject::SHIP)
					obj_tgt = (Ship*)obj_sim_obj;

				if (obj_tgt && ship->FindContact(obj_tgt))
					potential_target = obj_tgt;
			}
		}
	}

	if (!CanTarget(potential_target))
		potential_target = 0;

	ship_ai->SetTarget(potential_target);
	SelectSecondaryForTarget(potential_target);
}

// +--------------------------------------------------------------------+

bool FighterTacticalAI::PermitsShipEngagement(Ship* Candidate, SimContact* Report) const
{
    auto* Point = ship ? ship->GetNextNavPoint() : nullptr;
    auto* Flight = ship ? ship->GetElement() : nullptr;
    auto* Home = Flight ? Flight->GetCarrier() : nullptr;
    if (!Point || Point->GetAction()!=EInstruction::Patrol || !Home || Point->GetRouteAnchor()!=Home)
        return true;
    if (!Report && Candidate) Report=ship->FindContact(Candidate);
    if (!Candidate || !Report || Report->GetShip()!=Candidate || !Report->HasFix() ||
        Report->GetIFF(ship)<0 || ship->CheckFire() || Home->IsDead() || Home->GetRegion()!=ship->GetRegion() ||
        Candidate->GetRegion()!=ship->GetRegion() || Candidate->IsDead() || Candidate->IsDying() ||
        Candidate->InTransition() || Candidate==Home || Candidate==ship) return false;
    const double D2 = FVector::DistSquared(Report->Location(),Home->GetLocation());
    const bool Self = Report->Threat(ship);
    const bool OnCarrier = Report->Threat(Home);
    const bool Immediate = Self || (OnCarrier && D2 < 36.e6);
    const bool Authorized = roe==FLEXIBLE || roe==AGRESSIVE ||
        (roe==SELF_DEFENSIVE && Self) || (roe==DEFENSIVE && (Self || OnCarrier)) ||
        (roe==DIRECTED && ship->GetTarget()==Candidate);
    return SSWEscort::PatrolDecision(true,Candidate->IsRogue() || ship->IsHostileTo(Candidate),
        D2,Immediate,bRejoiningScreen,Authorized)==SSWEscort::EPatrolDecision::Engage;
}

void
FighterTacticalAI::SelectTargetOpportunity()
{
	// NON-COMBATANTS do not pick targets of opportunity:
	if (!ship || ship->GetIFF() == 0)
		return;

	Ship* PotentialTarget = nullptr;
	SimShot* CurrentShotTarget = nullptr;

	// pick the closest combatant ship with a different IFF code:
	double TargetDist = 1.0e15;
	double BestOpportunity = 0.;

	// FIGHTERS are primarily anti-air platforms, but may also attack smaller starships:
	Ship* Ward = ship->GetWard();
    // A local pilot may hand the fighter to the AI. Never take over manual or network controls.
    const bool Screening = Ward && roe == DEFENSIVE && !ship->HasNetworkPilot() &&
        (!ship->IsPlayer() || ship->GetDirector() == ship_ai);
    // Zero is the catalog default. Use the existing screen radius when no range was authored.
    const double ScreenLimit = Screening && ship->Design()->commit_range > 0.f
        ? .5 * ship->Design()->commit_range : 24000.;
    double BestThreat = 0.;
    if (ship_ai) ship_ai->SetScreenInvestigation(FVector::ZeroVector);
    SimElement* Patrol = ship->GetElement();
    Ship* Home = Patrol ? Patrol->GetCarrier() : nullptr;
    const bool bCarrierPatrol = Home && navpt && navpt->GetAction() == EInstruction::Patrol &&
        navpt->GetRouteAnchor() == Home && Home->GetRegion() == ship->GetRegion() && !Home->IsDead();
    TArray<TPair<SimElement*, FVector>, TInlineAllocator<4>> Stations;
    if (bCarrierPatrol && Sim::GetSim()) {
        // Both members see the same assignment. Compare patrol stations,
        // not pursuing aircraft, so an intercept cannot drag the next pair off station.
        ListIter<SimElement> Flights = Sim::GetSim()->GetElements();
        while (++Flights) {
            auto* Other = Flights.value();
            if (!Other || Other->GetCarrier()!=Home || Other->IsFinished() || !Other->IsActive()) continue;
            auto* Point = Other->GetNextNavPoint();
            if (Point && Point->GetAction()==EInstruction::Patrol && Point->GetRouteAnchor()==Home)
                Stations.Emplace(Other,OtherHand(Point->GetLocation()));
        }
    }
    bool Scout = false;
    double InvestigationRange = 0.;
    FVector Investigation = FVector::ZeroVector;
    if (bCarrierPatrol) {
        const double Range = FVector::Dist(ship->GetLocation(),Home->GetLocation());
        bRejoiningScreen = !SSWEscort::MayPursue(true,bRejoiningScreen,Range,60000.,false);
    }
    else if (!Screening) bRejoiningScreen = false;
    else if (SimElement* Flight = ship->GetElement()) {
        int32 Slot = -1, Count = 0;
        for (int32 I = 1; I <= Flight->GetNumShips(); ++I) {
            Ship* Member = Flight->GetShip(I);
            if (!Member || Member->IsDead() || Member->IsDying() || (Member->IsPlayer() && Member != ship) ||
                Member->HasNetworkPilot() || Member->GetRegion() != Ward->GetRegion() ||
                Member->GetWard() != Ward || Member->GetFlightPhase() != EOPSMode::ACTIVE) continue;
            if (Member == ship) Slot = Count;
            ++Count;
        }
        const double Radius = FMath::Min(24000., ScreenLimit);
        const double Separation = FVector::Dist(ship->GetLocation(), Ward->GetLocation());
        bRejoiningScreen = !SSWEscort::MayPursue(true, bRejoiningScreen, Separation, Radius, false);
        Scout = SSWEscort::MayInvestigate(Slot, Count) && !bRejoiningScreen;
        InvestigationRange = Radius;
    }
    if (!Ward && element_index > 1)
		Ward = ship->GetLeader();

	// commit range for patrol/sweep is 80 Km
	// (about 2 minutes for a fighter at max speed)
	if (roe == FLEXIBLE || roe == AGRESSIVE)
		TargetDist = ShipTactics::CommitRange(ship->Design()->commit_range);

	if (roe < FLEXIBLE)
		TargetDist = 0.5 * ShipTactics::CommitRange(ship->Design()->commit_range);

	int ClassLimit = (int)CLASSIFICATION::LCA;
	if (ship->GetClassification() == CLASSIFICATION::ATTACK)
		ClassLimit = (int)CLASSIFICATION::DESTROYER;

    // Evaluate at tactical cadence, using the same relative motion as the fighter's guns.
    Weapon* Gun = ship->GetPrimary();
    const WeaponDesign* GunData = Gun ? Gun->Design() : nullptr;
    const auto ScoreSolution = [&](double Score, Ship* Candidate, SimContact* Track)
    {
        // Keep tracking an approaching contact, but prefer an actual attacker
        // over an aircraft that has only selected a friendly as its target.
        if (Score > 0. && ship->GetRegion() && !ship->GetRegion()->AllowsPatrolFire(*ship,Candidate))
            Score *= .05;
        if (Score <= 0. || !GunData || GunData->beam || Gun->Velocity() <= 0. ||
            !Gun->CanTarget(uint32(Candidate->GetClassification()))) return Score;
        const FVector R = Track->Location() - ship->GetLocation();
        const FVector V = Track->EstimatedVelocity() - ship->GetVelocity();
        const double T = ShipTactics::LeadSeconds(R.SizeSquared(), R | V, V.SizeSquared(),
                                                 Gun->Velocity(), GunData->max_range);
        if (T <= 0. || T * Gun->Velocity() < GunData->min_range) return Score;
        return ShipTactics::WithSolution(Score, (R + V*T).GetSafeNormal() | ship->GetCam().vpn());
    };

	ListIter<SimContact> ContactIter = ship->GetContactList();
	while (++ContactIter) {
		SimContact* Contact = ContactIter.value();
		if (!Contact)
			continue;

		Ship* ContactShip = Contact->GetShip();
		SimShot* ContactShot = Contact->GetShot();
		const int ContactIFF = Contact->GetIFF(ship);

		bool bRogue = false;
		if (ContactShip)
			bRogue = ContactShip->IsRogue() || (ContactIFF==0 && ship->IsHostileTo(ContactShip));

        if (ContactShip && ContactShip != Ward && ContactShip != ship && !ContactShip->IsDead() &&
            (ContactIFF < 0 || !Contact->HasFix()) && Screening && Scout &&
            ContactIFF != ship->GetIFF() && ContactIFF != 0 && ContactIFF != 1000) {
            const FVector Offset = Contact->Location() - Ward->GetLocation();
            if (Offset.Size() < InvestigationRange) {
                InvestigationRange = Offset.Size();
                Investigation = Offset * .65;
            }
        }
        if (ContactShip && !Contact->HasFix()) continue;
        if (ContactShip && ship->GetElement())
        {
            const auto& Policy = ship->GetElement()->Doctrine;
            const uint32 AgeMs = Game::GetGameTime() - Contact->AcquisitionTime();
            if (AgeMs < FSSWElementDoctrine::Delay(Policy.DetectionMs,0) +
                        FSSWElementDoctrine::Delay(Policy.TargetingMs,0)) continue;
        }
		if (!bRogue && (ContactIFF <= 0 || ContactIFF == ship->GetIFF() || ContactIFF == 1000))
			continue;

		// reasonable target?
		if (ContactShip && (int) ContactShip->GetClassification() <= ClassLimit && !ContactShip->InTransition()) {

			if (!ContactShip->GetLife() || ContactShip->IsDying() || ContactShip->IsDead())
                continue;
            if (bCarrierPatrol) {
                const FVector Pos = Contact->Location();
                if (!PermitsShipEngagement(ContactShip,Contact)) continue;
                const bool Immediate = Contact->Threat(ship) ||
                    (Contact->Threat(Home) && FVector::DistSquared(Pos,Home->GetLocation()) < 36.e6);
                if (!Immediate) {
                    double Nearest = TNumericLimits<double>::Max();
                    SimElement* Assigned = Patrol;
                    for (const auto& Station : Stations) {
                        const double D = FVector::DistSquared(Station.Value,Pos);
                        if (D < Nearest) { Assigned = Station.Key; Nearest = D; }
                    }
                    if (Assigned != Patrol) continue;
                }
            }
            const bool Support=Patrol && Patrol->CoverRequests.Notices.Num() && ship->CanShareTracks() &&
                Patrol->CoverRequests.Requests(ContactShip->GetIdentity(),Game::GetGameTime());
            if (Screening)
            {
                const FVector Offset = Contact->Location() - Ward->GetLocation();
                const double Separation = Offset.Size();
                const bool Closing = FVector::DotProduct(Offset, Contact->EstimatedVelocity() - Ward->GetVelocity()) < 0.;
                const bool OnWard = Contact->Threat(Ward) || ContactShip->GetTarget() == Ward;
                const bool OnSelf = Contact->Threat(ship) || ContactShip->GetTarget() == ship;
                const double Limit = ScreenLimit;
                // A lone guard stays with the courier, but may intercept confirmed attackers
                // before they reach the close screen. Closing alone only counts inside 6 km.
                const double OwnRange = FVector::Dist(ship->GetLocation(), Contact->Location());
                const bool CloseAttack = OnSelf && OwnRange < 3500. && Separation <= Limit;
                const bool Immediate = CloseAttack || (Separation <= FMath::Min(8000., Limit) &&
                    (OnWard || OnSelf || (Closing && Separation <= 6000.)));
                if (!SSWEscort::MayPursue(Scout, false, Separation, Limit, Immediate)) continue;
                // A damaged escort must break a close attack instead of ignoring its pursuer.
                const double Survival = CloseAttack && ship->GetHullStrength() < 60 ? 5. : 0.;
                const double Score = ScoreSolution(Survival + (Support ? 1.2 : 1.) * SSWEscort::Threat(OwnRange,
                    Separation, Limit, OnWard, OnSelf || bRogue, Closing, ContactShip == ship_ai->GetTarget()), ContactShip, Contact);
                if (Score > BestThreat)
                {
                    BestThreat = Score;
                    PotentialTarget = ContactShip;
                }
                continue;
            }
            if (!bRogue && !bCarrierPatrol) {
                SimObject* TheirTarget = ContactShip->GetTarget();

				// if we are self-defensive, is this contact engaging us?
				if (roe == SELF_DEFENSIVE && TheirTarget != ship)
					continue;

				// if we are defending, is this contact engaging us or our ward?
				if (roe == DEFENSIVE && TheirTarget != ship && (!Ward || TheirTarget != Ward))
					continue;
			}

			// found an enemy, check distance:
			const double Dist = FVector::Dist(ship->GetLocation(), Contact->Location());
            const double Score = ScoreSolution(ShipTactics::Priority(Dist, .75 * TargetDist,
                Ward && ContactShip->GetTarget() == Ward, ContactShip->GetTarget() == ship,
                Support, ContactShip == ship_ai->GetTarget()), ContactShip, Contact);

			if (Score > BestOpportunity) {

				// if on patrol, check target distance from navpoint:
				if (roe == FLEXIBLE && navpt) {
					// Convert authored patrol point into the contact simulation frame.
					const double NDist = (OtherHand(navpt->GetLocation()) - Contact->Location()).Length();
					if (NDist > 80e3)
						continue;
				}

				PotentialTarget = ContactShip;
                BestOpportunity = Score;
			}
		}

		else if (ContactShot && ContactShot->IsDrone()) {
			// found an enemy shot, do we have enough time to engage?
			if (ContactShot->GetEta() < 10)
				continue;

			// Keep missile ranking independent of ship range and iteration order.
            if (ContactShot->GetLife() <= 0 || !ship->IsHostileTo(ContactShot)) continue;
            const bool Self = ContactShot->IsTracking(ship);
            const bool Direct = Self || (Ward && ContactShot->IsTracking(Ward));
            if ((roe == SELF_DEFENSIVE && !Self) || (roe == DEFENSIVE && !Direct)) continue;
            const double Range = FVector::Dist(ship->GetLocation(), Contact->Location());
            if (Range > TargetDist) continue;
            if (!CurrentShotTarget || ShipTactics::PreferIncoming(Direct, ContactShot->GetEta(), Range,
                CurrentShotTarget->IsTracking(ship) || (Ward && CurrentShotTarget->IsTracking(Ward)),
                CurrentShotTarget->GetEta(), FVector::Dist(ship->GetLocation(), CurrentShotTarget->GetLocation())))
                CurrentShotTarget = ContactShot;
		}
	}

	if (ship_ai) {
		if (CurrentShotTarget) {
			ship_ai->SetTarget(CurrentShotTarget);
		}
		else {
			if (Screening && !PotentialTarget && Scout)
                ship_ai->SetScreenInvestigation(Investigation);
            if ((Screening || bCarrierPatrol) && !PotentialTarget && (ship_ai->GetTarget() || ship->GetTarget()))
                ship_ai->DropTarget(0.);
            else if (ship_ai->GetTarget() != PotentialTarget)
                ship_ai->SetTarget(PotentialTarget);
            SelectSecondaryForTarget(PotentialTarget);
		}
	}
}

// +--------------------------------------------------------------------+

int
FighterTacticalAI::ListSecondariesForTarget(Ship* tgt, List<WeaponGroup>& weps)
{
	weps.clear();

	if (tgt) {
		ListIter<WeaponGroup> iter = ship->GetWeapons();
		while (++iter) {
			WeaponGroup* w = iter.value();

			if (w->IsMissile() && !w->IsDecoy() && !w->IsProbe() && w->Ammo() > 0 &&
                w->CanTarget((uint32) tgt->GetClassification()))
				weps.append(w);
		}
	}

	return weps.size();
}

void
FighterTacticalAI::SelectSecondaryForTarget(Ship* tgt)
{
	if (tgt) {
		int wix = WINCHESTER_FIGHTER;

		if (tgt->IsGroundUnit())      wix = WINCHESTER_STRIKE;
		else if (tgt->IsStatic())     wix = WINCHESTER_STATIC;
		else if (tgt->IsStarship())   wix = WINCHESTER_ASSAULT;

		WeaponGroup* best = 0;
		List<WeaponGroup> weps;

		if (ListSecondariesForTarget(tgt, weps)) {
			winchester[wix] = false;

            const double Range = FVector::Dist(ship->GetLocation(), tgt->GetLocation());
            const double Fraction = ShipTactics::LaunchFraction(tgt->GetClassification()==CLASSIFICATION::MINE,
                tgt->IsDropship(),ai_level);
            const double Remaining = FMath::Max(1.,double(tgt->GetIntegrity()));
            WeaponGroup* Current = ship->GetSecondaryGroup();
            double BestScore = 0.;
            for (ListIter<WeaponGroup> It=weps; ++It;)
            {
                WeaponGroup* Group = It.value();
                Weapon* Launcher = Group->GetSelected();
                const auto* Data = Group->GetDesign();
                if (!Data || !Launcher || !Launcher->Enabled() ||
                    Launcher->GetFiringOrders()!=WeaponsOrders::MANUAL) continue;
                const int Rounds = FMath::Clamp(Data->ripple_count,1,Group->Ammo());
                const double Score = ShipTactics::MissileScore(Range,Data->min_range,Data->max_range*Fraction,
                    Data->damage*Rounds,Remaining,Group->Ammo(),Group==Current);
                if (Score > BestScore) { BestScore=Score; best=Group; }
            }
            // A damaged or empty rack must never leave the director spinning.
            for (int Left=ship->GetWeapons().size(); best && Left>0 && ship->GetSecondaryGroup()!=best; --Left)
                ship->CycleSecondary();
		}

		else {
			winchester[wix] = true;

			// if we have NO weapons that can hit this target,
			// just drop it:

			Weapon* primary = ship->GetPrimary();
			if (!primary || !primary->CanTarget((uint32)tgt->GetClassification())) {
				ship_ai->DropTarget(3);
				ship->DropTarget();
			}
		}

		if (tgt->IsGroundUnit())
			ship->SetSensorMode(ESensorMode::GM);

		else if (ship->GetSensorMode() == ESensorMode::GM)
			ship->SetSensorMode(ESensorMode::STD);
	}
}

// +--------------------------------------------------------------------+

void
FighterTacticalAI::FindFormationSlot(INSTRUCTION_FORMATION formation)
{
	// find the formation delta:
	int s = element_index - 1;
	Point delta(5 * s, 0, -5 * s);

	// diamond:
	if (formation == INSTRUCTION_FORMATION::DIAMOND) {
		switch (element_index) {
		case 2:  delta = FVector(12, -1, -10); break;
		case 3:  delta = FVector(-12, -1, -10); break;
		case 4:  delta = FVector(0, -2, -20); break;
		}
	}

	// spread:
	if (formation == INSTRUCTION_FORMATION::SPREAD) {
		switch (element_index) {
		case 2:  delta = FVector(15, 0, 0); break;
		case 3:  delta = FVector(-15, 0, 0); break;
		case 4:  delta = FVector(-30, 0, 0); break;
		}
	}

	// box:
	if (formation == INSTRUCTION_FORMATION::BOX) {
		switch (element_index) {
		case 2:  delta = FVector(15, 0, 0); break;
		case 3:  delta = FVector(0, -2, -20); break;
		case 4:  delta = FVector(15, -2, -20); break;
		}
	}

	// trail:
	if (formation == INSTRUCTION_FORMATION::TRAIL) {
		delta = FVector(0, s, -20 * s);
	}

	ship_ai->SetFormationDelta(delta * ship->GetRadius() * 2);
}

// +--------------------------------------------------------------------+

void
FighterTacticalAI::FindThreat()
{
	// pick the closest contact on Threat Warning System:
	Ship* threat_ship = 0;
	SimShot* threat_missile = 0;
	double      threat_dist = 1e9;

	ListIter<SimContact> c_iter = ship->GetContactList();

	while (++c_iter) {
		SimContact* contact = c_iter.value();

		if (contact->Threat(ship) &&
			(Game::GetGameTime() - contact->AcquisitionTime()) > FSSWElementDoctrine::Delay(
                ship->GetElement() ? (contact->GetShot() ? ship->GetElement()->Doctrine.EvasionMs :
                    ship->GetElement()->Doctrine.DetectionMs) : -1, THREAT_REACTION_TIME)) {

			double rng = contact->Range(ship);

			if (contact->GetShot()) {
				if (!ShipTactics::MoreUrgent(contact->GetShot(), threat_missile, ship)) continue;
				threat_missile = contact->GetShot();
			}

			else if (rng < threat_dist && contact->GetShip()) {
				Ship* candidate = contact->GetShip();

				if (candidate->InTransition())
					continue;

				if (candidate->IsStarship() && rng < 50e3) {
					threat_ship = candidate;
					threat_dist = rng;
				}

				else if (candidate->IsDropship() && rng < 25e3) {
					threat_ship = candidate;
					threat_dist = rng;
				}

				// static and ground units:
				else if (rng < 30e3) {
					threat_ship = candidate;
					threat_dist = rng;
				}
			}
		}
	}

	ship_ai->SetThreat(threat_ship);
	ship_ai->SetThreatMissile(threat_missile);
}

// +--------------------------------------------------------------------+

bool
FighterTacticalAI::IsStrikeComplete(Instruction* instr)
{
	// wingmen can not call a halt to a strike:
	if (!ship || element_index > 1)
		return false;

	// if there's nothing to shoot at, we must be done:
	if (!instr || !instr->GetTarget() || instr->GetTarget()->GetLife() == 0 ||
		instr->GetTarget()->GetType() != ESimObject::SHIP)
		return true;

	// break off strike only when ALL weapons are expended:
	// (remember to check all relevant wingmen)
	SimElement* element = ship->GetElement();
	Ship* target = (Ship*)instr->GetTarget();

	if (!element)
		return true;

	for (int i = 0; i < element->GetNumShips(); i++) {
		Ship* s = element->GetShip(i + 1);

		if (!s || s->GetIntegrity() < 25) // || (s->Location() - target->Location()).length() > 250e3)
			continue;

		ListIter<WeaponGroup> g_iter = s->GetWeapons();
		while (++g_iter) {
			WeaponGroup* w = g_iter.value();

			if (w->Ammo() && w->CanTarget((uint32)target->GetClassification())) {
				ListIter<Weapon> w_iter = w->GetWeapons();

				while (++w_iter) {
					Weapon* weapon = w_iter.value();

					if (weapon->GetStatus() > SYSTEM_STATUS::CRITICAL)
						return false;
				}
			}
		}
	}

	// still here?  we must be done!
	return true;
}
