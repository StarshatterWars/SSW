/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Hangar.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Everything needed to store and maintain space craft

	See Also: FlightDeck
*/

#include "Hangar.h"
#include "CampaignFleet.h"
#include "CombatUnit.h"
#include "OrdnanceMagazine.h"
#include "Power.h"

#include "CoreMinimal.h"
#include "HAL/PlatformMemory.h"

#include "FlightDeck.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Sim.h"
#include "SimRegion.h"
#include "Instruction.h"
#include "SimElement.h"
#include "Mission.h"
#include "RadioMessage.h"
#include "Campaign.h"
#include "Combatant.h"
#include "CombatGroup.h"
#include "StarshatterWarsLog.h"

#include "Game.h"

// +======================================================================+

class HangarSlot
{
	friend class Hangar;

public:
	static const char* TYPENAME() { return "HangarSlot"; }

	HangarSlot();
	~HangarSlot();
	int operator == (const HangarSlot& that) const { return this == &that; }

private:
	Text              squadron;
    int32 fleet_index=INDEX_NONE;
    FGuid fleet_hull;
    TOptional<double> StoredFuelPercent;
	CombatGroup*	  group;
	Ship*			  ship;
	int               iff;
	const ShipDesign* design;
	FlightDeck*		  deck;
	int               slot;
	int               state;
	double            time;
	SimElement*		  package;
	bool              alert_hold;
	int               loadout[16];
};

// +--------------------------------------------------------------------+

HangarSlot::HangarSlot()
	: 
    group(0),
    ship(0),
    iff(0),
    design(0),
    deck(0),
    slot(0),
    state(0),
    time(0),
    package(0),
    alert_hold(false)
{
	for (int i = 0; i < 16; i++)
		loadout[i] = -1;
}

HangarSlot::~HangarSlot()
{
}

// +======================================================================+

Hangar::Hangar()
	: ship(0), nsquadrons(0), last_patrol_launch(0)
{
	FMemory::Memzero(nslots, sizeof(nslots));
	FMemory::Memzero(squadrons, sizeof(squadrons));
}

// +----------------------------------------------------------------------+

Hangar::Hangar(const Hangar& s)
	: ship(0), nsquadrons(s.nsquadrons), last_patrol_launch(s.last_patrol_launch)
{
	FMemory::Memzero(nslots, sizeof(nslots));
	FMemory::Memzero(squadrons, sizeof(squadrons));
}

// +--------------------------------------------------------------------+

Hangar::~Hangar()
{
	for (int i = 0; i < MAX_SQUADRONS; i++)
		delete[] squadrons[i];
}

// +--------------------------------------------------------------------+

void
Hangar::ExecFrame(double seconds)
{
    if (!FMath::IsFinite(seconds) || seconds < 0) return;
	for (int n = 0; n < nsquadrons; n++) {
		if (squadrons[n] && nslots[n] > 0) {
			for (int i = 0; i < nslots[n]; i++) {
				HangarSlot* slot = &squadrons[n][i];
                // Deck may release and clear the slot before this hangar observes LAUNCH.
                // Do not return a flying fighter's inventory slot to STORAGE.
                if (slot->ship && slot->state >= ALERT && slot->state <= LAUNCH &&
                    slot->ship->GetFlightPhase() >= EOPSMode::LAUNCH &&
                    slot->ship->GetFlightPhase() <= EOPSMode::APPROACH) {
                    slot->state = ACTIVE;
                    slot->time = 0;
                }


				switch (slot->state) {
                case TRANSFERRED:
				case UNAVAIL:
				case STORAGE:
				case APPROACH:
					break;

				case ACTIVE:
					if (slot->ship && slot->ship->GetFlightPhase() == EOPSMode::APPROACH)
						slot->state = APPROACH;
					break;

                case MAINT:
                    slot->time = FMath::Max(0.0, slot->time - seconds);
                    if (slot->time <= 0 && !slot->ship) slot->state = STORAGE;
                    break;

				case PREP:
					if (slot->time > 0) {
						slot->time -= seconds;
					}
					else {
						slot->time = 0;
						FinishPrep(slot);
					}
					break;

				case ALERT:
					if (slot->time > 0) {
						slot->time -= seconds;
					}
					else if (slot->deck) {
						slot->time = 0;

						// if package has specific objective, launch as soon as possible:
						if (!slot->alert_hold)
							slot->deck->Launch(slot->slot);

						switch (slot->deck->State(slot->slot)) {
						case FlightDeck::READY:    slot->state = ALERT;    break;
						case FlightDeck::QUEUED:   slot->state = QUEUED;   break;
						case FlightDeck::LOCKED:   slot->state = LOCKED;   break;
						case FlightDeck::LAUNCH:   slot->state = LAUNCH;   break;
						default:                   slot->state = STORAGE;  break;
						}
					}
					break;

				case QUEUED:
				case LOCKED:
					if (slot->deck) {
						switch (slot->deck->State(slot->slot)) {
						case FlightDeck::READY:    slot->state = ALERT;    break;
						case FlightDeck::QUEUED:   slot->state = QUEUED;   break;
						case FlightDeck::LOCKED:   slot->state = LOCKED;   break;
						case FlightDeck::LAUNCH:   slot->state = LAUNCH;   break;
						default:                   slot->state = STORAGE;  break;
						}

						slot->time = slot->deck->TimeRemaining(slot->slot);
					}
					break;

				case LAUNCH:
					if (slot->deck) {
						slot->time = slot->deck->TimeRemaining(slot->slot);

						if (slot->ship && slot->ship->GetFlightPhase() > EOPSMode::LAUNCH) {
							slot->state = ACTIVE;
							slot->time = 0;
						}
					}
					break;

				case RECOVERY:
					break;
				}
			}
		}
	}
}

// +--------------------------------------------------------------------+

namespace
{
CombatUnit* FleetSquadronUnit(CombatGroup* Group,const ShipDesign* Design)
{
 if(!Group || !Design)return nullptr;
 CombatUnit* Found=nullptr;
 for(int32 I=0;I<Group->GetUnits().size();++I)
     if(auto* Unit=Group->GetUnits()[I];Unit && Unit->GetDesignName()==Design->name)
     {if(Found)return nullptr;Found=Unit;}
 return Found;
}
}
bool
Hangar::FinishPrep(HangarSlot* slot)
{
    if (!slot || !slot->deck || !slot->design || !ship ||
        !ship->GetRegion() || slot->deck->GetCarrier() != ship ||
        !slot->deck->IsLaunchDeck())
    {
        UE_LOG(LogTemp, Warning, TEXT("[CarrierLaunch] FinishPrep rejected invalid carrier/deck/design/region"));
        return false;
    }

    Sim* sim = Sim::GetSim();
    if (!sim)
    {
        UE_LOG(LogTemp, Warning, TEXT("[CarrierLaunch] FinishPrep: simulation unavailable"));
        return false;
    }

    if (slot->deck->SpaceLeft(slot->design->type)) {
        if (!slot->ship) {
		Text ship_name = slot->squadron;

        // FlightDeck::Orient supplies the carrier-relative deck mount in live
        // simulation coordinates. Sim::CreateShip expects mission/map space
        // and converts with OtherHand() exactly once.
        slot->deck->Orient(ship);
        const FVector DeckMountSim = slot->deck->GetMountLocation();
        const FVector InitialSpawnMap = OtherHand(DeckMountSim);
        UE_LOG(LogTemp, Log,
            TEXT("[CarrierDeckPosition][Create] Carrier='%hs' Deck='%hs' DeckMountSim=%s SpawnMap=%s"),
            ship->GetName(), slot->deck->GetName(),
            *DeckMountSim.ToString(), *InitialSpawnMap.ToString());

        FGuid FleetHull;
        auto* Story=Campaign::GetCampaign();auto* Unit=FleetSquadronUnit(slot->group,slot->design);
        if(!Unit && slot->package)Unit=slot->package->GetCombatUnit();
        const bool FleetBound=Story && sim->GetMission() && Story->OwnsMission(sim->GetMission()) && Unit;
        if(FleetBound){FleetHull=FCampaignFleet::ResolveSlot(*Story,Unit,slot->fleet_index);if(!FleetHull.IsValid()){slot->state=STORAGE;return false;}}
		slot->ship = sim->CreateShip(ship_name, "",
			(ShipDesign*)slot->design,
			ship->GetRegion()->GetName(),
			InitialSpawnMap,
			slot->package ? slot->package->GetIFF() : slot->iff,
			ship->GetCommandAILevel(),
			slot->loadout,FleetHull);

		if (!slot->ship) return false;
        if (auto* Tank = slot->ship->GetPrimaryFuelSource(); Tank && slot->StoredFuelPercent.IsSet())
            Tank->SetCapacity(slot->StoredFuelPercent.GetValue());
		Observe(slot->ship);

		if (slot->package) {
			slot->package->SetCommander(ship->GetElement());
			slot->package->AddShip(slot->ship);

			if (slot->group) {
				slot->package->SetCombatGroup(slot->group);
				slot->package->SetCombatUnit(slot->group->GetNextUnit());
			}

			char name[64];
			sprintf_s(name, "%s %d",
				(const char*)slot->package->GetName(),
				slot->ship->GetElementIndex());
			slot->ship->SetName(name);
            if(FleetBound)FCampaignFleet::Apply(*Story,*slot->ship);
		}

        }

		slot->slot = -1;  // take first available slot
		if (slot->deck->Spot(slot->ship, slot->slot)) {
            UE_LOG(LogTemp, Log,
                TEXT("[CarrierDeckPosition][Spotted] Carrier='%hs' Deck='%hs' Fighter='%hs' Slot=%d FighterSim=%s DeckMountSim=%s"),
                ship->GetName(), slot->deck->GetName(), slot->ship->GetName(), slot->slot,
                *slot->ship->GetLocation().ToString(), *slot->deck->GetMountLocation().ToString());
            slot->state = ALERT;
            // Includes ships whose prep waits for a free deck spot.
            if (slot->package && slot->package->GetPlayer()==slot->ship->GetElementIndex() && slot->ship->GetRegion())
                slot->ship->GetRegion()->SetPlayerShip(slot->ship);
            return true;
		}

		UE_LOG(LogTemp, Warning,
			TEXT("Could not spot alert ship - carrier: '%hs' ship '%hs'"),
			ship->GetName(), slot->ship ? slot->ship->GetName() : "NULL");
	}

	return false;
}

// +--------------------------------------------------------------------+

bool
Hangar::Update(SimObject* obj)
{
	bool found = false;

	for (int n = 0; !found && n < nsquadrons; n++) {
		if (squadrons[n] && nslots[n] > 0) {
			for (int i = 0; !found && i < nslots[n]; i++) {
				HangarSlot* slot = &squadrons[n][i];

				if (slot->ship == obj) {
					// was ship destroyed in combat,
					// or did it just dock here?
                    // The recovered runtime object is retired by SimRegion::DockShips.
                    // Keep maintenance inventory/time, but never reuse its destroyed pointer.
                    if (slot->state == MAINT) {
                        slot->ship = nullptr;
                        slot->deck = nullptr;
                        slot->slot = -1;
                    }
                    else {
						slot->state = UNAVAIL;
						slot->ship = 0;
						slot->deck = 0;
						slot->time = 0;
						slot->package = 0;
					}

					found = true;
				}
			}
		}
	}

	return SimObserver::Update(obj);
}

const char*
Hangar::GetObserverName() const
{
	static char name[64];
	if (ship)
		sprintf_s(name, "Hangar(%s)", ship->GetName());
	else
		sprintf_s(name, "Hangar");
	return name;
}

// +--------------------------------------------------------------------+

bool
Hangar::CreateSquadron(Text squadron, CombatGroup* group,
	const ShipDesign* design, int count, int iff,
	int* def_load, int maint_count, int dead_count)
{
    if (nsquadrons < MAX_SQUADRONS && count > 0 && design)
    {
        // A malformed .def must never walk below the beginning of the slots.
        dead_count = FMath::Clamp(dead_count, 0, count);
        maint_count = FMath::Clamp(maint_count, 0, count - dead_count);
        HangarSlot* s = new HangarSlot[count];

		for (int i = 0; i < count; i++) {
			s[i].squadron = squadron;
            s[i].fleet_index=i;
			s[i].group = group;
			s[i].design = design;
			s[i].iff = iff;

			if (def_load)
				FMemory::Memcpy(s[i].loadout, def_load, sizeof(s[i].loadout));
		}

		squadrons[nsquadrons] = s;
		nslots[nsquadrons] = count;
		names[nsquadrons] = squadron;

		int i = count - 1;
		while (dead_count-- > 0)
			s[i--].state = UNAVAIL;

		while (maint_count-- > 0) {
			s[i].state = MAINT;
			// was: 600 + rand()/15
			s[i--].time = 600.0 + (double)FMath::RandRange(0, 2184); // approx range of rand()/15
		}

        if(auto* Story=Campaign::GetCampaign())if(auto* Unit=FleetSquadronUnit(group,design))
        {
            FCampaignFleet::Prepare(*Story);
            const auto& Fleet=Story->GetPersistentFleet();const auto* Slots=Fleet.Units.Find(FCampaignFleet::UnitKey(*Unit));
            if(Slots)for(int32 Index=0;Index<count && Index<Slots->HullIds.Num();++Index)
                if(const auto* Row=Fleet.Hulls.Find(Slots->HullIds[Index]))
                {s[Index].state=Row->bDestroyed?UNAVAIL:(FCampaignFleet::CanMove(*Row)?STORAGE:MAINT);s[Index].time=0;}
        }
		nsquadrons++;
        RefreshCampaignFleet();
		return true;
	}

	return false;
}

bool
Hangar::GotoActiveFlight(int squadron, int slot_index, SimElement* elem, int* loadout)
{

	if (elem && squadron < nsquadrons && slot_index < nslots[squadron]) {
		HangarSlot* slot = &(squadrons[squadron][slot_index]);

		if (slot->state == STORAGE) {
			slot->deck = 0;
			slot->state = ACTIVE;
			slot->time = 0;
			slot->package = elem;
			slot->alert_hold = false;

			if (loadout)
				FMemory::Memcpy(slot->loadout, loadout, sizeof(slot->loadout));

			Sim* sim = Sim::GetSim();

			Text ship_name = slot->squadron;

			// was: ship->Location() + RandomPoint()
			// Replace with a small random spawn offset in world space:
			const double RandX = (double)FMath::RandRange(-1000, 1000);
			const double RandY = (double)FMath::RandRange(-1000, 1000);
			const double RandZ = (double)FMath::RandRange(-1000, 1000);
			FVector spawn = ship->GetLocation() + FVector(RandX, RandY, RandZ);

	        FGuid FleetHull;
        auto* Story=Campaign::GetCampaign();auto* Unit=FleetSquadronUnit(slot->group,slot->design);
        if(!Unit && slot->package)Unit=slot->package->GetCombatUnit();
        const bool FleetBound=Story && sim->GetMission() && Story->OwnsMission(sim->GetMission()) && Unit;
        if(FleetBound){FleetHull=FCampaignFleet::ResolveSlot(*Story,Unit,slot->fleet_index);if(!FleetHull.IsValid()){slot->state=STORAGE;return false;}}
		slot->ship = sim->CreateShip(ship_name, "",
				(ShipDesign*)slot->design,
				ship->GetRegion()->GetName(),
				spawn,
				elem->GetIFF(),
				ship->GetCommandAILevel(),
				slot->loadout,FleetHull);

			if (slot->ship) {
				Observe(slot->ship);

				elem->SetCommander(ship->GetElement());
				elem->AddShip(slot->ship);

				if (slot->group) {
					elem->SetCombatGroup(slot->group);
					elem->SetCombatUnit(slot->group->GetNextUnit());
				}

				char name[64];
				sprintf_s(name, "%s %d",
					(const char*)elem->GetName(),
					slot->ship->GetElementIndex());

				slot->ship->SetName(name);
            if(FleetBound)FCampaignFleet::Apply(*Story,*slot->ship);
                if(elem->GetPlayer()!=slot->ship->GetElementIndex())OrdnanceMagazine::ReplenishAI(*ship,*slot->ship);
			}

			return true;
		}
	}

	return false;
}

bool
Hangar::GotoAlert(int squadron, int slot, FlightDeck* d, SimElement* elem, int* loadout, bool pkg, bool expedite)
{

    if (squadron >= 0 && squadron < nsquadrons &&
        slot >= 0 && slot < nslots[squadron] && squadrons[squadron] &&
        d && ship && d->GetCarrier() == ship && d->IsLaunchDeck())
    {
        HangarSlot* s = &(squadrons[squadron][slot]);

        if (s->state == STORAGE && s->design) {
			s->deck = d;
			s->state = PREP;
			s->time = expedite ? 3 : s->design->prep_time;
			s->package = elem;
			s->alert_hold = !pkg;

			if (loadout)
				FMemory::Memcpy(s->loadout, loadout, sizeof(s->loadout));

			if (expedite)
				FinishPrep(s);

			return true;
		}
	}

	return false;
}

bool
Hangar::Launch(int squadron, int slot)
{
    if (squadron >= 0 && squadron < nsquadrons &&
        slot >= 0 && slot < nslots[squadron] && squadrons[squadron])
    {
        HangarSlot* s = &(squadrons[squadron][slot]);

        if (s->state == ALERT && s->deck && s->ship &&
            s->deck->IsLaunchDeck() && s->deck->GetCarrier() == ship)
			return s->deck->Launch(s->slot);
	}

	return false;
}

bool
Hangar::StandDown(int squadron, int slot)
{
	if (squadron < nsquadrons && slot < nslots[squadron]) {
		HangarSlot* s = &(squadrons[squadron][slot]);

		SimElement* package = 0;
		bool     clear_slot = false;

		if (s->state == ALERT && s->deck) {
			if (s->deck->Clear(s->slot)) {
				if (s->ship) {
					Sim* sim = Sim::GetSim();

					if (s->package) {
						package = s->package;
						package->DelShip(s->ship);
					}

					if(ship)OrdnanceMagazine::ReturnAI(*ship,*s->ship);
                    if (const auto* Tank = s->ship->GetPrimaryFuelSource()) s->StoredFuelPercent = Tank->GetCapacity();
                    sim->DestroyShip(s->ship);
				}

				clear_slot = true;
			}
		}

		else if (s->state == PREP) {
			clear_slot = true;
			package = s->package;
		}

		if (clear_slot) {
			s->state = STORAGE;
			s->deck = 0;
			s->slot = 0;
			s->ship = 0;
			s->package = 0;

			if (package) {
				int npkg = 0;
                // A flight can span aircraft types and therefore multiple squadrons.
                // Standing one down must not delete the element still used by another.
                for (int Group = 0; Group < nsquadrons; ++Group)
                    for (int Index = 0; Index < nslots[Group]; ++Index)
                        if (squadrons[Group][Index].package == package) ++npkg;

				if (npkg == 0) {
					Sim::GetSim()->DestroyElement(package);
				}
			}

			return true;
		}
	}

	return false;
}

// +--------------------------------------------------------------------+

bool
Hangar::CanStow(Ship* incoming)
{
	int squadron = -1;
	int slot = -1;

	if (FindSlot(incoming, squadron, slot))
		return true;

	return false;
}

// +--------------------------------------------------------------------+

bool
Hangar::Stow(Ship* incoming)
{
	int squadron = -1;
	int slot = -1;

    if (!incoming || !incoming->Design() || incoming->Design()->integrity <= 0) return false;
    if (FindSlot(incoming, squadron, slot) && squadron >= 0 && squadron < nsquadrons &&
        slot >= 0 && slot < nslots[squadron] && squadrons[squadron]) {
        HangarSlot* s = &(squadrons[squadron][slot]);
        if (s->state == MAINT && s->ship == incoming) return true;
        s->ship = incoming;
        Observe(incoming);
        s->deck = nullptr;
        s->slot = -1;
        s->state = MAINT;
		s->design = incoming->Design();
		s->time = 2400;
        s->package = nullptr;
        s->alert_hold = false;
        if (const auto* Tank = incoming->GetPrimaryFuelSource()) s->StoredFuelPercent = Tank->GetCapacity();
        // Keep the selected loadout for the next airframe preparation.
        if (const int* CurrentLoadout = incoming->GetLoadout()) {
            const int Count = FMath::Min(16, incoming->Design()->hardpoints.size());
            for (int Index=0; Index<Count; ++Index) s->loadout[Index] = CurrentLoadout[Index];
        }

		// extra maintenance time?
		if (incoming->GetIntegrity() < incoming->Design()->integrity) {
			double damage = 100 * ((double)incoming->Design()->integrity - (double)incoming->GetIntegrity()) /
				(double)incoming->Design()->integrity;

			if (damage < 10)   s->time *= 1.2;
			else if (damage < 25)   s->time *= 2;
			else if (damage < 50)   s->time *= 4;
			else                    s->time *= 10;
		}

		return true;
	}

	return false;
}

bool
Hangar::FindSlot(Ship* test, int& squadron, int& slot, int desired_state)
{
	if (test) {
		// if test is already inbound to this carrier,
		// keep the inbound squadron and slot selections:
		if (desired_state == UNAVAIL && test->GetInbound()) {
			InboundSlot* inbound = test->GetInbound();
			FlightDeck* deck = inbound->GetDeck();

			if (deck && deck->GetCarrier() == ship && deck->IsPowerOn()) {
				squadron = inbound->Squadron();
				slot = inbound->Index();
				return true;
			}
		}

		int avail_squadron = -1;
		int avail_slot = -1;

		for (int i = 0; i < nsquadrons; i++) {
			if (squadron < 0 || squadron == i) {
				for (int j = 0; j < nslots[i]; j++) {
					HangarSlot* s = &(squadrons[i][j]);
					if (s->ship == test) {
						squadron = i;
						slot = j;
						return true;
					}

					else if (avail_slot < 0 && s->ship == 0) {
						if ((desired_state > STORAGE && s->state == STORAGE) ||
							(desired_state < STORAGE && s->state == UNAVAIL)) {
							avail_squadron = i;
							avail_slot = j;
						}
					}
				}
			}
		}

		if (avail_squadron >= 0 && avail_slot >= 0) {
			squadron = avail_squadron;
			slot = avail_slot;

			if (desired_state > STORAGE) {
				HangarSlot* s = &(squadrons[squadron][slot]);

				s->ship = test;
				s->design = test->Design();
				s->state = desired_state;
				s->deck = 0;
				s->slot = 0;
				s->package = test->GetElement();
				s->time = 0;

				Observe(s->ship);
			}

			return true;
		}
	}

	return false;
}

bool
Hangar::FindSquadronAndSlot(Ship* test, int& squadron, int& slot)
{
	if (test) {
		for (int i = 0; i < nsquadrons; i++) {
			if (squadron < 0 || squadron == i) {
				for (int j = 0; j < nslots[i]; j++) {
					HangarSlot* s = &(squadrons[i][j]);
					if (s->ship == test) {
						squadron = i;
						slot = j;
						return true;
					}
				}
			}
		}
	}

	return false;
}

bool
Hangar::FindAvailSlot(const ShipDesign* design, int& squadron, int& slot)
{
	if (design) {
		for (int i = 0; i < nsquadrons; i++) {
			if (nslots[i] > 0 && squadrons[i]->design == design) {
				for (int j = 0; j < nslots[i]; j++) {
					HangarSlot* s = &(squadrons[i][j]);

					if (s->state == STORAGE) {
						squadron = i;
						slot = j;
						return true;
					}
				}
			}
		}
	}

	return false;
}

bool
Hangar::Ready(int squadron, int slot, FlightDeck* d)
{
	if (squadron < 0 || squadron >= nsquadrons || slot < 0 || slot >= nslots[squadron] || !d)
		return false;

	HangarSlot* s = &(squadrons[squadron][slot]);

	s->time = 3;   // 5;
	s->deck = d;
	s->slot = -1;  // take first available slot

	if (d->Spot(s->ship, s->slot)) {
		s->state = ALERT;
		s->alert_hold = false;
		return true;
	}

	return false;
}

// +--------------------------------------------------------------------+

Text
Hangar::SquadronName(int n) const
{
	if (n >= 0 && n < nsquadrons)
		return names[n];

	return "Unknown";
}

int
Hangar::SquadronSize(int n) const
{
	if (n >= 0 && n < nsquadrons)
		return nslots[n];

	return 0;
}

int
Hangar::SquadronIFF(int n) const
{
	if (n >= 0 && n < nsquadrons)
		return squadrons[n]->iff;

	return 0;
}

const ShipDesign*
Hangar::SquadronDesign(int n) const
{
	if (n >= 0 && n < nsquadrons && nslots[n])
		return squadrons[n]->design;

	return 0;
}

const HangarSlot*
Hangar::GetSlot(int i, int j) const
{
	if (i >= 0 && i < nsquadrons)
		if (j >= 0 && j < nslots[i])
			return squadrons[i] + j;

	return 0;
}

// +--------------------------------------------------------------------+

Ship*
Hangar::GetShip(const HangarSlot* s) const
{
	if (s) return s->ship;
	return 0;
}

const ShipDesign*
Hangar::GetDesign(const HangarSlot* s) const
{
	if (s) return s->design;
	return 0;
}

FlightDeck*
Hangar::GetFlightDeck(const HangarSlot* s) const
{
	if (s) return s->deck;
	return 0;
}

int
Hangar::GetFlightDeckSlot(const HangarSlot* s) const
{
	if (s) return s->slot;
	return 0;
}

int
Hangar::GetState(const HangarSlot* s) const
{
	if (s) return s->state;
	return 0;
}

bool
Hangar::IsParked(const HangarSlot* s) const
{
    // A stored airframe lives in the hangar's inventory. Once the sim
    // materializes it for the flight deck, that Ship owns the presentation.
    return s && s->design && !s->ship &&
        (s->state == STORAGE || s->state == PREP || s->state == MAINT);
}

double
Hangar::TimeRemaining(const HangarSlot* s) const
{
	if (s) return s->time;
	return 0;
}

SimElement*
Hangar::GetPackageElement(const HangarSlot* s) const
{
	if (s) return s->package;
	return 0;
}

const int*
Hangar::GetLoadout(const HangarSlot* s) const
{
	if (s) return s->loadout;
	return 0;
}

Text
Hangar::StatusName(const HangarSlot* s) const
{
	switch (s->state) {
	default:
    case TRANSFERRED: return "Transferred";
	case UNAVAIL:     return "Unavailable";
	case MAINT:       return "Maintenance";
	case STORAGE:     return "Storage";
	case PREP:        return "Preparation";
	case ALERT:       return "Alert";
	case QUEUED: {
		Text state = "Queued";
		char seq[8];
		sprintf_s(seq, " %d", s->deck->Sequence(s->slot));
		return state + seq;
	}
	case LOCKED:      return "Locked";
	case LAUNCH:      return "Launch";
	case ACTIVE:      return "Active";
	case APPROACH:    return "Approach";
	case RECOVERY:    return "Recovery";
	}
}

// +--------------------------------------------------------------------+

int
Hangar::PreflightQueue(FlightDeck* d) const
{
	int result = 0;

	for (int n = 0; n < nsquadrons; n++) {
		if (squadrons[n] && nslots[n] > 0) {
			for (int i = 0; i < nslots[n]; i++) {
				HangarSlot* slot = &squadrons[n][i];

				if (slot->deck == d)
					result++;
			}
		}
	}

	return result;
}

// +--------------------------------------------------------------------+

int
Hangar::NumShipsReady(int n) const
{
	int result = 0;

	if (n >= 0 && n < nsquadrons && squadrons[n] && nslots[n] > 0) {
		for (int i = 0; i < nslots[n]; i++) {
			HangarSlot* slot = &squadrons[n][i];

			if (slot->state == STORAGE)
				result++;
		}
	}

	return result;
}

int
Hangar::NumShipsMaint(int n) const
{
	int result = 0;

	if (n >= 0 && n < nsquadrons && squadrons[n] && nslots[n] > 0) {
		for (int i = 0; i < nslots[n]; i++) {
			HangarSlot* slot = &squadrons[n][i];

			if (slot->state == MAINT)
				result++;
		}
	}

	return result;
}

int
Hangar::NumShipsDead(int n) const
{
	int result = 0;

	if (n >= 0 && n < nsquadrons && squadrons[n] && nslots[n] > 0) {
		for (int i = 0; i < nslots[n]; i++) {
			HangarSlot* slot = &squadrons[n][i];

			if (slot->state == UNAVAIL)
				result++;
		}
	}

	return result;
}

int
Hangar::NumSlotsEmpty() const
{
	int result = 0;

	for (int n = 0; n < nsquadrons; n++) {
		if (squadrons[n] && nslots[n] > 0) {
			for (int i = 0; i < nslots[n]; i++) {
				HangarSlot* slot = &squadrons[n][i];

				if (slot->state == UNAVAIL)
					result++;
			}
		}
	}

	return result;
}

int
Hangar::GetActiveElements(List<SimElement>& active_list)
{
	active_list.clear();

	for (int n = 0; n < nsquadrons; n++) {
		if (squadrons[n] && nslots[n] > 0) {
			for (int i = 0; i < nslots[n]; i++) {
				HangarSlot* slot = &squadrons[n][i];

				if (slot->package != 0 && !active_list.contains(slot->package))
					active_list.append(slot->package);
			}
		}
	}

	return active_list.size();
}

// +--------------------------------------------------------------------+

DWORD
Hangar::GetLastPatrolLaunch() const
{
	return last_patrol_launch;
}

void
Hangar::SetLastPatrolLaunch(DWORD t)
{
	last_patrol_launch = t;
}

// +--------------------------------------------------------------------+

void
Hangar::SetAllIFF(int iff)
{
	for (int n = 0; n < nsquadrons; n++) {
		if (squadrons[n] && nslots[n] > 0) {
			for (int i = 0; i < nslots[n]; i++) {
				HangarSlot* slot = &squadrons[n][i];

				if (slot->ship)
					slot->ship->SetIFF(iff);
			}
		}
	}
}

// Transfer only unused reserve hulls. Assigned, launching and damaged craft stay with the squadron.
bool Hangar::TransferStoredReserve(int squadron,int index,bool restore)
{
    if(squadron<0 || squadron>=nsquadrons || index<0 || index>=nslots[squadron])return false;
    auto& Slot=squadrons[squadron][index];
    if(Slot.ship || Slot.package || Slot.deck || Slot.state!=(restore?TRANSFERRED:STORAGE))return false;
    Slot.state=restore?STORAGE:TRANSFERRED;return true;
}

bool Hangar::RestagePlayer(Ship* Craft)
{
    if(!Craft || !ship || Craft->GetCarrier()!=ship || Craft->GetFlightPhase()!=EOPSMode::DOCKED) return false;
    int SquadronIndex=-1,Index=-1;
    if(!FindSquadronAndSlot(Craft,SquadronIndex,Index)) return false;
    auto& Slot=squadrons[SquadronIndex][Index];
    for(int I=0;I<ship->NumFlightDecks();++I)
    {
        auto* Deck=ship->GetFlightDeck(I);int Spot=-1;
        if(!Deck || !Deck->IsLaunchDeck() || !Deck->Spot(Craft,Spot)) continue;
        Slot.deck=Deck;Slot.slot=Spot;Slot.ship=Craft;Slot.design=Craft->Design();
        Slot.state=ALERT;Slot.time=3;Slot.alert_hold=true;
        Craft->SetFlightPhase(EOPSMode::ALERT);return true;
    }
    return false;
}

void Hangar::RefreshCampaignFleet()
{
 auto* Story=Campaign::GetCampaign();auto* Simulation=Sim::GetSim();
 if(!ship || !Story || !Simulation || !Simulation->HasSimulationAuthority())return;
 const auto& Fleet=Story->GetPersistentFleet();if(!Fleet.Hulls.Contains(ship->GetHullId()))return;
 TMap<FString,const FCampaignFleetHull*> Slots;TSet<FString> Ambiguous;
 for(const auto& Pair:Fleet.Units)for(const auto Id:Pair.Value.HullIds)
  if(const auto* Hull=Fleet.Hulls.Find(Id))
  {
   const FString Key=Hull->Assignment.ToUpper()+TEXT("/")+Hull->Design.ToString().ToUpper()+TEXT("/")+FString::FromInt(Hull->Slot);
   if(Slots.Contains(Key))Ambiguous.Add(Key);else Slots.Add(Key,Hull);
  }
 for(int32 SquadronIndex=0;SquadronIndex<nsquadrons;++SquadronIndex)for(int32 Index=0;Index<nslots[SquadronIndex];++Index)
 {
  auto& Slot=squadrons[SquadronIndex][Index];if(!Slot.design)continue;
  const FString Key=FString(UTF8_TO_TCHAR(Slot.squadron.data())).ToUpper()+TEXT("/")+FString(UTF8_TO_TCHAR(Slot.design->name)).ToUpper()+TEXT("/")+FString::FromInt(Index);
  if(Ambiguous.Contains(Key))continue;const auto* Found=Slots.Find(Key);if(!Found)continue;const auto& Hull=**Found;
  Slot.fleet_hull=Hull.HullId;if(Slot.ship)continue;
  const auto* Stock=Simulation->ReadEconomy().SerializedHulls.Find(Hull.HullId);
  if(Hull.bDestroyed)Slot.state=UNAVAIL;
  else if(Hull.bTransferred||(Stock&&(Stock->ReservedBy.IsValid()||Stock->SoldReceipt.IsValid())))Slot.state=TRANSFERRED;
  else if(!FCampaignFleet::CanMove(Hull)){Slot.state=MAINT;Slot.time=0;}
  else if(Slot.state==UNAVAIL || Slot.state==TRANSFERRED)Slot.state=STORAGE;
 }
}
