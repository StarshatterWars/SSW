/*  Project STARSHATTER WARS
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios

	SUBSYSTEM:    Stars.exe
	FILE:         CarrierAI.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	"Air Boss" AI class for managing carrier fighter squadrons
*/

#include "CarrierAI.h"
#include "EscortTactics.h"

#include "ShipAI.h"
#include "Ship.h"
#include "ShipLoad.h"
#include "ShipDesign.h"
#include "SimElement.h"
#include "FlightPlanner.h"
#include "Instruction.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "Hangar.h"
#include "FlightDeck.h"
#include "Mission.h"
#include "SimContact.h"
#include "Sim.h"
#include "StarSystem.h"
#include "Callsign.h"
#include "GameStructs.h"
#include "Game.h"
#include "Random.h"

// Unreal (for UE_LOG)
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogTempCarrierAI, Log, All);

// +----------------------------------------------------------------------+

CarrierAI::CarrierAI(Ship* s, int level)
	: 
    sim(0),
    ship(s),
    hangar(0),
    flight_planner(0),
    exec_time(0),
    hold_time(0),
    ai_level(level)
{
	if (ship) {
		sim = Sim::GetSim();
		hangar = ship->GetHangar();

		for (int i = 0; i < 4; i++)
			patrol_elem[i] = 0;

		if (ship)
			flight_planner = new FlightPlanner(ship);

		hold_time = (int)Game::GetGameTime();
	}
}

CarrierAI::~CarrierAI()
{
	delete flight_planner;
}

// +--------------------------------------------------------------------+

void
CarrierAI::ExecFrame(double secs)
{
	const int INIT_HOLD = 15000;
	const int EXEC_PERIOD = 3000;

	if (!sim || !ship || !hangar || !sim->HasSimulationAuthority() ||
		ship->IsDead() || ship->IsDying() || ship->IsPlayer() || sim->GetPlayerShip()==ship)
		return;

	const int Now = (int)Game::GetGameTime();
	const bool Normal = Now - hold_time >= INIT_HOLD;
	const bool Incoming = ship->GetThreatList().size()>0;
	if ((Normal || Incoming) && Now - exec_time > EXEC_PERIOD) {
		// A strike hold must not delay the deck crew when missiles are inbound.
		if (Incoming) CheckPatrolCoverage();
		if (Normal) CheckHostileElements();
		if (!Incoming) CheckPatrolCoverage();
		exec_time = Now;
	}
}

// +--------------------------------------------------------------------+

bool
CarrierAI::CheckPatrolCoverage()
{
	const DWORD PATROL_PERIOD = 900 * 1000;

	// Remove stale references before matching live patrols, including packages
	// still in preparation. A salvo is one reason to scramble, not one per round.
	for (auto& Patrol : patrol_elem)
		if (Patrol && (!sim->GetElements().contains(Patrol) || Patrol->IsFinished()))
			Patrol = nullptr;

	// pick up existing patrol elements:

	ListIter<SimElement> iter = sim->GetElements();
	while (++iter) {
		SimElement* elem = iter.value();

		if (elem->GetCarrier() == ship &&
			(elem->GetMissionType() == (int)EMissionType::PATROL ||
				elem->GetMissionType() == (int)EMissionType::SWEEP ||
				elem->GetMissionType() == (int)EMissionType::AIR_PATROL ||
				elem->GetMissionType() == (int)EMissionType::AIR_SWEEP) &&
			!elem->IsSquadron() &&
			!elem->IsFinished()) {

			bool found = false;
			int  open = -1;

			for (int i = 0; i < 4; i++) {
				if (patrol_elem[i] == elem)
					found = true;

				else if (patrol_elem[i] == 0 && open < 0)
					open = i;
			}

			if (!found && open >= 0) {
				patrol_elem[open] = elem;
			}
		}
	}

	const DWORD LastLaunch = hangar->GetLastPatrolLaunch();
	const DWORD SinceLaunch = static_cast<DWORD>(Game::GetGameTime()) - LastLaunch;
	constexpr DWORD EmergencyInterval = 120 * 1000;
	const bool UncoveredAttack = ship->GetThreatList().size()>0 &&
		(!LastLaunch || SinceLaunch >= EmergencyInterval) &&
		!patrol_elem[0] && !patrol_elem[1] && !patrol_elem[2] && !patrol_elem[3];

	// manage the four screening patrols:

	for (int i = 0; i < 4; i++) {
		SimElement* elem = patrol_elem[i];

		if (elem) {
			if (elem->IsFinished()) {
				patrol_elem[i] = 0;
			}
			else {
				LaunchElement(elem);
			}
		}

		else if (UncoveredAttack || SinceLaunch > PATROL_PERIOD || !LastLaunch) {
			SimElement* patrol = nullptr;
			for (int S=0; S<hangar->NumSquadrons() && !patrol; ++S) {
				const auto* Design = hangar->SquadronDesign(S);
				if (Design && Design->type == (int)CLASSIFICATION::FIGHTER)
					patrol = CreatePackage(S, 2, (int)EMissionType::PATROL, nullptr, "ACM Medium Range");
			}
			if (!patrol) return false;
			patrol_elem[i] = patrol;
			if (flight_planner)
				flight_planner->CreatePatrolRoute(patrol, i);
			hangar->SetLastPatrolLaunch(Game::GetGameTime());
			return true;
		}
	}

	return false;
}

// +--------------------------------------------------------------------+

bool
CarrierAI::CheckHostileElements()
{
    if (!sim || !ship || !hangar || ship->CheckFire() || !sim->HasSimulationAuthority()) return false;
    TSet<SimElement*> Covered;
    ListIter<SimElement> Flights=sim->GetElements();
    while (++Flights) {
        if (Flights->GetCarrier()==ship && !Flights->IsSquadron() &&
            Flights->GetAssignment() && !Flights->IsFinished())
            Covered.Add(Flights->GetAssignment());
    }
    struct FDispatch { SimElement* Group; double Score; };
    TArray<FDispatch,TInlineAllocator<16>> Candidates;
	ListIter<SimElement> iter = sim->GetElements();
	while (++iter) {
		SimElement* elem = iter.value();

		// if this element is hostile to us
		// or if the element is a target objective
		// of the carrier, or is hostile to any
		// of our squadrons...

		bool hostile = false;

		if (elem->IsHostileTo(ship) || elem->IsObjectiveTargetOf(ship)) {
			hostile = true;
		}
		else {
			for (int i = 0; i < hangar->NumSquadrons() && !hostile; i++) {
				int squadron_iff = hangar->SquadronIFF(i);

				if (elem->IsHostileTo(squadron_iff))
					hostile = true;
			}
		}

        if (!hostile || Covered.Contains(elem) || elem->IsFinished()) continue;
        Ship* Lead=elem->GetShip(1);
        if (!Lead || Lead->IsGroundUnit() || Lead->IsDead() || Lead->IsDying()) continue;
        auto* Report=ship->FindContact(Lead);
        if (!Report || !Report->HasFix() || Report->GetIFF(ship)<=0 || !ship->IsHostileTo(Lead)) continue;
        const double Score=SSWEscort::DispatchPriority(Report->Location()-ship->GetLocation(),
            Report->EstimatedVelocity()-ship->GetVelocity(),Report->Threat(ship),elem->IsObjectiveTargetOf(ship));
        Candidates.Add(FDispatch{elem,Score});
    }
    Candidates.StableSort([](const FDispatch& A,const FDispatch& B){return A.Score>B.Score;});
    for (const auto& Request:Candidates) {
        if (!CreateStrike(Request.Group)) continue;
        hold_time = (int)Game::GetGameTime() + 30000;
        return true;
    }

	return false;
}

bool
CarrierAI::CreateStrike(SimElement* elem)
{
	SimElement* strike = 0;
	Ship* target = elem->GetShip(1);

	if (target && !target->IsGroundUnit()) {
		SimContact* contact = ship->FindContact(target);
		if (contact && contact->HasFix() && contact->GetIFF(ship) > 0 && ship->IsHostileTo(target)) {

			// fighter intercept
			if (target->IsDropship()) {
				int squadron = 0;
				if (hangar->NumSquadrons()>1 && hangar->NumShipsReady(1) >= hangar->NumShipsReady(0))
					squadron = 1;

				int count = 2;

				if (count < elem->GetNumShips())
					count = elem->GetNumShips();

				strike = CreatePackage(squadron, count, (int)EMissionType::INTERCEPT, elem->GetName(), "ACM Medium Range");

				if (strike) {
					strike->SetAssignment(elem);

					if (flight_planner)
						flight_planner->CreateStrikeRoute(strike, elem);
				}
			}

			// starship or station assault
			else {
				int squadron = 0;
				if (hangar->NumSquadrons() > 1)
					squadron = 1;
				if (hangar->NumSquadrons() > 2)
					squadron = 2;

				int count = 2;

				if (target->GetClassification() > CLASSIFICATION::FRIGATE) {
					count = 4;
					strike = CreatePackage(squadron, count, (int)EMissionType::ASSAULT, elem->GetName(), "Hvy Ship Strike");
				}
				else {
					count = 2;
					strike = CreatePackage(squadron, count, (int)EMissionType::ASSAULT, elem->GetName(), "Ship Strike");
				}

                SimElement* Cover = nullptr;
                const int CoverSquadron = squadron > 1 ? squadron - 1 : squadron;
                const auto ReservePair = [&]() {
                    return CreatePackage(CoverSquadron, 2, (int)EMissionType::ESCORT_STRIKE,
                                         strike->GetName(), "ACM Short Range");
                };
                const auto Cancel = [&](SimElement* Held) {
                    // All freshly allocated slots are PREP. The final StandDown destroys Held.
                    TArray<int,TInlineAllocator<4>> Pending;
                    for (int I=0; I<hangar->SquadronSize(squadron); ++I) {
                        const auto* Slot = hangar->GetSlot(squadron,I);
                        if (Slot && hangar->GetPackageElement(Slot)==Held) Pending.Add(I);
                    }
                    for (int I : Pending) hangar->StandDown(squadron,I);
                };
                if (!SSWEscort::CompletePackage(strike, target->GetHangar()!=nullptr, Cover, ReservePair, Cancel))
                    return false;
                strike->SetAssignment(elem);
                if (flight_planner) {
                    flight_planner->CreateStrikeRoute(strike,elem);
                    if (Cover) flight_planner->CreateEscortRoute(Cover,strike);
                }
			}
		}
	}

	return strike != 0;
}

// +--------------------------------------------------------------------+

SimElement*
CarrierAI::CreatePackage(int SquadronIndex, int PackageSize, int MissionCode, const char* Target, const char* LoadoutName)
{
	if (!ship || !hangar || SquadronIndex < 0 || SquadronIndex >= hangar->NumSquadrons() ||
		PackageSize < 1 ||
		MissionCode < (int)EMissionType::PATROL ||
		hangar->NumShipsReady(SquadronIndex) < PackageSize)
	{
		return nullptr;
	}

    Sim* SimContext = Sim::GetSim();
    if (!SimContext || !SimContext->HasSimulationAuthority()) return nullptr;

    // Select the complete flight before creating a mission element. The hangar
    // owns both the airframe and its loadout from PREP through recovery.
    TArray<int, TInlineAllocator<4>> Slots;
    for (int I=0; I<hangar->SquadronSize(SquadronIndex) && Slots.Num()<PackageSize; ++I) {
        const auto* Slot=hangar->GetSlot(SquadronIndex,I);
        if (Slot && hangar->GetState(Slot)==Hangar::STORAGE && hangar->GetDesign(Slot) &&
            !hangar->GetPackageElement(Slot)) Slots.Add(I);
    }
    if (Slots.Num()!=PackageSize) return nullptr;
    TArray<FlightDeck*, TInlineAllocator<4>> Decks;
    for (int I=0; I<ship->NumFlightDecks(); ++I) {
        auto* Deck=ship->GetFlightDeck(I);
        if (Deck && Deck->GetCarrier()==ship && Deck->IsLaunchDeck() && Deck->NumSlots()>0 &&
            (Deck->GetStatus()==SYSTEM_STATUS::NOMINAL || Deck->GetStatus()==SYSTEM_STATUS::DEGRADED))
            Decks.Add(Deck);
    }
    if (Decks.IsEmpty()) return nullptr;
    const char* Callsign = SimContext->FindAvailCallsign(ship->GetIFF());
    if (!Callsign || !*Callsign) return nullptr;
    SimElement* Element = SimContext->CreateElement(Callsign, ship->GetIFF(), MissionCode);
    if (!Element) return nullptr;

	int LoadoutStorage[16] = {};
	int* Loadout = nullptr;
	const ShipDesign* SquadronDesign = hangar->SquadronDesign(SquadronIndex);

	Element->SetSquadron(hangar->SquadronName(SquadronIndex));
	Element->SetCarrier(ship);

	if (Target) {
		EInstruction InstructionCode = EInstruction::Vector;

		switch (MissionCode) {
		case (int)EMissionType::ASSAULT:
			InstructionCode = EInstruction::Assault;  
			break;

		case (int)EMissionType::STRIKE:
			InstructionCode = EInstruction::Strike;   
			break;

		case (int)EMissionType::AIR_INTERCEPT:
		case (int)EMissionType::INTERCEPT:
			InstructionCode = EInstruction::Intercept; 
			break;

		case (int)EMissionType::ESCORT:
		case (int)EMissionType::ESCORT_STRIKE:
		case (int)EMissionType::ESCORT_FREIGHT:
			InstructionCode = EInstruction::Escort; 
			break;

		case (int)EMissionType::DEFEND:
			InstructionCode = EInstruction::Defend;
			break;

		default:
			break;
		}

		Instruction* Objective = new Instruction(InstructionCode, Target);
		if (Objective) {
			Element->AddObjective(Objective);
		}
	}

	if (SquadronDesign && LoadoutName) {
		Text Name = LoadoutName;
		Name.setSensitive(false);

		ListIter<ShipLoad> ShipLoads = (List<ShipLoad>&)SquadronDesign->loadouts;

		while (++ShipLoads)
		{
			if (Name == ShipLoads->GetName())
			{
                Loadout = LoadoutStorage;
				for (int i = 0; i < 16; i++)
				{
					Loadout[i] = ShipLoads->GetStation(i);
				}

				Element->SetLoadout(Loadout);
				break;
			}
		}
	}

    // Balance pending aircraft per catapult. Re-read after every reservation.
    for (int I=0; I<Slots.Num(); ++I) {
        FlightDeck* Selected = Decks[0];
        double Best = TNumericLimits<double>::Max();
        for (FlightDeck* Deck : Decks) {
            const double Score = double(hangar->PreflightQueue(Deck)+1)/Deck->NumSlots();
            if (Score<Best) { Best=Score; Selected=Deck; }
        }
        if (!hangar->GotoAlert(SquadronIndex,Slots[I],Selected,Element,Loadout,
                               MissionCode > (int)EMissionType::SWEEP)) {
            // StandDown destroys the element on release of the final PREP slot.
            if (!I) SimContext->DestroyElement(Element);
            for (int J=I-1; J>=0; --J) hangar->StandDown(SquadronIndex,Slots[J]);
            return nullptr;
        }
    }

	return Element;
}

// +--------------------------------------------------------------------+

bool
CarrierAI::LaunchElement(SimElement* elem)
{
	bool result = false;

	if (!elem)
		return result;

	for (int squadron = 0; squadron < hangar->NumSquadrons(); squadron++) {
		for (int slot = 0; slot < hangar->SquadronSize(squadron); slot++) {
			const HangarSlot* s = hangar->GetSlot(squadron, slot);

			if (hangar->GetState(s) == Hangar::ALERT &&
				hangar->GetPackageElement(s) == elem) {

				result |= hangar->Launch(squadron, slot);
			}
		}
	}

	return result;
}

