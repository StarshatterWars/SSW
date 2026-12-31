/*  Project STARSHATTER WARS
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios LLC

	SUBSYSTEM:    Stars.exe
	FILE:         FlightDeck.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Everything needed to launch and recover space craft...
*/

#include "FlightDeck.h"
#include "MentorCircuit.h"
#include "TrainingCarrier.h"
#include "RadioView.h"
#include "SurfaceFlight.h"
#include "Terrain.h"
#include "../Mission/AirfieldOperations.h"
#include "Algo/AnyOf.h"
#include "OrdnanceMagazine.h"
#include "ShipRefueling.h"
#include "Power.h"
#include "OrionShipActor.h"
#include "JanekStationShipActor.h"
#include "OrionTransferShutter.h"

#include "Math/Vector.h"
#include "Logging/LogMacros.h"

#include "Ship.h"
#include "ShipManager.h"
#include "ShipDesign.h"
#include "SimElement.h"
#include "Mission.h"
#include "MissionEvent.h"
#include "Drive.h"
#include "Sim.h"
#include "Instruction.h"
#include "Hoop.h"
#include "LandingGear.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "SimEvent.h"
#include "AudioConfig.h"
#include "CameraManager.h"
#include "Combatant.h"
#include "CombatGroup.h"
#include "CombatUnit.h"

#include "Game.h"
#include "Solid.h"
#include "SimLight.h"
#include "Sound.h"
#include "AudioRouting.h"
#include "GameStructs.h"

DEFINE_LOG_CATEGORY_STATIC(LogFlightDeck, Log, All);

static TStrongObjectPtr<USoundBase> TireSound;
static TStrongObjectPtr<USoundBase> CatapultSound;

static void PlayCatapultSound(const Ship& Pilot, long Volume)
{
    const auto* Actor = Pilot.GetNativePresentation();
    const float UnitsPerMetre = Actor ? static_cast<float>(Actor->GetPresentationUnitsPerMeter()) : 1.f;
    SSWAudioRouting::PlaySpatial(USound::GetWorldFromContext(), CatapultSound.Get(),
        Actor ? Actor->GetActorLocation() : Pilot.GetLocation(), EStarshatterAudioChannel::Effects,
        SSWAudioRouting::VolumeMultiplier(Volume), 200.f * UnitsPerMetre, 500.f * UnitsPerMetre);
}


namespace
{
    constexpr double OrionTransferSeconds = 10.0;
    constexpr double SharedBayDockingSeconds = 5.0;

    // Simulation spot coordinates come from the legacy definition. Visual bay
    // alignment belongs to carrier presentation, never an invented physics offset.
    FVector GetLaunchDeckPresentationOffset(const FlightDeck*, const Ship*)
    {
        return FVector::ZeroVector;
    }

}

// +======================================================================+

class FlightDeckSlot
{
public:
	FlightDeckSlot() : ship(0), state(0), sequence(0), time(0), clearance(0.0), filter(0xf) {}
	int operator == (const FlightDeckSlot& that) const { return this == &that; }

	Ship* ship;
	FVector           spot_rel;
	FVector           spot_loc;

	int               state;
	int               sequence;
	double            time;
    double            transfer_elapsed = 0.0;
    FVector           recovery_start = FVector::ZeroVector;
    FVector           recovery_heading = FVector::ForwardVector;
    bool              recovery_transfer = false;
    bool              taxi_home = false;
    bool              mentor_roll = false;
    MentorCircuit::Action maneuver = MentorCircuit::Action::Park;
	double            clearance;
	DWORD             filter;
};

// +======================================================================+

InboundSlot::InboundSlot(Ship* s, FlightDeck* d, int squad, int index)
	: ship(s), deck(d), squadron(squad), slot(index), cleared(0), final(0), approach(0)
{
	if (ship)
		Observe(ship);

	if (deck && deck->GetCarrier())
		Observe((SimObject*)deck->GetCarrier());
}

int InboundSlot::operator < (const InboundSlot& that) const
{
	double dthis = 0.0;
	double dthat = 0.0;

	if (ship == that.ship)
		return 0;

	// Cleared slots sort ahead of non-cleared slots:
	if (cleared && !that.cleared)
		return 1;

	if (!cleared && that.cleared)
		return 0;

	// Distance-to-deck sort as secondary key:
	if (ship && deck && that.ship)
	{
		const FVector DeckLoc = deck->GetMountLocation();
		dthis = (ship->GetLocation() - DeckLoc).Size();
		dthat = (that.ship->GetLocation() - DeckLoc).Size();
	}

	// Prioritize emergencies only once they are within the clearance envelope.
	const bool bThisEmergency = ship && deck && dthis < 35e3 &&
		(ship->GetFuelLevel() <= 20 || ship->GetHullStrength() <= 40);
	const bool bOtherEmergency = that.ship && deck && dthat < 35e3 &&
		(that.ship->GetFuelLevel() <= 20 || that.ship->GetHullStrength() <= 40);
	if (bThisEmergency != bOtherEmergency)
		return bThisEmergency;

	// Tie-breaker: stable ordering without 32-bit pointer truncation
	if (FMath::IsNearlyEqual(dthis, dthat))
	{
		// Note: std::less is the canonical way to order pointers in C++
		return std::less<const InboundSlot*>()(this, &that) ? 1 : 0;
	}

	return (dthis < dthat) ? 1 : 0;
}


int InboundSlot::operator <= (const InboundSlot& that) const
{
	return !(that < *this);
}


int InboundSlot::operator == (const InboundSlot& that) const
{
	return this == &that;
}

void InboundSlot::Clear(bool c)
{
    if (!ship || cleared == int(c)) return;
    if (!c && bLocalCircuit)
    {
        bLocalCircuit = false;
        offset = FVector::ZeroVector;
    }
    cleared = c;
    if (!c || !deck || !deck->GetCarrier() || !deck->GetCarrier()->IsGroundUnit() ||
        !ship->IsAirborne() || !ship->GetRegion() || final || bLocalCircuit) return;
    const FVector End = deck->EndPoint();
    const FVector Here = ship->GetLocation();
    if (!SurfaceFlight::LocalCircuit(Here, deck->StartPoint(), End)) return;
    Terrain* Ground = ship->GetRegion()->GetTerrain();
    if (!Ground) return;
    const auto [Base,Join] = SurfaceFlight::FPattern::Make(deck->StartPoint(),End,deck->ApproachPoint(1));
    // Keep the authored pattern when terrain obstructs the shorter circuit.
    const auto ClearLeg = [Ground](FVector A, FVector B, bool Landing)
    {
        for (int i=1; i<64; ++i)
        {
            const double T = i/64.;
            const FVector P = FMath::Lerp(A,B,T);
            const double Height = Ground->Height(P.X,P.Z);
            if (!FMath::IsFinite(Height) || P.Y < Height + (Landing ? 150.*(1.-T) : 100.)) return false;
        }
        return true;
    };
    if (!ClearLeg(Here,Base,false) || !ClearLeg(Base,Join,false) || !ClearLeg(Join,End,true)) return;
    UE_LOG(LogFlightDeck,Display,TEXT("Local runway circuit %hs base=%s join=%s threshold=%s"),
        deck->GetCarrier()->GetName(), *Base.ToString(), *Join.ToString(), *End.ToString());
    bLocalCircuit = true;
    approach = 1;
    offset = Base - deck->ApproachPoint(1);
}

bool InboundSlot::RestrictedApproach() const
{
    return cleared && ship && SurfaceFlight::UsesFighterPattern(ship->GetClassification()) &&
        ship->IsAirborne() && deck && deck->GetCarrier() && deck->GetCarrier()->IsGroundUnit() &&
        ship->GetAltitudeMSL() < SurfaceFlight::CeilingMSL &&
        SurfaceFlight::Restricted(ship->GetAltitudeMSL(),ship->IsInCombat());
}

FVector InboundSlot::FinalStart() const
{
    if (!bLocalCircuit) return deck->StartPoint();
    return SurfaceFlight::FPattern::Make(deck->StartPoint(),deck->EndPoint(),deck->ApproachPoint(1)).Join;
}

double InboundSlot::Distance()
{
	if (ship && deck) {
		return (ship->GetLocation() - deck->GetMountLocation()).Size();
	}

	return 1e9;
}

// +----------------------------------------------------------------------+

bool
InboundSlot::Update(SimObject* obj)
{
	if (obj->GetType() == ESimObject::SHIP) {
		Ship* s = (Ship*)obj;

		if (s == ship) {
			ship = 0;
		}

		// Actually, this can't happen.  The flight deck
		// owns the slot.  When the carrier is destroyed,
		// the flight decks and slots are destroyed before
		// the carrier updates the observers.

		// I'm leaving this block in, just in case.

		else if (deck && s == deck->GetCarrier()) {
			ship = 0;
			deck = 0;
		}
	}

	return SimObserver::Update(obj);
}

const char*
InboundSlot::GetObserverName() const
{
	return "InboundSlot";
}

// +======================================================================+

FlightDeck::FlightDeck()
	: 
    SimSystem(SYSTEM_CATEGORY::FLIGHT_DECK, FLIGHT_DECK_LAUNCH, "Flight Deck", 1, 1),
    carrier(0),
    index(0),
    num_slots(0),
    max_ships(0),
    slots(0),
    azimuth(0),
    cycle_time(5),
    num_approach_pts(0),
    num_catsounds(0),
    num_hoops(0),
    hoops(0),
    light(0)
{
	name = "Flight Deck";
	abrv = "FD";
	box = start_rel = end_rel = cam_rel = FVector::ZeroVector;
	start_point = end_point = cam_loc = FVector::ZeroVector;
	for (int i=0; i<NUM_APPROACH_PTS; ++i) approach_rel[i] = approach_point[i] = FVector::ZeroVector;
	for (int i=0; i<2; ++i) runway_rel[i] = runway_point[i] = FVector::ZeroVector;
}

// +----------------------------------------------------------------------+

FlightDeck::FlightDeck(const FlightDeck& s)
	: 
    SimSystem(s),
    carrier(0),
    index(0),
    num_slots(s.num_slots),
    max_ships(s.max_ships),
    slots(0),
    start_rel(s.start_rel),
    end_rel(s.end_rel),
    cam_rel(s.cam_rel),
    azimuth(s.azimuth),
    cycle_time(s.cycle_time),
    num_approach_pts(s.num_approach_pts),
    num_catsounds(0),
    num_hoops(0),
    hoops(0),
    light(0)
{
	Mount(s);
	box = s.box;

	// NOTE: MemDebug allocation removed for Unreal builds
	slots = new FlightDeckSlot[num_slots];
	for (int i = 0; i < num_slots; i++) {
		slots[i].spot_rel = s.slots[i].spot_rel;
		slots[i].filter = s.slots[i].filter;
	}

	for (int i = 0; i < NUM_APPROACH_PTS; i++)
		approach_rel[i] = s.approach_rel[i];

	for (int i = 0; i < 2; i++)
		runway_rel[i] = s.runway_rel[i];

	if (s.light) {
		// NOTE: MemDebug allocation removed for Unreal builds
		light = new SimLight(*s.light);
	}
}

// +--------------------------------------------------------------------+

FlightDeck::~FlightDeck()
{
	if (hoops && num_hoops) {
		for (int i = 0; i < num_hoops; i++) {
			Hoop* h = &hoops[i];
			SimScene* scene = h->GetScene();
			if (scene)
				scene->DelGraphic(h);
		}
	}

	delete[] slots;
	delete[] hoops;

	SIMLIGHT_DESTROY(light);

	recovery_queue.destroy();
}

// +--------------------------------------------------------------------+

void
FlightDeck::Initialize()
{
	static int initialized = 0;
	if (initialized) return;

    TireSound.Reset(SSWAudioRouting::LoadAsset(TEXT("Tires")));
    CatapultSound.Reset(SSWAudioRouting::LoadAsset(TEXT("catapult")));

	initialized = 1;
}

// +--------------------------------------------------------------------+

void
FlightDeck::Close()
{
    TireSound.Reset();
    CatapultSound.Reset();
}

// +--------------------------------------------------------------------+

void
FlightDeck::ExecFrame(double Seconds)
{
    // The legacy carrier owns deck coordinates and the launch queue.
    if (!carrier || !slots || num_slots <= 0 || !FMath::IsFinite(Seconds) || Seconds < 0.0)
        return;

    // Carrier motion changes deck positions every frame. Unreal actors may not
    // have a legacy Solid representation, so use the Ship simulation itself.
    Orient(carrier);
    SimSystem::ExecFrame(Seconds);

	bool bAdvanceQueue = false;

	const long MaxVol = AudioConfig::EfxVolume();
	long Volume = -1000; // keep original behavior

	Sim* SimInst = Sim::GetSim();

	if (Volume > MaxVol)
		Volume = MaxVol;

    AOrionShipActor* Orion = IsLaunchDeck() && !carrier->IsGroundUnit()
        ? Cast<AOrionShipActor>(carrier->GetNativePresentation()) : nullptr;
    // Each Orion launch deck owns one lift. Only its head-of-line fighter can ride it.
    const bool bLaunchRailOccupied = Orion && Algo::AnyOf(MakeArrayView(slots, num_slots),
        [](const FlightDeckSlot& Candidate) { return Candidate.state == LOCKED; });
    auto PlaceOrionTransfer = [&](FlightDeckSlot& InSlot, double Elapsed)
    {
        if (!Orion || !InSlot.ship)
            return false;
        FVector LiftPoint, DoorPoint;
        if (!Orion->UpdateLaunchTransfer(InSlot.spot_rel.X < 0, Elapsed, LiftPoint, DoorPoint))
            return false;

        const Camera& CarrierFrame = carrier->GetCam();
        const auto ToWorld = [&](const FVector& Local)
        {
            return carrier->GetLocation() + CarrierFrame.vpn() * Local.X +
                CarrierFrame.vrt() * Local.Y + CarrierFrame.vup() * Local.Z;
        };
        // LandingGear stores the lowest extended gear point as a signed
        // offset from the fighter origin. Subtract it at every floor point.
        const FVector GearOffset = CarrierFrame.vup() * InSlot.clearance;
        const FVector Threshold = ToWorld(DoorPoint) - GearOffset;
        FVector Position = ToWorld(LiftPoint) - GearOffset;
        if (Elapsed > 6.0)
            Position = FMath::Lerp(Threshold, InSlot.spot_loc - GearOffset,
                FMath::Clamp((Elapsed - 6.0) / (OrionTransferSeconds - 6.0), 0.0, 1.0));
        else if (Elapsed > 3.0)
            Position = FMath::Lerp(Position, Threshold, (Elapsed - 3.0) / 3.0);

        Camera FighterFrame;
        FighterFrame.Clone(CarrierFrame);
        FighterFrame.Yaw(azimuth);
        InSlot.ship->CloneCam(FighterFrame);
        InSlot.ship->MoveTo(Position);
        InSlot.ship->SetVelocity(carrier->GetVelocity());
        return true;
    };

	// update ship status:
	for (int SlotIndex = 0; SlotIndex < num_slots; SlotIndex++)
	{
		FlightDeckSlot* Slot = &slots[SlotIndex];
		Ship* SlotShip = nullptr;

		if (Slot->ship == nullptr)
		{
			Slot->state = CLEAR;
		}
		else
		{
			SlotShip = Slot->ship;
			SlotShip->SetThrottle(0);
		}

        AJanekStationShipActor* Ground = SlotShip && SimInst && SimInst->GetPlayerShip()==SlotShip &&
            IsLaunchDeck() && carrier->IsGroundUnit() ? Cast<AJanekStationShipActor>(carrier->GetNativePresentation()) : nullptr;
        if (SlotShip && (Slot->state==READY || Slot->state==QUEUED) && IsLaunchDeck() &&
            carrier->IsGroundUnit() && AirfieldOperations::Denial(*carrier,SlotShip->GetIFF(),false,false))
            continue;
        if (Ground && Slot->state==READY && Ground->UpdateDeparture(*SlotShip,Slot->spot_loc,Seconds,Slot->clearance))
        {
            Slot->time=0.;
            continue;
        }
        if (Ground && Slot->state==QUEUED && Ground->WaitingForRunway(*SlotShip))
            Ground->FinishDeparture();
        if (SlotShip && IsLaunchDeck() && (Slot->state==READY || Slot->state==QUEUED) &&
            TrainingCarrier::HasThroughDeck(*carrier))
        {
            const double Scale=TrainingCarrier::IsMarakan(*carrier) ? 2. : 1.;
            const double Side=index==0 ? 1. : -1.;
            Slot->transfer_elapsed=Slot->state==READY ? 0. : Slot->transfer_elapsed+Seconds;
            const auto Pose=MentorCircuit::Departure(Slot->transfer_elapsed,Side,Scale);
            const Camera& Basis=carrier->GetCam();
            Camera Frame;
            Frame.Clone(Basis);
            Frame.Yaw(Pose.yaw);
            SlotShip->CloneCam(Frame);
            SlotShip->MoveTo(Slot->spot_loc+Basis.vpn()*(Pose.forward-116.*Scale)+Basis.vrt()*(Pose.right-Side*32.*Scale));
            SlotShip->SetVelocity(carrier->GetVelocity()+Frame.vpn()*Pose.speed);
            Slot->clearance=0.;
            if (!Pose.done) continue;
        }
        switch (Slot->state)
		{
		case CLEAR:
			if (Slot->time > 0)
			{
				Slot->time -= Seconds;
			}
			else if (IsRecoveryDeck())
			{
				GrantClearance();
			}
			break;

		case READY:
		{
			Camera C;
			C.Clone(carrier->GetCam());
			C.Yaw(DepartureAzimuth());

			if (SlotShip && !(SimInst && SimInst->GetPlayerShip() == SlotShip && PlaceOrionTransfer(*Slot, 0.0)))
			{
				const FVector PresentationOffset = GetLaunchDeckPresentationOffset(this, carrier);
				SlotShip->CloneCam(C);
				SlotShip->MoveTo(Slot->spot_loc + PresentationOffset);
				SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);
				SlotShip->SetVelocity(carrier->GetVelocity());
			}

			Slot->time = 0;
		}
		break;

        case QUEUED:
            if (Orion && Slot->sequence == 1 && Slot->time <= 0.0 &&
                Slot->transfer_elapsed < OrionTransferSeconds)
            {
                if (bLaunchRailOccupied) break;
                const double Next = FMath::Min(Slot->transfer_elapsed + Seconds, OrionTransferSeconds);
                if (PlaceOrionTransfer(*Slot, Next))
                {
                    Slot->transfer_elapsed = Next;
                    if (Next < OrionTransferSeconds)
                        break;
                }
            }
			if (Slot->time > 0)
			{
				Camera C;
				C.Clone(carrier->GetCam());
				C.Yaw(DepartureAzimuth());

				Slot->time -= Seconds;

				if (SlotShip)
				{
					const FVector PresentationOffset = GetLaunchDeckPresentationOffset(this, carrier);
					SlotShip->CloneCam(C);
					SlotShip->MoveTo(Slot->spot_loc + PresentationOffset);
					SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);
					SlotShip->SetFlightPhase(EOPSMode::ALERT);
				}
			}

			if (Slot->sequence == 1 && Slot->time <= 0)
			{
				bool bClearForLaunch = true;
				for (int j = 0; j < num_slots; j++)
				{
					if (slots[j].state == LOCKED)
					{
						bClearForLaunch = false;
						break;
					}
				}

				if (bClearForLaunch)
				{
					Slot->sequence = 0;
					Slot->state = LOCKED;
					Slot->time = cycle_time;

					if (SlotShip)
					{
						SlotShip->SetFlightPhase(EOPSMode::LOCKED);
                        if (IsLaunchDeck() && !carrier->IsGroundUnit())
                        {
                            if (auto* OrionCarrier = Cast<AOrionShipActor>(carrier->GetNativePresentation()))
                                OrionCarrier->PlayLaunchBayKlaxon();
                        }
					}

					num_catsounds = 0;
					bAdvanceQueue = true;
				}
			}
			break;

        case LOCKED:
            if (IsSharedShuttleBay() && SlotShip && Slot->time > 0)
            {
                Slot->time -= Seconds;
                Camera Departure;
                Departure.Clone(carrier->GetCam());
                Departure.Yaw(DepartureAzimuth());
                SlotShip->CloneCam(Departure);
                SlotShip->MoveTo(Slot->spot_loc);
                SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);
                SlotShip->SetVelocity(carrier->GetVelocity());
                break;
            }
			if (Slot->time > 0)
			{
				Slot->time -= Seconds;

				if (SlotShip)
				{
					const double Ct4 = cycle_time / 4.0;

					// UE-friendly (but still uses your legacy Matrix/Camera types):
					const double Dx = start_rel.X - Slot->spot_rel.X;
					const double Dy = start_rel.Z - Slot->spot_rel.Z;
					const double Dyaw = atan2(Dx, Dy) - azimuth;

					Camera C;
					C.Clone(carrier->GetCam());
					C.Yaw(azimuth);
					const FVector PresentationOffset = GetLaunchDeckPresentationOffset(this, carrier);
					const FVector ShiftedSpotLoc = Slot->spot_loc + PresentationOffset;
					const FVector ShiftedStartPoint = start_point + PresentationOffset;

					// rotate:
					if (Slot->time > 3 * Ct4)
					{
						const double Step = 1.0 - (Slot->time - 3 * Ct4) / Ct4;

						C.Yaw(Dyaw * Step);
						SlotShip->CloneCam(C);
						SlotShip->MoveTo(ShiftedSpotLoc);
                        SlotShip->SetVelocity(carrier->GetVelocity());
						SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);

						if (carrier->IsGroundUnit())
						{
							SlotShip->SetThrottle(25);
						}
						else if (num_catsounds < 1)
						{
							PlayCatapultSound(*SlotShip, Volume);
							num_catsounds = 1;
						}
					}

					// translate:
					else if (Slot->time > 2 * Ct4)
					{
						const double Step = (Slot->time - 2 * Ct4) / Ct4;

						const FVector Loc =
							ShiftedStartPoint + (ShiftedSpotLoc - ShiftedStartPoint) * (float)Step;

						C.Yaw(Dyaw);
						SlotShip->CloneCam(C);
						SlotShip->MoveTo(Loc);
						SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);

						if (carrier->IsGroundUnit())
						{
							SlotShip->SetThrottle(25);
						}
						else if (num_catsounds < 2)
						{
							PlayCatapultSound(*SlotShip, Volume);
							num_catsounds = 2;
						}
					}

					// rotate:
					else if (Slot->time > Ct4)
					{
						const double Step = (Slot->time - Ct4) / Ct4;

						C.Yaw(Dyaw * Step);
						SlotShip->CloneCam(C);
						SlotShip->MoveTo(ShiftedStartPoint);
						SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);

						if (carrier->IsGroundUnit())
						{
							SlotShip->SetThrottle(25);
						}
						else if (num_catsounds < 3)
						{
							PlayCatapultSound(*SlotShip, Volume);
							num_catsounds = 3;
						}
					}

					// wait:
					else
					{
						SlotShip->SetThrottle(100);
						SlotShip->CloneCam(C);
						SlotShip->MoveTo(ShiftedStartPoint);
						SlotShip->TranslateBy(carrier->GetCam().vup() * Slot->clearance);
					}

                    // The deck owns all pre-launch translation and both turns.
                    SlotShip->SetVelocity(carrier->GetVelocity());
					SlotShip->SetFlightPhase(EOPSMode::LOCKED);
				}
			}
			else
			{
				Slot->state = LAUNCH;
				Slot->time = 0;
			}
			break;

		case LAUNCH:
            if (!SlotShip)
            {
                Slot->state = CLEAR;
                Slot->sequence = 0;
                Slot->time = 0;
                break;
            }
            // A failed launch remains queued for a later frame rather than
            // destroying the aircraft or falsely marking the slot as clear.
            LaunchShip(SlotShip);
			break;

		case DOCKING:
            if (Slot->mentor_roll && SlotShip && !SlotShip->IsDead() && !SlotShip->IsDying())
            {
                const Camera& Basis=carrier->GetCam();
                const double Side=((end_point-carrier->GetLocation()) | Basis.vrt())<0. ? -1. : 1.;
                Slot->transfer_elapsed+=Seconds;
                const double Scale=TrainingCarrier::IsMarakan(*carrier) ? 2. : 1.;
                const auto Pose=MentorCircuit::Sample(Slot->maneuver,Slot->transfer_elapsed,Side,Scale);
                Camera Frame;
                Frame.Clone(Basis);
                Frame.Yaw(Pose.yaw);
                SlotShip->CloneCam(Frame);
                SlotShip->MoveTo(end_point+Basis.vpn()*(Pose.forward+30.*Scale)+Basis.vrt()*(Pose.right-Side*32.*Scale));
                SlotShip->SetVelocity(carrier->GetVelocity()+Frame.vpn()*Pose.speed);
                if (!Pose.done) break;
                if (Slot->maneuver!=MentorCircuit::Action::Park)
                {
                    FlightDeck* Lead=carrier->GetFlightDeck(0);
                    if (Lead) ++Lead->MentorPass;
                    Clear(SlotIndex);
                    // Restore the same training pattern after every relaunch.
                    ListIter<Instruction> Route=SlotShip->GetFlightPlan();
                    while (++Route) Route->SetStatus(INSTRUCTION_STATUS::PENDING);
                    // Use the matching outbound lane for hull clearance and input handback.
                    SlotShip->SetCarrier(carrier,carrier->GetFlightDeck(Side>0 ? 0 : 1));
                    SlotShip->BeginCarrierLaunchClearance();
                    SlotShip->SetFlightPhase(EOPSMode::LAUNCH);
                    SlotShip->SetThrottle(65.);
                    SlotShip->SetAngularVelocity(FVector::ZeroVector);
                    if (auto* Dir=SlotShip->GetDirector(); Dir && Dir->GetType()==ESteerAIType::SHIP)
                        static_cast<ShipManager*>(Dir)->Launch();
                    RadioView::Message(Lead && Lead->MentorPass==1 ? "Round 2 - Fly the pattern. Be ready to wave off." :
                        Lead && Lead->MentorPass==3 ? "Round 3 - Return for a touch-and-go." :
                        "Touch-and-go complete. Return for a full stop and side parking.");
                    break;
                }
                if (SlotShip->GetMainDrive()) SlotShip->GetMainDrive()->SetPowerOff();
                Slot->time=0.;
            }
            if (Slot->taxi_home && SlotShip && !SlotShip->IsDead() && !SlotShip->IsDying())
            {
                auto* Airfield=Cast<AJanekStationShipActor>(carrier->GetNativePresentation());
                if (!Airfield || !IsInGameThread()) break;
                Airfield->UpdateDeparture(*SlotShip,SlotShip->GetLocation(),Seconds,Slot->clearance,true);
                if (!Airfield->IsParkedForRecovery(*SlotShip)) break;
                Slot->time=0.;
                UE_LOG(LogFlightDeck,Display,TEXT("JanekDeparture recovery released after parking"));
            }
			if (SlotShip && !SlotShip->IsAirborne())
			{
				// do arresting gear stuff:
				if (SlotShip->GetFlightModel() == Ship::FM_ARCADE)
					SlotShip->ArcadeStop();

				SlotShip->SetVelocity(carrier->GetVelocity());
			}

            if (SlotShip && (IsSharedShuttleBay() || Slot->recovery_transfer))
            {
                const Camera& Frame = carrier->GetCam();
                const auto ToWorld = [&](const FVector& Local)
                {
                    return carrier->GetLocation() + Frame.vpn() * Local.X
                        + Frame.vrt() * Local.Y + Frame.vup() * Local.Z;
                };
                if (IsSharedShuttleBay())
                {
                    const FVector Stop = Slot->spot_loc + Frame.vup() * Slot->clearance;
                    const double Progress = FMath::Clamp(
                        1.0 - (Slot->time - Seconds) / SharedBayDockingSeconds, 0.0, 1.0);
                    Camera ShuttleFrame;
                    ShuttleFrame.Clone(Frame);
                    ShuttleFrame.Yaw(azimuth + UE_PI * FMath::SmoothStep(0.65, 1.0, Progress));
                    SlotShip->CloneCam(ShuttleFrame);
                    SlotShip->MoveTo(FMath::InterpEaseOut(ToWorld(Slot->recovery_start), Stop, Progress, 2.0));
                }
                else if (Slot->time > 0.0)
                {
                    SlotShip->MoveTo(ToWorld(Slot->recovery_start));
                }
                else if (auto* RecoveryCarrier = Cast<ACarrierActor>(carrier->GetNativePresentation());
                         RecoveryCarrier && RecoveryCarrier->HasRecoveryBay(index) && !SlotShip->IsDying() && !SlotShip->IsDead())
                {
                    constexpr double TaxiSpeed = 12.0;
                    constexpr double ShutterSeconds = OrionTransferShutter::TravelSeconds;
                    // Legacy gear endpoints use model coordinates. The recovery deck
                    // and both taxi anchors are in simulation metres.
                    const double GearHeight = Slot->clearance * SlotShip->Design()->scale;
                    const FVector GearOffset(0, 0, GearHeight);
                    const FVector Hold = RecoveryCarrier->GetRecoveryDoorStop(index) - GearOffset;
                    const FVector Elevator = RecoveryCarrier->GetRecoveryElevatorStop(index) - GearOffset;
                    const FVector TaxiHeading = (Elevator - Hold).GetSafeNormal2D();
                    const FVector EntryHeading = Slot->recovery_heading.IsNearlyZero() ? TaxiHeading : Slot->recovery_heading;
                    const double EntryYaw = FMath::Atan2(EntryHeading.Y, EntryHeading.X);
                    const double TaxiYaw = FMath::Atan2(TaxiHeading.Y, TaxiHeading.X);
                    const double TurnAngle = FMath::FindDeltaAngleRadians(EntryYaw, TaxiYaw);
                    const double TurnSeconds = 1.5 * FMath::Abs(TurnAngle) / FMath::DegreesToRadians(12.0);
                    const double HoldSeconds = FMath::Max3(1.0, TurnSeconds, FVector::Dist(Slot->recovery_start, Hold) / TaxiSpeed);
                    const double RoomStart = HoldSeconds + ShutterSeconds;
                    const double RoomSeconds = FMath::Max(1.0, FVector::Dist(Hold, Elevator) / TaxiSpeed);
                    const double ParkAt = RoomStart + RoomSeconds;
                    Slot->transfer_elapsed += Seconds;
                    const double Now = Slot->transfer_elapsed;

                    const FVector TaxiPosition = Now < HoldSeconds
                        ? FMath::Lerp(Slot->recovery_start, Hold, FMath::SmoothStep(0.0, HoldSeconds, Now))
                        : FMath::Lerp(Hold, Elevator, FMath::SmoothStep(RoomStart, ParkAt, Now));
                    const FVector Position = ToWorld(TaxiPosition);
                    const double Yaw = EntryYaw + TurnAngle * FMath::SmoothStep(0.0, HoldSeconds, Now);
                    const FVector Heading(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0);
                    Camera TaxiFrame;
                    TaxiFrame.LookAt(ToWorld(TaxiPosition + Heading), Position, Frame.vup());
                    SlotShip->CloneCam(TaxiFrame);
                    SlotShip->MoveTo(Position);

                    // Never reset a retracted shutter at the start of the tow.
                    const double Opening = FMath::Clamp((ParkAt + ShutterSeconds - Now) / ShutterSeconds, 0.0, 1.0);
                    RecoveryCarrier->SetRecoveryTransferDoors(index, static_cast<float>(Opening));
                    // Keep the bay-relative shot alive through closure and a
                    // short parked beat. Once the slot clears the hull moves
                    // past a frozen camera, so never delay after releasing it.
                    const double ParkedView = Sim::GetSim() && SlotShip == Sim::GetSim()->GetPlayerShip() ? 2.0 : 0.0;
                    if (Now < ParkAt + ShutterSeconds + ParkedView)
                        break;
                }
            }

			if (Slot->time > 0)
			{
				Slot->time -= Seconds;
			}
			else
			{
                if (SlotShip && IsSharedShuttleBay())
                {
                    for (ListIter<InboundSlot> Inbound = recovery_queue; ++Inbound;)
                    {
                        if (Inbound->GetShip() != SlotShip)
                            continue;
                        if (SlotShip->GetInbound() == Inbound.value())
                            SlotShip->SetInbound(nullptr);
                        delete Inbound.removeItem();
                        break;
                    }
                    SlotShip->SetFlightPhase(EOPSMode::DOCKED);
                    Slot->state = READY;
                    break;
                }
				if (SlotShip)
				{
					SlotShip->SetFlightPhase(EOPSMode::DOCKED);
					SlotShip->Stow();
				}

				Clear(SlotIndex);
			}
			break;

		default:
			break;
		}
	}

	if (bAdvanceQueue)
	{
		for (int i = 0; i < num_slots; i++)
		{
			FlightDeckSlot* Slot = &slots[i];
			if (Slot->state == QUEUED && Slot->sequence > 1)
				Slot->sequence--;
		}
	}
}

bool
FlightDeck::LaunchShip(Ship* slot_ship)
{
    if (!slot_ship || !carrier || !carrier->GetRegion() ||
        !slots || num_slots <= 0)
    {
        UE_LOG(LogFlightDeck, Warning, TEXT("[CarrierLaunch] Rejected: missing ship, carrier, region or deck slots"));
        return false;
    }

    FlightDeckSlot* slot = nullptr;
    Sim* sim = Sim::GetSim();
    if (!sim)
    {
        UE_LOG(LogFlightDeck, Warning, TEXT("[CarrierLaunch] Rejected: simulation unavailable"));
        return false;
    }

    if (slot_ship) {
		for (int i = 0; i < num_slots; i++) {
			if (slots[i].ship == slot_ship)
				slot = &(slots[i]);
		}

        // Never launch a ship not currently occupying this launch deck.
        if (!slot || slot->state != LAUNCH)
        {
            UE_LOG(LogFlightDeck, Warning, TEXT("[CarrierLaunch] Rejected unqueued ship '%hs'"), slot_ship->GetName());
            return false;
        }

        const bool MissionPlayer=slot_ship->GetElement() && slot_ship->GetElement()->GetPlayer()==slot_ship->GetElementIndex();
        if(slot_ship!=sim->GetPlayerShip() && !MissionPlayer)OrdnanceMagazine::ReplenishAI(*carrier,*slot_ship);

        Camera LaunchFrame;
        LaunchFrame.Clone(carrier->GetCam());
        LaunchFrame.Yaw(DepartureAzimuth());
        // Independent aircraft may not belong to a mission element.
        // Keep the legacy departure waypoint for aircraft with no flight plan.
        if (!slot_ship->GetElement() ||
            slot_ship->GetElement()->FlightPlanLength() == 0) {
			// NOTE: Starshatter's OtherHand() coordinate-hand conversion must be handled by your project.
			FVector departure = IsSharedShuttleBay()
                ? slot->spot_loc + LaunchFrame.vpn() * FMath::Max(1000., FVector::Distance(start_point,end_point))
                : end_point;

			Instruction* launch_point =
				new Instruction(carrier->GetRegion(), departure, EInstruction::Launch);
			launch_point->SetSpeed(350);

			slot_ship->SetLaunchPoint(launch_point);
		}

		if (!slot_ship->IsAirborne()) {
			FVector cat;

            // EndPoint is the outbound clearance waypoint, not the launch rail.
            // Orion's endpoints fan out by +/-2 km; using that vector makes the
            // fighter depart sideways. The rail follows the deck's azimuth.
            cat=LaunchFrame.vpn().GetSafeNormal()*300.0;
            slot_ship->BeginCarrierLaunchClearance();

			slot_ship->SetVelocity(carrier->GetVelocity() + cat);
			slot_ship->SetFlightPhase(EOPSMode::LAUNCH);
		}
		else {
            slot_ship->BeginCarrierLaunchClearance();
			slot_ship->SetFlightPhase(EOPSMode::TAKEOFF);
		}

		SimDirector* dir = slot_ship->GetDirector();
		if (dir && dir->GetType() == ESteerAIType::SHIP) {
			ShipManager* ctrl = (ShipManager*)dir;
			ctrl->Launch();
		}

		ShipStats* c = ShipStats::Find(carrier->GetName());
		if (c) c->AddEvent(ESimEvent::LAUNCH_SHIP, slot_ship->GetName());

		ShipStats* stats = ShipStats::Find(slot_ship->GetName());
		if (stats) {
			stats->SetRegion(carrier->GetRegion()->GetName());
            if (slot_ship->Design())
                stats->SetType(slot_ship->Design()->name);

			if (slot_ship->GetElement()) {
				SimElement* elem = slot_ship->GetElement();
				stats->SetRole(Mission::GetRoleName(elem->GetMissionType()));
				stats->SetCombatGroup(elem->GetCombatGroup());
				stats->SetCombatUnit(elem->GetCombatUnit());
				stats->SetElementIndex(slot_ship->GetElementIndex());
			}

			stats->SetIFF(slot_ship->GetIFF());
			stats->AddEvent(ESimEvent::LAUNCH, carrier->GetName());

			if (slot_ship == sim->GetPlayerShip())
				stats->SetPlayer(true);
		}

		sim->ProcessEventTrigger(MissionEvent::TRIGGER_LAUNCH, 0, slot_ship->GetName());

        UE_LOG(LogFlightDeck, Display,
            TEXT("[CarrierLaunch] Departed ship='%hs' carrier='%hs' deck=%d phase=%d velocity=%s"),
            slot_ship->GetName(), carrier->GetName(), index,
            static_cast<int32>(slot_ship->GetFlightPhase()),
            *slot_ship->GetVelocity().ToString());

		if (slot) {
			slot->ship = 0;
			slot->state = CLEAR;
			slot->sequence = 0;
			slot->time = 0;
		}

		return true;
	}

	return false;
}

// +----------------------------------------------------------------------+

void
FlightDeck::SetLight(double l)
{
	SIMLIGHT_DESTROY(light);
	light = new SimLight((float)l);
}

void
FlightDeck::SetApproachPoint(int i, FVector loc)
{
	if (i >= 0 && i < NUM_APPROACH_PTS) {
		approach_rel[i] = loc;

		if (i >= num_approach_pts)
			num_approach_pts = i + 1;
	}
}

void
FlightDeck::SetRunwayPoint(int i, FVector loc)
{
	if (i >= 0 && i < 2)
		runway_rel[i] = loc;
}

void
FlightDeck::SetStartPoint(FVector loc)
{
	start_rel = loc;
}

void
FlightDeck::SetEndPoint(FVector loc)
{
	end_rel = loc;
}

void
FlightDeck::SetCamLoc(FVector loc)
{
	cam_rel = loc;
}

// +----------------------------------------------------------------------+

void
FlightDeck::AddSlot(const FVector& spot, DWORD filter)
{
    // Original allocation is fixed at ten slots. Reject malformed designs
    // instead of writing past the array.
    constexpr int MaxDeckSlots = 10;
    if (num_slots >= MaxDeckSlots)
    {
        UE_LOG(LogFlightDeck, Error, TEXT("[CarrierLaunch] Flight deck exceeds %d slots"), MaxDeckSlots);
        return;
    }
    if (!slots)
        slots = new FlightDeckSlot[MaxDeckSlots];

	slots[num_slots].spot_rel = spot;
	slots[num_slots].filter = filter;
	num_slots++;
}

// +----------------------------------------------------------------------+

void
FlightDeck::SetCycleTime(double t)
{
	cycle_time = t;
}

// +----------------------------------------------------------------------+

void
FlightDeck::Orient(const Physical* rep)
{
	// Base orientation logic:
	SimSystem::Orient(rep);

	if (!rep)
		return;

	/*
		Starshatter camera basis:
			vrt = right
			vup = up
			vpn = forward (view-plane normal)
	*/

	const FVector RepLoc = rep->GetLocation();

	// Extract and normalize camera basis:
	FVector XAxis = rep->GetCam().vrt(); // right
	FVector YAxis = rep->GetCam().vup(); // up
	FVector ZAxis = rep->GetCam().vpn(); // forward

	XAxis = XAxis.GetSafeNormal();
	YAxis = YAxis.GetSafeNormal();
	ZAxis = ZAxis.GetSafeNormal();

    // Legacy right/up/forward coordinates, already definition-scaled at ingestion.
    // Unreal actor transforms must never change authoritative simulation points.
    const auto ToWorld = [&](const FVector& Local) {
        return RepLoc + XAxis*Local.X + YAxis*Local.Y + ZAxis*Local.Z;
    };

	// Transform deck-relative points into world space:
	start_point = ToWorld(start_rel);
	end_point = ToWorld(end_rel);
	cam_loc = ToWorld(cam_rel);

	for (int i = 0; i < num_approach_pts; i++)
		approach_point[i] = ToWorld(approach_rel[i]);

	for (int i = 0; i < num_slots; i++)
		slots[i].spot_loc = ToWorld(slots[i].spot_rel);

	// ------------------------------------------------------------------
	// Runway endpoints serve takeoff as well as recovery.
	if (carrier && carrier->IsAirborne())
	{
		runway_point[0] = ToWorld(runway_rel[0]);
		runway_point[1] = ToWorld(runway_rel[1]);
	}

	// Recovery deck logic:
	if (IsRecoveryDeck())
	{
		if (num_hoops < 1)
		{
			num_hoops = 4;
			hoops = new Hoop[num_hoops];
		}

		const FVector HoopVecRaw = start_point - end_point;
		const double  HoopLen = HoopVecRaw.Size();
		const FVector HoopDir =
			(HoopLen > KINDA_SMALL_NUMBER) ? (HoopVecRaw / HoopLen) : FVector::ZeroVector;

		const double HoopStep =
			(num_hoops > 0) ? (HoopLen / (float)num_hoops) : 0.0f;

        // Build the aperture normal from the actual glide path, including slope.
        // A camera right/up/forward basis can be reflected and cannot be
        // converted to a quaternion without losing an axis.
        const FMatrix HoopM = HoopDir.IsNearlyZero()
            ? FMatrix::Identity : FRotationMatrix::MakeFromZY(-HoopDir, YAxis);

		for (int i = 0; i < num_hoops; i++)
		{
			const FVector HoopPos =
				end_point + HoopDir * (HoopStep * (float)(i + 1));

			hoops[i].MoveTo(HoopPos);
			hoops[i].SetOrientation(HoopM);
		}
	}

	// ------------------------------------------------------------------
	// Mount + light:
	// ------------------------------------------------------------------

	mount_loc = ToWorld(mount_rel);

	if (light)
		light->MoveTo(mount_loc);
}

// +----------------------------------------------------------------------+

int
FlightDeck::SpaceLeft(int Type) const
{
    if (!slots || num_slots <= 0) return 0;
    int Count = 0;
    for (int i=0; i<num_slots; ++i)
        if (!slots[i].ship && (slots[i].filter & Type)) ++Count;
    return Count;
}

// +----------------------------------------------------------------------+

bool FlightDeck::Spot(Ship* s, int& outIndex)
{
	if (!s || !slots || num_slots <= 0)
		return false;

	// Build ship compatibility mask from classification
	// (Starshatter-style: one bit per ship class)
	const uint32 ShipMask = static_cast<uint32>(s->GetClassification());

	// If caller did not specify a slot, find first compatible free slot
	if (outIndex < 0)
	{
		outIndex = -1;

		for (int i = 0; i < num_slots; ++i)
		{
			const uint32 SlotMask = static_cast<uint32>(slots[i].filter);

			if (slots[i].ship == nullptr &&
				(SlotMask & ShipMask) != 0)
			{
				outIndex = i;
				break;
			}
		}
	}

	// Validate slot index
	if (outIndex < 0 || outIndex >= num_slots)
		return false;

	// Slot must be empty
	if (slots[outIndex].ship != nullptr)
		return false;

	if (!carrier || (static_cast<uint32>(slots[outIndex].filter) & ShipMask) == 0) return false;
	Orient(carrier); // Initialize spots before the first simulation tick.

	// Assign ship to slot
	slots[outIndex].state = READY;
	slots[outIndex].ship = s;
	slots[outIndex].clearance = 0.0f;

	if (LandingGear* Gear = s->GetGear())
		slots[outIndex].clearance = Gear->GetClearance();

	// Recovery deck: bleed off velocity if already landed
	if (IsRecoveryDeck() && !s->IsAirborne())
	{
		s->SetVelocity(s->GetVelocity() * 0.01);
	}

	// Non-recovery deck positioning
	if (!IsRecoveryDeck())
	{
		Camera WorkCam;
		WorkCam.Clone(carrier->GetCam());
		WorkCam.Yaw(azimuth);

		const FVector PresentationOffset = GetLaunchDeckPresentationOffset(this, carrier);
		s->CloneCam(WorkCam);
		s->MoveTo(slots[outIndex].spot_loc + PresentationOffset);

		if (LandingGear* Gear = s->GetGear())
		{
			Gear->SetState(LandingGear::GEAR_DOWN);
			Gear->ExecFrame(0);

			const FVector Up = carrier->GetCam().vup();
			s->TranslateBy(Up * slots[outIndex].clearance);
		}

		s->SetFlightPhase(EOPSMode::ALERT);
	}

	// Finalize carrier ownership and observation
	s->SetCarrier(carrier, this);
	Observe(s);
    if (IsLaunchDeck()) ShipRefueling::PrepareFighter(*carrier, *s);

	return true;
}

bool
FlightDeck::Clear(int slotIndex)
{
	if (slotIndex < 0 || slotIndex >= num_slots)
		return false;

	if (slots[slotIndex].ship == nullptr)
		return false;

	Ship* s = slots[slotIndex].ship;
    slots[slotIndex].mentor_roll=false;
    if (slots[slotIndex].taxi_home)
    {
        if (auto* Airfield=Cast<AJanekStationShipActor>(carrier ? carrier->GetNativePresentation() : nullptr))
            Airfield->FinishDeparture();
        slots[slotIndex].taxi_home=false;
    }
    if (slots[slotIndex].recovery_transfer)
    {
        if (auto* CarrierActor = Cast<ACarrierActor>(carrier ? carrier->GetNativePresentation() : nullptr))
            CarrierActor->CloseRecoveryTransferDoor(index);
        slots[slotIndex].recovery_transfer = false;
    }
	slots[slotIndex].ship = nullptr;
	slots[slotIndex].time = cycle_time;
	slots[slotIndex].state = CLEAR;

	// Remove ship from recovery queue (legacy: delete removed item):
	ListIter<InboundSlot> iter = recovery_queue;
	while (++iter)
	{
		if (iter->GetShip() == s)
		{
			if (s->GetInbound() == iter.value()) s->SetInbound(nullptr);
			delete iter.removeItem(); // legacy ownership model
			break;
		}
	}

	return true;
}


// +----------------------------------------------------------------------+

bool
FlightDeck::Launch(int slotIndex)
{
	// Avoid C4458 if FlightDeck has a member named "index"
    if (!IsLaunchDeck() || !carrier || !carrier->GetRegion() || !slots)
        return false;

	if (slotIndex < 0 || slotIndex >= num_slots)
		return false;

	FlightDeckSlot* slot = &slots[slotIndex];

	if (slot->ship == nullptr || slot->state != READY)
		return false;

    if (AirfieldOperations::Denial(*carrier,slot->ship->GetIFF(),false,false)) return false;
    if (const auto* Orion = Cast<AOrionShipActor>(carrier->GetNativePresentation());
        Orion && Orion->HoldsBoardingLaunch(*slot->ship))
        return false;

    if (auto* Tank = slot->ship->GetPrimaryFuelSource(); Tank && Tank->GetCapacity() <= UE_SMALL_NUMBER)
    {
        ShipRefueling::PrepareFighter(*carrier, *slot->ship);
        if (Tank->GetCapacity() <= UE_SMALL_NUMBER) return false;
    }

	int lastSeq = 0;
	FlightDeckSlot* lastQueuedSlot = nullptr;
	FlightDeckSlot* lockedSlot = nullptr;

	for (int i = 0; i < num_slots; i++)
	{
		FlightDeckSlot* s = &slots[i];

		if (s->state == QUEUED && s->sequence > lastSeq)
		{
			lastSeq = s->sequence;
			lastQueuedSlot = s;
		}
		else if (s->state == LOCKED)
		{
			lockedSlot = s;
		}
	}

	// Queue the slot for launch:
	slot->state = QUEUED;
    slot->transfer_elapsed = 0.0;
	slot->sequence = lastSeq + 1;
	slot->time = 0;

    UE_LOG(LogFlightDeck, Display,
        TEXT("[CarrierLaunch] Queued ship='%hs' carrier='%hs' deck=%d slot=%d sequence=%d"),
        slot->ship->GetName(), carrier->GetName(), index, slotIndex, slot->sequence);

	if (lastQueuedSlot)
	{
		slot->time = lastQueuedSlot->time + cycle_time;
	}
	else if (lockedSlot)
	{
		slot->time = lockedSlot->time;
	}

	return true;
}


// +----------------------------------------------------------------------+

namespace
{
    bool IsMentorDrill(Ship* Hull, Ship* Pilot)
    {
        Sim* World = Sim::GetSim();
        return World && World->GetMission() && World->GetMission()->GetIdentity()==MentorCircuit::MissionId &&
            World->GetPlayerShip()==Pilot && Hull && TrainingCarrier::IsPermanent(*Hull);
    }
}

bool FlightDeck::PracticeWaveOff(Ship* Fighter)
{
    if (!IsMentorDrill(carrier,Fighter)) return false;
    FlightDeck* Lead = carrier->GetFlightDeck(0);
    InboundSlot* Arrival = Fighter->GetInbound();
    if (!Lead || !Arrival || Arrival->GetDeck()!=this || !Arrival->Cleared() ||
        MentorCircuit::Next(Lead->MentorPass)!=MentorCircuit::Action::WaveOff) return false;
    ++Lead->MentorPass;
    Arrival->SetFinal(false);
    Arrival->SetGuidedFinal(false);
    Arrival->SetApproach(FMath::Max(0,num_approach_pts-1));
    Arrival->SetOffset(FVector::ZeroVector);
    Fighter->SetFlightPhase(EOPSMode::APPROACH);
    RadioTraffic::Transmit(new RadioMessage(Fighter,carrier,RadioMessageAction::CALL_WAVE_OFF));
    RadioView::Message("Wave off! Foul deck. Go around via the outer approach and land again.");
    return true;
}

bool
FlightDeck::Recover(Ship* s)
{
	if (!s)
		return false;

	if (!IsRecoveryDeck())
		return false;

    // The assigned director controls the approach until it reaches the deck stop.
    if (InboundSlot* Arrival = s->GetInbound(); Arrival && Arrival->IsGuidedFinal())
        return Arrival->GetDeck() == this;

    if (IsMentorDrill(carrier,s) && s->GetInbound() && s->GetInbound()->GetDeck()==this &&
        FVector::DistSquared(s->GetLocation(),end_point)<FMath::Square(1230.) && PracticeWaveOff(s)) return false;

	if (!OverThreshold(s))
	{
		// If the ship fell back under the approach threshold, revert RECOVERY -> ACTIVE:
		if (s->GetFlightPhase() == EOPSMode::RECOVERY)
			s->SetFlightPhase(EOPSMode::ACTIVE);

		return false;
	}

	// Ensure ship is in RECOVERY phase and bound to this carrier/deck for dock camera logic:
	if (s->GetFlightPhase() < EOPSMode::RECOVERY)
	{
		s->SetFlightPhase(EOPSMode::RECOVERY);
		s->SetCarrier(carrier, this);
	}

	// "Are we there yet?" Docking gate:
	if (s->GetFlightPhase() < EOPSMode::DOCKING)
	{
		// UE FIX: nullptr instead of 0
		// Legacy behavior: only check docking clearance if slot 0 is empty (approach gate)
		if (slots[0].ship == nullptr)
		{
			const FVector DeckMountLoc = GetMountLocation();
			const FVector ShipLoc = s->GetLocation();

			const double DockDistance = (ShipLoc - DeckMountLoc).Size();

			if (s->IsAirborne())
			{
                // Simulation remains legacy Y-up; only visual actors convert to UE Z-up.
                const double Altitude = ShipLoc.Y - DeckMountLoc.Y;

				if (DockDistance < GetRadius() * 3.0 && Altitude < s->GetRadius())
					Dock(s);
			}
			else
			{
				if (DockDistance < s->GetRadius())
					Dock(s);
			}
		}
	}

	return true;
}


bool
FlightDeck::Dock(Ship* s)
{
	if (!s)
		return false;

    if (!CanRecoverShip(s) || !s->GetInbound() ||
        s->GetInbound()->GetDeck() != this || !s->GetInbound()->Cleared())
        return false;

	if (PracticeWaveOff(s)) return false;
    if (IsMentorDrill(carrier,s) && s->GetInbound()->Approach()>0 && carrier->GetFlightDeck(0) &&
        carrier->GetFlightDeck(0)->MentorPass==2) return false;
    int slotIndex = 0;
	if (!Spot(s, slotIndex))
		return false;

	s->SetFlightPhase(EOPSMode::DOCKING);
	s->SetCarrier(carrier, this);

	// hard landings?
	if (Ship::GetLandingModel() == 0)
	{
		const double base_damage = s->Design()->integrity;

		// did player do something stupid?
		if (s->GetGear() && !s->IsGearDown())
		{
			UE_LOG(LogTemp, Warning,
				TEXT("FlightDeck::Dock(%s) Belly landing!"),
				ANSI_TO_TCHAR(s->GetName()));
			s->InflictDamage(0.5 * base_damage);
		}

		const double docking_deflection =
			FMath::Abs(carrier->GetCam().vup().Y - s->GetCam().vup().Y);

		if (docking_deflection > 0.35)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("Landing upside down? y = %.3f"),
				docking_deflection);
			s->InflictDamage(0.8 * base_damage);
		}

		// did incoming ship exceed safe landing parameters?
		if (s->IsAirborne())
		{
			if (s->GetVelocity().Y < -20.0)
			{
				UE_LOG(LogTemp, Warning,
					TEXT("FlightDeck::Dock(%s) Slammed it!"),
					ANSI_TO_TCHAR(s->GetName()));
				s->InflictDamage(0.1 * base_damage);
			}
		}
		// did incoming ship exceed safe docking speed?
		else
		{
			const FVector DeltaV = s->GetVelocity() - carrier->GetVelocity();
			const double  Excess = DeltaV.Size() - 100.0;

			if (Excess > 0.0)
				s->InflictDamage(Excess);
		}
	}

	if (s->IsAirborne())
	{
        if (s == Sim::GetSim()->GetPlayerShip())
        {
            const auto* Actor = s->GetNativePresentation();
            const float UnitsPerMetre = Actor ? static_cast<float>(Actor->GetPresentationUnitsPerMeter()) : 1.f;
            SSWAudioRouting::PlaySpatial(USound::GetWorldFromContext(), TireSound.Get(),
                Actor ? Actor->GetActorLocation() : s->GetLocation(), EStarshatterAudioChannel::Effects,
                1.f, 200.f * UnitsPerMetre, 2500.f * UnitsPerMetre);
        }
	}

	auto* Airfield=Cast<AJanekStationShipActor>(carrier->GetNativePresentation());
    slots[slotIndex].taxi_home=Airfield && Airfield->CanTaxiHome(*s);
    slots[slotIndex].mentor_roll=TrainingCarrier::HasThroughDeck(*carrier);
    slots[slotIndex].maneuver=MentorCircuit::Action::Park;
    if (IsMentorDrill(carrier,s))
        if (FlightDeck* Lead=carrier->GetFlightDeck(0))
            slots[slotIndex].maneuver=MentorCircuit::Next(Lead->MentorPass);
    if (!slots[slotIndex].mentor_roll && !slots[slotIndex].taxi_home && s->GetMainDrive())
        s->GetMainDrive()->SetPowerOff();

	slots[slotIndex].state = DOCKING;
	slots[slotIndex].time = IsSharedShuttleBay() ? SharedBayDockingSeconds : (s->IsAirborne() ? 7.5 : 5.0);
    slots[slotIndex].transfer_elapsed = 0.0;
    slots[slotIndex].recovery_transfer = !s->IsAirborne() && HasRecoveryDoorStop();
    if (IsSharedShuttleBay() || slots[slotIndex].recovery_transfer)
    {
        const Camera& Frame = carrier->GetCam();
        const FVector Relative = s->GetLocation() - carrier->GetLocation();
        slots[slotIndex].recovery_start = FVector(Relative | Frame.vpn(), Relative | Frame.vrt(), Relative | Frame.vup());
        const FVector Heading = s->GetCam().vpn();
        slots[slotIndex].recovery_heading = FVector(Heading | Frame.vpn(), Heading | Frame.vrt(), 0.0).GetSafeNormal();
    }
    if (slots[slotIndex].recovery_transfer)
        CastChecked<ACarrierActor>(carrier->GetNativePresentation())->SetRecoveryTransferDoors(index, 1.f);

	return true;
}


int
FlightDeck::Inbound(InboundSlot*& s)
{
	if (s && s->GetShip() && carrier && IsRecoveryDeck() && slots && num_slots > 0) {
        Orient(carrier);
		Ship* inbound = s->GetShip();

		if (recovery_queue.contains(s)) {
			InboundSlot* orig = s;
			s = recovery_queue.find(s);
			if (orig != s) delete orig;
		}
		else {
			recovery_queue.append(s);
			Observe(s->GetShip());
		}

		inbound->SetInbound(s);

		// find the best initial approach point for this ship:
		double current_distance = 1e9;
		for (int i = 0; i < num_approach_pts; i++) {
			const double distance = (inbound->GetLocation() - approach_point[i]).Size();
			if (distance < current_distance) {
				current_distance = distance;
				s->SetApproach(i);
			}
		}

		FVector offset(
			(float)(rand() - 16000),
			(float)(rand() - 16000),
			(float)(rand() - 16000)
		);
		offset = offset.GetSafeNormal() * 200.0f;

		s->SetOffset(offset);

		// *** DEBUG ***
		// PrintQueue();

		// if the new guy is first in line, and the deck is almost ready,
		// go ahead and clear him for approach now
		recovery_queue.sort();
		if (recovery_queue[0] == s && !s->Cleared() && slots[0].time <= 3)
			s->Clear();

		return recovery_queue.index(s) + 1;
	}

	return 0;
}

bool FlightDeck::HasRecoveryDoorStop() const
{
    const auto* CarrierActor = carrier ? Cast<ACarrierActor>(carrier->GetNativePresentation()) : nullptr;
    return IsRecoveryDeck() && CarrierActor && !TrainingCarrier::HasThroughDeck(*carrier) && CarrierActor->HasRecoveryBay(index);
}

bool FlightDeck::IsRecoveryTransferring(const Ship* Fighter) const
{
    return IsRecoveryDeck() && slots && num_slots > 0 && Fighter && !Fighter->IsDead() && !Fighter->IsDying() &&
        Algo::AnyOf(MakeArrayView(slots, num_slots), [Fighter](const FlightDeckSlot& Slot)
        {
            return Slot.ship == Fighter && Slot.state == DOCKING && (Slot.recovery_transfer || Slot.taxi_home || Slot.mentor_roll);
        });
}

bool FlightDeck::NeedsSharedBayDoorsOpen() const
{
    if (!IsSharedShuttleBay() || !carrier || !slots || num_slots != 1)
        return false;
    if (slots[0].ship)
        return slots[0].state == DOCKING || slots[0].state == LOCKED || slots[0].state == LAUNCH;

    const double Range = FMath::Max(2000.0, FVector::Dist(StartPoint(), EndPoint()) * 1.8);
    for (int Index = 0; Index < recovery_queue.size(); ++Index)
    {
        auto* Entry = recovery_queue.at(Index);
        if (const Ship* Incoming = Entry ? Entry->GetShip() : nullptr; Incoming && Entry->Cleared()
            && !Incoming->IsDead() && !Incoming->IsDying()
            && FVector::DistSquared(Incoming->GetLocation(), EndPoint()) <= FMath::Square(Range))
            return true;
    }
    return false;
}

bool FlightDeck::IsBeforeLaunchTaxi(const Ship* Fighter) const
{
    return IsLaunchDeck() && slots && num_slots > 0 && Fighter &&
        Algo::AnyOf(MakeArrayView(slots, num_slots), [Fighter](const FlightDeckSlot& Slot)
        {
            return Slot.ship == Fighter && (Slot.state == READY || Slot.state == QUEUED)
                && Slot.transfer_elapsed <= 3.0;
        });
}

bool FlightDeck::IsLaunchTaxiing(const Ship* Fighter) const
{
    return IsLaunchDeck() && slots && num_slots > 0 && Fighter &&
        Algo::AnyOf(MakeArrayView(slots, num_slots), [Fighter](const FlightDeckSlot& Slot)
        {
            return Slot.ship == Fighter && Slot.state == QUEUED && Slot.transfer_elapsed > 3.0
                && Slot.transfer_elapsed < OrionTransferSeconds;
        });
}

bool FlightDeck::CanRecoverShip(const Ship* incoming) const
{
    if (!incoming || !carrier || carrier->IsDead() || carrier->IsDying() ||
        !IsRecoveryDeck() || !slots || num_slots <= 0) return false;
    // Recovery uses the authored first capture spot; do not clear a second aircraft
    // while that spot is occupied or the deck is cycling.
    return !slots[0].ship && slots[0].time <= 0 &&
        (static_cast<uint32>(slots[0].filter) & static_cast<uint32>(incoming->GetClassification())) != 0;
}

int FlightDeck::RecoveryPosition(InboundSlot* incoming) const
{
    return incoming && recovery_queue.contains(incoming) ? recovery_queue.index(incoming) + 1 : 0;
}

void
FlightDeck::GrantClearance()
{
    if (!carrier || !slots || num_slots <= 0 || !IsRecoveryDeck() || recovery_queue.size() == 0) return;
    InboundSlot* First = recovery_queue[0];
    if (!First || !First->GetShip()) return;
    if (First->Cleared() && First->Distance() > 45e3) First->Clear(false);
    if (First->Cleared()) return;
    recovery_queue.sort();
    First = recovery_queue[0];
    Ship* Incoming = First ? First->GetShip() : nullptr;
    if (Incoming && First->Distance() < 35e3)
    {
        First->Clear();
        RadioMessage* Clearance = new RadioMessage(Incoming, carrier, RadioMessageAction::CALL_CLEARANCE);
        Clearance->SetInfo(Text("for final approach to ") + GetName());
        RadioTraffic::Transmit(Clearance);
    }
}

// +----------------------------------------------------------------------+

void
FlightDeck::PrintQueue()
{
	UE_LOG(LogTemp, Log, TEXT("Recovery Queue for %s"), ANSI_TO_TCHAR(GetName()));

	if (recovery_queue.size() < 1) {
		UE_LOG(LogTemp, Log, TEXT("  (empty)"));
		return;
	}

	for (int i = 0; i < recovery_queue.size(); i++) {
		InboundSlot* s = recovery_queue.at(i);

		if (!s) {
			UE_LOG(LogTemp, Log, TEXT("  %2d. null"), i);
		}
		else if (!s->GetShip()) {
			UE_LOG(LogTemp, Log, TEXT("  %2d. ship is null"), i);
		}
		else {
			const double d = (s->GetShip()->GetLocation() - GetMountLocation()).Size();
			UE_LOG(
				LogTemp,
				Log,
				TEXT("  %2d. %c %-20s %8d km"),
				i,
				s->Cleared() ? TEXT('*') : TEXT(' '),
				ANSI_TO_TCHAR(s->GetShip()->GetName()),
				(int)(d / 1000.0)
			);
		}
	}
}

// +----------------------------------------------------------------------+

Ship*
FlightDeck::GetShip(int slotIndex) const
{
	if (slotIndex >= 0 && slotIndex < num_slots)
		return slots[slotIndex].ship;

	return nullptr;
}

double
FlightDeck::TimeRemaining(int slotIndex) const
{
	if (slotIndex >= 0 && slotIndex < num_slots)
		return slots[slotIndex].time;

	return 0.0;
}

int
FlightDeck::State(int slotIndex) const
{
	if (slotIndex >= 0 && slotIndex < num_slots)
		return slots[slotIndex].state;

	return 0;
}

int
FlightDeck::Sequence(int slotIndex) const
{
	if (slotIndex >= 0 && slotIndex < num_slots)
		return slots[slotIndex].sequence;

	return 0;
}

// +----------------------------------------------------------------------+

bool
FlightDeck::Update(SimObject* obj)
{
	if (obj->GetType() == ESimObject::SHIP) {
		Ship* s = (Ship*)obj;

		ListIter<InboundSlot> iter = recovery_queue;
		while (++iter) {
			InboundSlot* recovery_slot = iter.value();

			if (recovery_slot->GetShip() == s || recovery_slot->GetShip() == 0) {
				delete iter.removeItem();
			}
		}

		for (int i = 0; i < num_slots; i++) {
			FlightDeckSlot* slot = &slots[i];

			if (slot->ship == s) {
				slot->ship = 0;
				slot->state = 0;
				slot->sequence = 0;
				slot->time = 0;
				break;
			}
		}
	}

	return SimObserver::Update(obj);
}

const char*
FlightDeck::GetObserverName() const
{
	return GetName();
}

// +----------------------------------------------------------------------+

bool
FlightDeck::OverThreshold(Ship* s) const
{
	if (carrier->IsAirborne()) {
		if (s->GetAltitudeAGL() > s->GetRadius() * 4)
			return false;

		const FVector sloc = s->GetLocation();

		// is ship between the markers?
		double distance = 1e9;

		const FVector d0 = runway_point[0] - sloc;
		const FVector d1 = runway_point[1] - sloc;
		const double  dd = FVector::DotProduct(d0, d1);
		const bool    between = (dd < 0);

		if (between) {
			// distance from point to line:
			const FVector src = runway_point[0];
			const FVector dir = runway_point[1] - src;
			const FVector w = FVector::CrossProduct((sloc - src), dir);

			const double dir_len = dir.Size();
			if (dir_len > 0)
				distance = w.Size() / dir_len;
		}

		return distance < GetRadius();
	}

	return (s->GetLocation() - GetMountLocation()).Size() < (s->GetRadius() + GetRadius());
}

// +----------------------------------------------------------------------+

bool
FlightDeck::ContainsPoint(const FVector& p) const
{
	return (p - GetMountLocation()).Size() < GetRadius();
}

bool FlightDeck::GetILSHoopCorners(int hoopIndex, FVector (&corners)[4]) const
{
    if (!IsRecoveryDeck() || !carrier || !hoops || hoopIndex < 0 || hoopIndex >= num_hoops ||
        (start_point - end_point).IsNearlyZero()) return false;
    const Hoop& Ring = hoops[hoopIndex];
    const double HalfWidth = (box.X > 0.0 ? FMath::Min(box.X, double(Ring.GetWidth())) : Ring.GetWidth()) * 0.5;
    const double HalfHeight = (box.Y > 0.0 ? FMath::Min(box.Y, double(Ring.GetHeight())) : Ring.GetHeight()) * 0.5;
    // Same winding and texture coordinates as Hoop::CreatePolys().
    const FVector Local[4] = {
        FVector(-HalfWidth, -HalfHeight, 0), FVector(HalfWidth, -HalfHeight, 0),
        FVector(HalfWidth, HalfHeight, 0), FVector(-HalfWidth, HalfHeight, 0)};
    for (int i = 0; i < 4; ++i)
        corners[i] = Ring.Location() + Ring.Orientation().TransformVector(Local[i]);
    return true;
}
