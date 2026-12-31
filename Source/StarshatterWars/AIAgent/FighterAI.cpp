/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         FighterAI.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC
    Copyright ï¿½ 1997-2004. All Rights Reserved.

    OVERVIEW
    ========
    Fighter (low-level) Artificial Intelligence class
*/


#include "FighterAI.h"
#include "ShipTactics.h"
#include "SimRegion.h"
#include "SurfaceFlight.h"
#include "FighterActor.h"
#include "NpcPilotActor.h"
#include "AutoSpeedControl.h"
#include "ReturnCruise.h"
#include "LegacyAIParity.h"
#include "CoreMinimal.h"
#include "FighterTacticalAI.h"
#include "Ship.h"
#include "SimShot.h"
#include "Sensor.h"
#include "SimElement.h"
#include "ShipDesign.h"
#include "Instruction.h"
#include "Weapon.h"
#include "SalvoPolicy.h"
#include "WeaponGroup.h"
#include "Drive.h"
#include "QuantumDrive.h"
#include "Farcaster.h"
#include "FlightComputer.h"
#include "FlightDeck.h"
#include "TrainingCarrier.h"
#include "MentorCircuit.h"
#include "LandingGear.h"
#include "Hangar.h"
#include "Sim.h"
#include "Mission.h"
#include "StarSystem.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"

#include "Game.h"

#include "CoreMinimal.h"
#include "Math/UnrealMathUtility.h"
#include "Math/RotationMatrix.h"
#include "Math/Vector.h"
#include "GameStructs.h"
#include "GameStructs_System.h"

static const double TIME_TO_DOCK = 30.0;

static const ANpcPilotActor* GetRosterPilot(const Ship& Fighter)
{
    if (Fighter.HasNetworkPilot() || (Sim::GetSim() && Sim::GetSim()->GetPlayerShip() == &Fighter))
        return nullptr;
    const auto* Actor = Cast<AFighterActor>(Fighter.GetNativePresentation());
    return Actor ? Actor->GetAssignedNpcPilot() : nullptr;
}

static double RosterPilotTimingScale(const Ship& Fighter)
{
    const auto* Pilot = GetRosterPilot(Fighter);
    if (!Pilot)
        return 1.0;
    constexpr double Scales[] = {1.20, 1.0, 0.88, 0.78};
    return Scales[static_cast<int32>(Pilot->GetCombatRating())];
}

static bool IsWaitingForTrainee(Ship* Leader, Instruction* Waypoint)
{
    Sim* Simulation = Sim::GetSim();
    const Mission* MissionDef = Simulation ? Simulation->GetMission() : nullptr;
    Ship* Trainee = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimElement* Flight = Leader->GetElement();
    return MissionDef && MissionDef->GetIdentity() == 102 &&
        MissionDef->GetMissionType() == int(EMissionType::TRAINING) &&
        Flight && Trainee && Trainee != Leader && !Trainee->IsDead() &&
        Trainee->GetElement() == Flight && Flight->GetShip(1) == Leader &&
        Waypoint == Flight->GetNextNavPoint();
}

// +----------------------------------------------------------------------+

FighterAI::FighterAI(SimObject* s)
    : 
    ShipAI(s),
    decoy_missile(0),
    missile_time(0.0),
    terrain_warning(false),
    drop_state(0),
    brakes(0.0),
    time_to_dock(0.0),
    inbound(0),
    rtb_code(0),
    evading(false),
    jink_time(0),
    over_threshold(false),
    form_up(false),
    go_manual(false)
{
    ai_type = ESteerAIType::FIGHTER;
    seek_gain = 22.0;
    seek_damp = 0.55;
    brakes = 0.0;
    z_shift = 0.0;

    tactical = new FighterTacticalAI(this);
}

// +--------------------------------------------------------------------+

FighterAI::~FighterAI()
{
}

// +--------------------------------------------------------------------+

static double frame_time = 0.0;

void FighterAI::ExecRunwayFrame(double Seconds)
{
    TGuardValue<bool> Guard(bRunwayStep,true);
    ExecFrame(Seconds);
}

void
FighterAI::ExecFrame(double s)
{
    if (!ship)
        return;

    approach_frame_seconds = s;
    evading = false;
    inbound = ship->GetInbound();
    if (!inbound || !inbound->Cleared() || !inbound->Final())
        OrionFinalDuration = 0.0;
    missile_time -= s;

    EInstruction order = EInstruction::None;

    if (navpt)
        order = navpt->GetAction();

    if (inbound) {
        // Once the recovery deck takes ownership, the legacy autopilot must
        // stop resetting the fighter to the approach endpoint each frame.
        if (const FlightDeck* Deck = inbound->GetDeck();
            Deck && Deck->IsRecoveryTransferring(ship))
        {
            time_to_dock = 0;
            return;
        }

        if (!inbound->Cleared()) { inbound->SetFinal(false); time_to_dock = 0; }
        form_up = false;
        rtb_code = 1;

        // Final landing interpolation returns before SeekTarget; check the
        // inner marker here so automatic recovery can lower the gear too.
        if (ship->IsAutoLandEngaged() && inbound->Cleared() && inbound->GetDeck())
        {
            FlightDeck* RecoveryDeck = inbound->GetDeck();
            const double InnerDistance = (inbound->FinalStart() - RecoveryDeck->EndPoint()).Size() * 0.25;
            if (InnerDistance > 1.0 &&
                FVector::Distance(ship->GetLocation(), RecoveryDeck->EndPoint()) <= InnerDistance)
                ship->LowerGear();
        }

        const LandingGear* Gear = ship->GetGear();
        const double RunwayClearance = ship->IsAirborne() && Gear && ship->IsGearDown()
            ? FMath::Max(0.0, -Gear->GetClearance()) : 0.0;

        // Final approach is guided by the assigned deck.
        if (inbound->Final() && (time_to_dock > 0 || inbound->IsGuidedFinal())) {
            FlightDeck* deck = inbound->GetDeck();
            if (deck) {
                if (ship->IsAirborne() && deck->GetCarrier()->IsGroundUnit())
                {
                    // Clearance can arrive inside an integration slice. Take over
                    // once, at the start of the next whole physics frame.
                    // Plan the flare from the extended gear geometry. Switching
                    // clearance on at gear lock would move the aircraft vertically
                    // in one frame. Actual deployment still controls landing safety.
                    if (bRunwayStep)
                        FlyRunwayFinal(*deck, s, Gear ? FMath::Max(0., -Gear->GetClearance()) : 0.);
                    return;
                }
                if (!ship->IsAirborne() && deck->HasRecoveryDoorStop())
                {
                    FlyOrionFinalApproach(*deck, s);
                    return;
                }
                const FVector Dst = deck->EndPoint();
                const FVector Approach = deck->StartPoint() - Dst;

                const Ship* carrier = deck->GetCarrier();
                const bool bMentor=carrier && TrainingCarrier::HasThroughDeck(*carrier);
                if (bMentor && time_to_dock<=22. && deck->PracticeWaveOff(ship))
                {
                    time_to_dock=0.;
                    return;
                }

                Camera landing_cam;
                landing_cam.Clone(carrier->GetCam());
                landing_cam.Yaw(deck->Azimuth());

                if (time_to_dock > TIME_TO_DOCK / 2.0) {
                    double lr, lp, lw;
                    double sr, sp, sw;

                    landing_cam.Orientation().ComputeEulerAngles(lr, lp, lw);
                    ship->GetCam().Orientation().ComputeEulerAngles(sr, sp, sw);

                    const double nr = sr + s * (lr - sr);
                    const double np = sp + s * (lp - sp);
                    const double nw = sw + s * (lw - sw) * 0.5;

                    Camera work;
                    work.Aim(nr, np, nw);
                    landing_cam.Clone(work);
                }

                ship->CloneCam(landing_cam);

                // NOTE: Starshatter original used OtherHand() for coordinate handedness conversion.
                // In UE, this should already be handled by your coordinate convention. If you still
                // need the conversion, apply it here (or centralize in a helper).
                ship->MoveTo(Dst + Approach * (time_to_dock / TIME_TO_DOCK) + FVector(0.0, RunwayClearance, 0.0));

                ship->SetVelocity(carrier->GetVelocity() + ship->GetHeading() * (bMentor ? MentorCircuit::EntrySpeed : 50.0));
                ship->SetThrottle(ship->IsAirborne() ? 0.0 : 50.0);
                ship->SetAugmenter(false);
                ship->ExecFLCSFrame();

                time_to_dock -= s;

                if (time_to_dock <= 0) {
                    time_to_dock = deck->Dock(ship) ? 0 : 0.1;
                }

                return;
            }
        }

        else if (ship->GetFlightPhase() == EOPSMode::DOCKING) {
            // deal with (pathological) moving carrier deck:

            FlightDeck* deck = inbound->GetDeck();
            if (deck) {
                FVector dst = deck->EndPoint();

                if (ship->IsAirborne()) {
                    const double alt = dst.Y + RunwayClearance;
                    dst = ship->GetLocation();
                    dst.Y = alt;
                }

                const Ship* carrier = deck->GetCarrier();

                Camera landing_cam;
                landing_cam.Clone(carrier->GetCam());
                landing_cam.Yaw(deck->Azimuth());

                ship->CloneCam(landing_cam);
                ship->MoveTo(dst);

                if (!ship->IsAirborne()) {
                    ship->SetVelocity(carrier->GetVelocity());
                }
                else {
                    const FVector taxi(landing_cam.vpn());
                    ship->SetVelocity(taxi * 95.0);
                }

                ship->SetThrottle(0);
                ship->SetAugmenter(false);
                ship->ExecFLCSFrame();
            }

            return;
        }
    }
    else {
        Instruction* orders = ship->GetRadioOrders();

        if (orders &&
            (orders->GetRadioAction() == RadioMessageAction::WEP_HOLD ||
                orders->GetRadioAction() == RadioMessageAction::FORM_UP)) {
            form_up = true;
            rtb_code = 0;
        }
        else {
            form_up = false;
        }
    }

    const EInstruction InstrOrder = order;

    if (!target && InstrOrder != EInstruction::Strike)
        ship->SetSensorMode(ESensorMode::STD);

    ShipAI::ExecFrame(s); // this must be the last line of this method

    // IT IS NOT SAFE TO PLACE CODE HERE
    // if this class decides to break orbit,
    // this object will be deleted during
    // ShipAI::ExecFrame() (which calls
    // FighterAI::Navigator() - see below)
}

// +--------------------------------------------------------------------+

void FighterAI::FlyRunwayFinal(FlightDeck& Deck, double Seconds, double Clearance)
{
    if (RunwayElapsed == 0.) RunwayStart = ship->GetLocation();
    const FVector End = Deck.EndPoint();
    const FVector Axis = (End - Deck.StartPoint()).GetSafeNormal();
    const SurfaceFlight::FGlide Glide{RunwayStart, End, Axis, RunwayEntrySpeed, RunwayDirection};
    const double Duration = Glide.Duration();
    const auto Motion = Glide.Advance(RunwayElapsed,Seconds,Clearance);
    const double Step = Motion.AirSeconds;
    const double Next = Motion.Cursor;
    const FVector Previous = ship->GetLocation();
    const FVector P = Motion.Point;
    const FVector V = Step > UE_DOUBLE_SMALL_NUMBER ? (P-Previous)/Step : FVector::ZeroVector;
    Camera Heading;
    const FVector Level = FVector(Axis.X,0.,Axis.Z).GetSafeNormal();
    const FVector Direction = FMath::Lerp(V.GetSafeNormal(), Level,
        FMath::SmoothStep(Duration*.8, Duration, RunwayElapsed)).GetSafeNormal();
    Heading.LookAt(P + (Direction.IsNearlyZero() ? Level : Direction), P, FVector(0.,1.,0.));
    // Discard residual arcade drift and let guided motion own this step instead
    // of integrating a second time in Ship::ExecPhysics.
    ship->StopScriptedMotion();
    ship->CloneCam(Heading);
    ship->MoveTo(P);
    ship->SetVelocity(V);
    ship->SetScriptedContactSpeed(V.Size());
    ship->SetThrottle(0.);
    ship->SetAugmenter(false);
    ship->ExecFLCSFrame();
#if WITH_EDITOR
    if (Step > UE_DOUBLE_SMALL_NUMBER && FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")) && Sim::GetSim() &&
        ship == Sim::GetSim()->GetPlayerShip())
    {
        const double Travel = FVector::Distance(Previous,ship->GetLocation());
        UE_LOG(LogTemp,Display,TEXT("[RunwaySpeed] dt=%.9f travel=%.9f hud=%.9f contact=%.9f"),
            Step,Travel,ship->GetVelocity().Size(),ship->GetContactSpeed());
    }
#endif
    if (Next >= Duration && Deck.Dock(ship))
    {
        inbound->SetGuidedFinal(false);
        time_to_dock = 0.;
    }
    RunwayElapsed = Next;
}

void FighterAI::FlyOrionFinalApproach(FlightDeck& Deck, double Seconds)
{
    const Ship& Carrier = *Deck.GetCarrier();
    const Camera& CarrierFrame = Carrier.GetCam();
    const auto ToLocal = [&CarrierFrame](const FVector& Direction)
    {
        return FVector(Direction | CarrierFrame.vpn(), Direction | CarrierFrame.vrt(),
            Direction | CarrierFrame.vup());
    };
    const auto ToWorld = [&CarrierFrame](const FVector& Direction)
    {
        return Direction.X * CarrierFrame.vpn() + Direction.Y * CarrierFrame.vrt()
            + Direction.Z * CarrierFrame.vup();
    };

    Camera DeckHeading;
    DeckHeading.Clone(CarrierFrame);
    DeckHeading.Yaw(Deck.Azimuth());
    const FQuat DeckRotation(FRotationMatrix::MakeFromXZ(ToLocal(DeckHeading.vpn()), ToLocal(DeckHeading.vup())));
    const FVector End = ToLocal(Deck.EndPoint() - Carrier.GetLocation());
    if (OrionFinalDuration <= 0.0)
    {
        OrionFinalStart = ToLocal(ship->GetLocation() - Carrier.GetLocation());
        const Camera& Entry = ship->GetCam();
        OrionFinalHeading = FQuat(FRotationMatrix::MakeFromXZ(ToLocal(Entry.vpn()), ToLocal(Entry.vup())));
        OrionFinalElapsed = 0.0;
        // SmoothStep peaks at 1.5 times the average rate.
        const double TurnSeconds = 1.5 * OrionFinalHeading.AngularDistance(DeckRotation) / FMath::DegreesToRadians(12.0);
        const double TravelSeconds = 1.5 * FVector::Distance(OrionFinalStart, End) / 100.0;
        OrionFinalDuration = FMath::Max(FMath::Max3(2.0, time_to_dock, TurnSeconds), TravelSeconds);
    }

    const double Step = FMath::Max(Seconds, 0.0);
    const double NextTime = FMath::Min(OrionFinalElapsed + Step, OrionFinalDuration);
    const auto PositionAt = [&](double Elapsed)
    {
        const double Progress = FMath::SmoothStep(0.0, OrionFinalDuration, Elapsed);
        const FVector Start = ToLocal(Deck.StartPoint() - Carrier.GetLocation());
        const FVector Axis = (End - Start).GetSafeNormal();
        if (Axis.IsNearlyZero()) return FMath::Lerp(OrionFinalStart, End, Progress);
        // Capture the glide line early instead of carrying lateral error into the bay.
        const FVector Along = Axis * ((OrionFinalStart - End) | Axis);
        const FVector Offset = OrionFinalStart - End - Along;
        return End + Along * (1.0 - Progress) +
            Offset * (1.0 - FMath::SmoothStep(0.0, OrionFinalDuration * .4, Elapsed));
    };
    const FVector Current = PositionAt(OrionFinalElapsed);
    const FVector Position = Carrier.GetLocation() + ToWorld(Current);
    const double Turn = FMath::SmoothStep(0.0, OrionFinalDuration, OrionFinalElapsed);
    const FQuat Heading = FQuat::Slerp(OrionFinalHeading, DeckRotation, Turn);
    Camera Approach;
    Approach.LookAt(Position + ToWorld(Heading.GetForwardVector()), Position, ToWorld(Heading.GetUpVector()));
    ship->CloneCam(Approach);
    const FVector RelativeVelocity = Step > UE_DOUBLE_SMALL_NUMBER
        ? ToWorld(PositionAt(NextTime) - Current) / Step : FVector::ZeroVector;
    ship->SetVelocity(Carrier.GetVelocity() + RelativeVelocity);
    ship->SetThrottle(50.0);
    ship->SetAugmenter(false);
    ship->ExecFLCSFrame();

    const bool bAtStop = OrionFinalElapsed >= OrionFinalDuration;
    OrionFinalElapsed = NextTime;
    if (bAtStop && Deck.Dock(ship))
    {
        inbound->SetGuidedFinal(false);
        time_to_dock = 0.0;
    }
}

// +--------------------------------------------------------------------+

void
FighterAI::FindObjective()
{
    closeEscort = false;
    distance = 0;

    // ALWAYS complete initial launch navpt:
    if (!navpt) {
        navpt = ship->GetNextNavPoint();
        if (navpt && (navpt->GetAction() != EInstruction::Launch || navpt->GetStatus() == INSTRUCTION_STATUS::COMPLETE))
            navpt = 0;
    }

    if (navpt && navpt->GetAction() == EInstruction::Launch) {
        if (navpt->GetStatus() != INSTRUCTION_STATUS::COMPLETE) {
            FindObjectiveNavPoint();

            // transform into camera coords:
            objective = Transform(obj_w);
            ship->SetDirectorInfo("Launch");
            return;
        }
        else {
            navpt = 0;
        }
    }

    // runway takeoff:
    else if (takeoff) {
        obj_w = ship->GetLocation() + ship->GetHeading() * 10e3;
        obj_w.Y = ship->GetLocation().Y + 2e3;

        // transform into camera coords:
        objective = Transform(obj_w);
        ship->SetDirectorInfo("Takeoff");
        return;
    }

    // approaching a carrier or runway:
    else if (inbound) {
        FlightDeck* deck = inbound->GetDeck();

        if (!deck) {
            objective = FVector::ZeroVector;
            return;
        }

        // initial approach
        if (inbound->Approach() > 0 || !inbound->Cleared()) {
            obj_w = deck->ApproachPoint(inbound->Approach()) + inbound->Offset();

            distance = (obj_w - ship->GetLocation()).Size();

            // transform into camera coords:
            objective = Transform(obj_w);
            ship->SetDirectorInfo("Inbound");

            return;
        }

        // final approach
        else {
            ship->SetDirectorInfo("Finals");

            obj_w = inbound->FinalStart();
            if (inbound->Final()) {
                obj_w = deck->EndPoint();

                if (deck->OverThreshold(ship)) {
                    obj_w = deck->GetMountLocation();
                    over_threshold = true;
                }
            }

            distance = (obj_w - ship->GetLocation()).Size();

            // transform into camera coords:
            objective = Transform(obj_w);

            return;
        }
    }

    // not inbound yet, check for RTB order:
    else {
        Instruction* orders = (Instruction*)ship->GetRadioOrders();
        RadioMessageAction action = RadioMessageAction::NONE;

        if (orders)
            action = orders->GetRadioAction();

        if (navpt && action == RadioMessageAction::NONE) {
            FindObjectiveNavPoint();
            if (distance < 5e3 && !IsWaitingForTrainee(ship, navpt)) {
                action = LegacyAIParity::RecoveryAction(navpt->GetAction(),navpt->GetRadioAction());
            }
        }

        if ((action == RadioMessageAction::RTB ||
             action == RadioMessageAction::DOCK_WITH) && ship->CanBeginRecovery()) {

            Ship* controller = ship->GetController();

            if (orders && orders->GetRadioAction() == RadioMessageAction::DOCK_WITH && orders->GetTarget()) {
                controller = (Ship*)orders->GetTarget();
            }

            else if (navpt && LegacyAIParity::RecoveryAction(navpt->GetAction(),navpt->GetRadioAction()) == RadioMessageAction::DOCK_WITH && navpt->GetTarget()) {
                controller = (Ship*)navpt->GetTarget();
            }

            ReturnToBase(controller);

            if (rtb_code)
                return;
        }
    }

    Ship* Protected = ship->GetWard();
    auto* Task = ship->GetNextNavPoint();
    closeEscort = Protected && Protected != ship && !Protected->IsDead() && !Protected->IsDying() &&
        Protected->GetRegion() == ship->GetRegion() && Protected->GetIFF() == ship->GetIFF() &&
        !ship->IsAirborne() && !ship->HasNetworkPilot() && !inbound && !rtb_code && !farcaster &&
        ship->GetFlightPhase() == EOPSMode::ACTIVE && Task && Task->GetAction() == EInstruction::Escort;
    if (closeEscort)
    {
        const FVector Offset = ship->GetLocation() - Protected->GetLocation();
        const double Outward = Offset.GetSafeNormal() | (ship->GetVelocity() - Protected->GetVelocity());
        returningToWard = ShipTactics::RejoinEscort(Offset.Size()-Protected->GetNavigationHullRadius(), Outward, returningToWard);
        // Don't fly past an authorized gun opportunity while closing on station.
        // Keep the rejoin latch outside the normal patrol radius.
        if (returningToWard && target && target->GetType() == ESimObject::SHIP &&
            target->GetRegion() == ship->GetRegion() && ship->GetRegion() &&
            ship->GetRegion()->AllowsPatrolFire(*ship, target))
        {
            const Weapon* Gun = ship->GetPrimary();
            const FVector ToTarget = target->GetLocation() - ship->GetLocation();
            const double Gap = Offset.Size() - Protected->GetNavigationHullRadius();
            if (Gun && Gun->Design() && Gun->Enabled() && Gun->Ammo() &&
                Gun->CanTarget(uint32(static_cast<Ship*>(target)->GetClassification())) &&
                ToTarget.SizeSquared() < FMath::Square(double(Gun->Design()->max_range)) &&
                ShipTactics::CanCoverOnReturn(Gap, Outward, -Offset.GetSafeNormal() | ToTarget.GetSafeNormal()))
            {
                if (Gap < 3600.) returningToWard = false;
                FindObjectiveTarget(target);
                objective = AimTransform(obj_w);
                return;
            }
        }
        if (returningToWard || !target)
        {
            // Fly beside the predicted position, never directly at the hull.
            const double Side = element_index % 2 ? -1. : 1.;
            obj_w = Protected->GetLocation() + Protected->GetVelocity()*3. +
                Protected->GetCam().vrt()*Side*(850.+Protected->GetNavigationHullRadius());
            distance = FVector::Dist(obj_w,ship->GetLocation());
            objective = Transform(obj_w);
            ship->SetDirectorInfo("Cover ward");
            return;
        }
        // Generic retreat can replace the intercept and leave distance zero.
        FindObjectiveTarget(target);
        objective = AimTransform(obj_w);
        return;
    }
    returningToWard = false;
    ShipAI::FindObjective();
}

void
FighterAI::ReturnToBase(Ship* controller)
{
    rtb_code = 0;

    if (controller) {
        SimRegion* self_rgn = ship->GetRegion();
        SimRegion* rtb_rgn = controller->GetRegion();

        if (self_rgn && !rtb_rgn) {
            rtb_rgn = self_rgn;
        }

        if (self_rgn && rtb_rgn && self_rgn != rtb_rgn) {
            // is the carrier in orbit above us
            // (or on the ground below us)?

            if (rtb_rgn->GetOrbitalRegion()->Primary() ==
                self_rgn->GetOrbitalRegion()->Primary()) {

                FVector npt = rtb_rgn->GetLocation() - self_rgn->GetLocation();
                obj_w = OtherHand(npt);

                // distance from self to navpt:
                distance = (obj_w - ship->GetLocation()).Size();

                // transform into camera coords:
                objective = Transform(obj_w);

                if (rtb_rgn->IsAirSpace()) {
                    drop_state = -1;
                }
                else if (rtb_rgn->IsOrbital()) {
                    drop_state = 1;
                }

                rtb_code = 2;
            }

            // try to find a jumpgate that will take us home:
            else {
                QuantumDrive* qdrive = ship->GetQuantumDrive();
                const bool    use_farcaster = !qdrive ||
                    !qdrive->IsPowerOn() ||
                    qdrive->GetStatus() < SYSTEM_STATUS::DEGRADED;

                if (use_farcaster) {
                    if (!farcaster) {
                        ListIter<Ship> s = self_rgn->GetShips();
                        while (++s && !farcaster) {
                            if (s->GetFarcaster()) {
                                const Ship* dest = s->GetFarcaster()->GetDest();
                                if (dest && dest->GetRegion() == rtb_rgn) {
                                    farcaster = s->GetFarcaster();
                                }
                            }
                        }
                    }

                    if (farcaster) {
                        const FVector apt = farcaster->ApproachPoint(0);
                        const FVector npt = farcaster->StartPoint();
                        const double  r1 = (ship->GetLocation() - npt).Size();

                        if (r1 > 50e3) {
                            obj_w = apt;
                            distance = r1;
                            objective = Transform(obj_w);
                        }

                        else {
                            const double r2 = (ship->GetLocation() - apt).Size();
                            const double r3 = (npt - apt).Size();

                            if (r1 + r2 < 1.2 * r3) {
                                obj_w = npt;
                                distance = r1;
                                objective = Transform(obj_w);
                            }
                            else {
                                obj_w = apt;
                                distance = r2;
                                objective = Transform(obj_w);
                            }
                        }

                        rtb_code = 3;
                    }

                    // can't find a way back home, ignore the RTB order:
                    else {
                        ship->ClearRadioOrders();
                        rtb_code = 0;
                        return;
                    }
                }
                else if (qdrive) {
                    if (qdrive->ActiveState() == QuantumDrive::ACTIVE_READY) {
                        qdrive->SetDestination(rtb_rgn, controller->GetLocation());
                        qdrive->Engage();
                    }

                    rtb_code = 3;
                }
            }
        }

        else {
            obj_w = controller->GetLocation();

            distance = (obj_w - ship->GetLocation()).Size();

            // transform into camera coords:
            objective = Transform(obj_w);
            ship->SetDirectorInfo("AI Return-to-Base");

            rtb_code = 1;
        }
    }
}

// +--------------------------------------------------------------------+

void
FighterAI::FindObjectiveNavPoint()
{
    SimRegion* self_rgn = ship->GetRegion();
    SimRegion* nav_rgn = navpt->GetRegion();

    if (self_rgn && !nav_rgn) {
        nav_rgn = self_rgn;
        navpt->SetRegion(nav_rgn);
    }

    if (self_rgn && nav_rgn && self_rgn != nav_rgn) {
        if (nav_rgn->GetOrbitalRegion()->Primary() ==
            self_rgn->GetOrbitalRegion()->Primary()) {

            FVector npt = nav_rgn->GetLocation() - self_rgn->GetLocation();
            obj_w = OtherHand(npt);

            // distance from self to navpt:
            distance = (obj_w - ship->GetLocation()).Size();

            // transform into camera coords:
            objective = Transform(obj_w);

            if (nav_rgn->IsAirSpace()) {
                drop_state = -1;
            }
            else if (nav_rgn->IsOrbital()) {
                drop_state = 1;
            }

            return;
        }

        else {
            QuantumDrive* q = ship->GetQuantumDrive();

            if (q) {
                if (q->ActiveState() == QuantumDrive::ACTIVE_READY) {
                    q->SetDestination(navpt->GetRegion(), navpt->GetLocation());
                    q->Engage();
                    return;
                }
            }
        }
    }

    ShipAI::FindObjectiveNavPoint();

    if (self_rgn != nav_rgn || farcaster || !IsWaitingForTrainee(ship, navpt))
    {
        TrainingLoiterWaypoint = 0;
        return;
    }

    const int WaypointIndex = ship->GetElement()->GetNavIndex(navpt);
    constexpr double LoiterRadius = 1000.0;
    if (TrainingLoiterWaypoint != WaypointIndex && distance >= LoiterRadius)
        return;

    TrainingLoiterWaypoint = WaypointIndex;
    const FVector Center = obj_w;
    const FVector Offset = ship->GetLocation() - Center;
    FVector Radial = FVector(Offset.X, 0.0, Offset.Z).GetSafeNormal();
    if (Radial.IsNearlyZero())
        Radial = FVector::ForwardVector;
    const FVector Tangent(-Radial.Z, 0.0, Radial.X);
    obj_w = Center + (Radial + Tangent * 0.65).GetSafeNormal() * LoiterRadius;
    objective = Transform(obj_w);
    distance = FVector::Distance(obj_w, ship->GetLocation());
}

// +--------------------------------------------------------------------+

void FighterAI::FindObjectiveTarget(SimObject* Candidate)
{
    // Fixed guns inherit the firing ship's velocity. Keep the physical range for
    // collision avoidance and weapon gates, independent of the virtual aim point.
    if (ship && Candidate && Candidate == target && Candidate->GetType() == ESimObject::SHIP &&
        !ship->HasNetworkPilot() && !inbound && !farcaster && !rtb_code && !bracket)
    {
        Weapon* Gun = ship->GetPrimary();
        const WeaponDesign* Data = Gun ? Gun->Design() : nullptr;
        if (Data && Data->firing_cone < 10 * DEGREES && Gun->Velocity() > 0.)
        {
            const FVector R = Candidate->GetLocation() - ship->GetLocation();
            const FVector V = Candidate->GetVelocity() - ship->GetVelocity();
            const double T = ShipTactics::LeadSeconds(R.SizeSquared(), R | V, V.SizeSquared(),
                                                     Gun->Velocity(), Data->max_range);
            if (T > 0.)
            {
                navpt = nullptr;
                distance = R.Size();
                obj_w = Candidate->GetLocation() + V * T;
                return;
            }
        }
    }
    ShipAI::FindObjectiveTarget(Candidate);
}

FVector
FighterAI::ClosingVelocity()
{
    if (ship) {
        WeaponDesign* wep_design = ship->GetPrimaryDesign();

        if (target && wep_design) {
            FVector aim_vec = ship->GetHeading().GetSafeNormal();
            const FVector shot_vel = ship->GetVelocity() + aim_vec * wep_design->speed;
            return shot_vel - target->GetVelocity();
        }

        else if (target) {
            return ship->GetVelocity() - target->GetVelocity();
        }

        else {
            return ship->GetVelocity();
        }
    }

    return FVector(1, 0, 0);
}

// +--------------------------------------------------------------------+

void
FighterAI::Navigator()
{
    go_manual = false;

    if (takeoff) {
        accumulator.Clear();
        magnitude = 0;
        brakes = 0;
        z_shift = 0;

        Accumulate(SeekTarget());
        HelmControl();
        ThrottleControl();
        ship->ExecFLCSFrame();
        return;
    }

    SimElement* elem = ship->GetElement();

    if (elem) {
        Ship* lead = elem->GetShip(1);

        if (lead && lead != ship) {
            if (lead->IsDropping() && !ship->IsDropping()) {
                ship->DropOrbit();
                // careful: this object has just been deleted!
                return;
            }

            if (lead->IsAttaining() && !ship->IsAttaining()) {
                ship->MakeOrbit();
                // careful: this object has just been deleted!
                return;
            }
        }

        else {
            if (drop_state < 0) {
                ship->DropOrbit();
                // careful: this object has just been deleted!
                return;
            }

            if (drop_state > 0) {
                ship->MakeOrbit();
                // careful: this object has just been deleted!
                return;
            }
        }
    }

    EInstruction order = EInstruction::Vector;

    if (navpt)
        order = navpt->GetAction();

    if (rtb_code == 1 && navpt && navpt->GetStatus() < INSTRUCTION_STATUS::SKIPPED &&
        !inbound && distance < 35e3) { // (this should be distance to the ship)

        if (order == EInstruction::RTB) {
            Ship* controller = ship->GetController();
            Hangar* hangar = controller ? controller->GetHangar() : 0;

            if (hangar && hangar->CanStow(ship)) {
                for (int i = 0; i < elem->GetNumShips(); i++) {
                    Ship* s = elem->GetShip(i + 1);

                    if (s && s->GetDirector() && s->GetDirector()->GetType() >= ESteerAIType::FIGHTER)
                        RadioTraffic::SendQuickMessage(s, RadioMessageAction::CALL_INBOUND);
                }

                if (element_index == 1)
                    ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
            }

            else {
                if (element_index == 1) {
                    UE_LOG(LogTemp, Warning,
                        TEXT("WARNING: FighterAI NAVPT RTB, but no controller or hangar found for ship '%s'"),
                        ship ? ANSI_TO_TCHAR(ship->GetName()) : TEXT("null"));
                    ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::SKIPPED);
                }
            }
        }

        else {
            Ship* dock_target = (Ship*)navpt->GetTarget();
            if (dock_target) {
                for (int i = 0; i < elem->GetNumShips(); i++) {
                    Ship* s = elem->GetShip(i + 1);

                    if (s) {
                        RadioMessage* msg = new RadioMessage(dock_target, s, RadioMessageAction::CALL_INBOUND);
                        RadioTraffic::Transmit(msg);
                    }
                }

                if (element_index == 1)
                    ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
            }

            else {
                if (element_index == 1) {
                    UE_LOG(LogTemp, Warning,
                        TEXT("WARNING: FighterAI NAVPT DOCK, but no dock target found for ship '%s'"),
                        ship ? ANSI_TO_TCHAR(ship->GetName()) : TEXT("null"));
                    ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::SKIPPED);
                }
            }
        }
    }

    if (target)
        ship->SetDirectorInfo("Seek Target");

    accumulator.Clear();
    magnitude = 0;
    brakes = 0;
    z_shift = 0;

    hold = false;
    if ((ship->GetElement() && ship->GetElement()->GetHoldTime() > 0) ||
        (navpt && navpt->GetStatus() == INSTRUCTION_STATUS::COMPLETE && navpt->GetHoldTime() > 0))
        hold = true;

    if (ship->IsAirborne() && ship->GetFlightPhase() == EOPSMode::ACTIVE &&
        !(inbound && inbound->Final()))
    {
        constexpr double Clearance = 2500.0;
        constexpr double RecoveryLeadSeconds = 6.0;
        const double VerticalSpeed = ship->GetVelocity().Y;
        const double ProjectedClearance = ship->GetAltitudeAGL() +
            FMath::Min(0.0, VerticalSpeed) * RecoveryLeadSeconds;
        if (ProjectedClearance < Clearance)
        {
            const Camera& Frame = ship->GetCam();
            const double Bank = FMath::Atan2(Frame.vrt().Y, Frame.vup().Y);
            const double Pitch = FMath::Asin(FMath::Clamp(Frame.vpn().Y, -1.0, 1.0));
            constexpr double ClimbPitch = 15.0 * DEGREES;

            ship->SetDirectorInfo("Terrain recovery");
            ship->ApplyRoll(FMath::Clamp(-Bank, -1.0, 1.0));
            ship->ApplyYaw(0.0);
            // Recover roll first when inverted so pitch does not point into terrain.
            ship->ApplyPitch(Frame.vup().Y > 0.0
                ? FMath::Clamp((Pitch - ClimbPitch) * 3.0, -1.0, 1.0) : 0.0);
            ship->SetTransX(0.0);
            ship->SetTransY(0.0);
            ship->SetTransZ(0.0);
            ship->SetThrottle(100);
            ship->SetFLCSMode(EFLCSMode::AUTO);
            AdjustDefenses();
            ship->ExecFLCSFrame();
            return;
        }
    }

    if (ship->GetMissionClockMS() < 10000) {
        if (ship->IsAirborne())
            Accumulate(SeekTarget());
    }

    else if ((farcaster && distance < 20e3) || (inbound && inbound->Final())) {
        Accumulate(SeekTarget());
    }

    else {
        if (!ship->IsAirborne() || ship->GetAltitudeAGL() > 100)
            ship->RaiseGear();

        Accumulate(AvoidTerrain());
        Steer avoid = AvoidCollision();

        if (other && inbound && inbound->GetDeck() && inbound->Cleared()) {
            if (other != (SimObject*)inbound->GetDeck()->GetCarrier())
                Accumulate(avoid);
        }
        else {
            Accumulate(avoid);
        }

        if (!too_close && !hold && !terrain_warning) {
            Accumulate(SeekTarget());
            Accumulate(EvadeThreat());
        }
    }

    HelmControl();
    ThrottleControl();
    FireControl();
    AdjustDefenses();

    ship->ExecFLCSFrame();
}

// +--------------------------------------------------------------------+

void
FighterAI::HelmControl()
{
    Camera* cam = ((Camera*)&(ship->GetCam()));
    FVector vrt = cam->vrt();
    double  deflection = vrt.Y;
    double  theta = 0;
    bool    formation = element_index > 1;
    bool    station_keeping = distance < 0;
    bool    inverted = cam->vup().Y < -0.5;
    Ship* ward = ship->GetWard();

    if (takeoff || inbound || station_keeping)
        formation = false;

    if (takeoff || navpt || farcaster || patrol || inbound || rtb_code || target || ward || threat || formation) {
        // are we being asked to flee?
        if (FMath::Abs(accumulator.yaw) == 1.0 && accumulator.pitch == 0.0) {
            accumulator.pitch = -0.7f;
            accumulator.yaw *= 0.25f;

            if (ship->IsAirborne() && ship->GetFlightModel() == 0)
                accumulator.pitch = -0.45f;

            // low ai -> lower turning rate
            accumulator.pitch += 0.1f * (2 - ai_level);
        }

        if (FMath::Abs(accumulator.yaw) > 0.5 && FMath::Abs(accumulator.pitch) < 0.1)
            accumulator.pitch -= 0.1f;

        const bool ReturnTurn = inbound && !inbound->Final() && ship->IsAutoLandEngaged() &&
            !ship->IsAirborne() && ship->GetFlightModel()==Ship::FM_ARCADE &&
            !too_close && !terrain_warning && !threat && !threat_missile;
        const double Gain = ReturnTurn ? FAutoSpeedControl::ReturnTurnScale(accumulator.pitch, accumulator.yaw*.2) : 1.;
        ship->ApplyRoll(accumulator.yaw * -.7 * Gain);
        ship->ApplyYaw(accumulator.yaw * .2 * Gain);
        ship->ApplyPitch(accumulator.pitch * Gain);
    }

    else {
        ship->SetDirectorInfo("AI Station-Keeping");
        station_keeping = true;

        // go into a slow orbit if airborne:
        if (ship->IsAirborne() && ship->GetClassification() < CLASSIFICATION::LCA) {
            accumulator.brake = 0.2;
            accumulator.stop = 0;

            const double compass_pitch = ship->GetCompassPitch();
            const double desired_bank = -PI / 4;
            const double current_bank = asin(deflection);
            const double theta_local = desired_bank - current_bank;
            ship->ApplyRoll(theta_local);

            const double coord_pitch = compass_pitch - 0.2 * FMath::Abs(current_bank);
            ship->ApplyPitch(coord_pitch);
        }
        else {
            accumulator.brake = 1;
            accumulator.stop = 1;
        }
    }

    // if not turning, roll to orient with world coords:
    if (ship->Design()->auto_roll > 0) {
        if (FMath::Abs(accumulator.pitch) < 0.1 && FMath::Abs(accumulator.yaw) < 0.25) {
            // zolon spiral behavior:
            if (ship->Design()->auto_roll > 1) {
                if ((element_index + (static_cast<int32>(ship->GetMissionClock() * 1000.0) >> 10)) & 0x4)
                    ship->ApplyRoll(0.60);
                else
                    ship->ApplyRoll(-0.35);
            }

            // normal behavior - roll to upright:
            else if (FMath::Abs(deflection) > 0.1 || inverted) {
                const double theta_roll = asin(deflection / vrt.Size()) * 0.5;
                ship->ApplyRoll(-theta_roll);
            }
        }
    }

    // if not otherwise occupied, pitch to orient with world coords:
    if (station_keeping && (!ship->IsAirborne() || ship->GetClassification() < CLASSIFICATION::LCA)) {
        const FVector heading = ship->GetHeading();
        const double  pitch_deflection = heading.Y;

        if (FMath::Abs(pitch_deflection) > 0.05) {
            const double rho = asin(pitch_deflection) * 3;
            ship->ApplyPitch(rho);
        }
    }

    ship->SetTransX(0);
    ship->SetTransY(0);
    ship->SetTransZ(z_shift * ship->Design()->trans_z);
    ship->SetFLCSMode(go_manual ? EFLCSMode::MANUAL : EFLCSMode::AUTO);
}

void
FighterAI::ThrottleControl()
{
    SimElement* elem = ship ? ship->GetElement() : nullptr;
    const double ship_speed = ship ? (ship->GetVelocity() | ship->GetHeading()) : 0.0; // dot product
    double desired = 1000.0;
    bool formation = element_index > 1;
    const bool station_keeping = distance < 0.0;
    bool augmenter = false;
    Ship* ward = ship ? ship->GetWard() : nullptr;

    if (!ship)
        return;

    if (inbound || station_keeping)
        formation = false;

    // LAUNCH / TAKEOFF
    if (ship->GetMissionClockMS() < 10000) {
        formation = false;
        throttle = 100.0;
        brakes = 0.0;
    }

    // RUNWAY APPROACH
    else if (inbound && inbound->Cleared() && ship->IsAirborne()) {
        desired = inbound->RestrictedApproach() ? SurfaceFlight::TrafficSpeed : distance > 25.0e3 ? 750.0 : 300.0;
        if (Ship::GetFlightModel() == Ship::FM_ARCADE && ship->GetVLimit() > 0.0)
            desired = FMath::Min(desired, ship->GetVLimit());
        const bool PatternTrim = inbound->IsLocalCircuit() && !ship->IsInCombat() &&
            inbound->GetDeck() && SurfaceFlight::UsesFighterPattern(ship->GetClassification());
        if (PatternTrim)
        {
            // Reserve braking room for the flare. Plan for a mean 2 m/s^2
            // along the shortest final, allowing the 400 m capture tolerance.
            const double Available = FMath::Max(0., FVector::Distance(inbound->FinalStart(),
                inbound->GetDeck()->EndPoint())-400.);
            desired = FMath::Min(desired,FMath::Sqrt(50.*50.+2.*2.*Available));
        }
        // A high-gain throttle step hunts against the drive spool. Trim the
        // request using the predicted settled speed before the next turn.
        const auto Control = PatternTrim
            ? FAutoSpeedControl::ReturnCruise(desired,ship->GetVelocity().Size(),
                ship->GetThrottleRequest(),approach_frame_seconds,
                SSWReturnCruise::SettledSpeed(*ship,approach_frame_seconds))
            : FAutoSpeedControl::Step(desired, ship_speed, old_throttle,
                approach_frame_seconds, 20.0, 0.25);
        throttle = Control.Throttle;
        brakes = Control.Brake;
    }

    // STATION KEEPING
    else if (station_keeping) {
        // go into a slow orbit if airborne:
        if (ship->IsAirborne() && ship->GetClassification() < CLASSIFICATION::LCA) {
            throttle = 30.0;
            brakes = 0.0;
        }
        else {
            throttle = 0.0;
            brakes = 1.0;
        }
    }

    // TRY TO STAY AIRBORNE
    else if (ship->IsAirborne() && ship_speed < 250.0 && ship->GetClassification() < CLASSIFICATION::LCA) {
        throttle = 100.0;
        brakes = 0.0;

        if (ship_speed < 200.0)
            augmenter = true;
    }

    // INBOUND
    else if (inbound) {
        const auto* Deck = inbound->GetDeck();
        const auto* Carrier = Deck ? Deck->GetCarrier() : nullptr;
        const bool bAirborne = ship->IsAirborne();
        desired = distance > 25.0e3 ? 750.0 : bAirborne ? 300.0 : inbound->Final() ? 75.0 : 250.0;
        if (inbound->Approach() == 0 && !inbound->Cleared() && distance < 2000.0 && !bAirborne)
            desired = 0.0;
        if (Ship::GetFlightModel() == Ship::FM_ARCADE && ship->GetVLimit() > 0.0)
            desired = FMath::Min(desired, ship->GetVLimit());

        const FVector RelativeVelocity = ship->GetVelocity() -
            (Carrier ? Carrier->GetVelocity() : FVector::ZeroVector);
        const double Closing = RelativeVelocity | ship->GetHeading();
        const bool bAutoReturn = !bAirborne && ship->IsAutoLandEngaged();
        const auto Control = bAutoReturn && Ship::GetFlightModel() == Ship::FM_ARCADE &&
            ship->GetClassification() < CLASSIFICATION::LCA && desired >= 250. && !inbound->Final()
            ? FAutoSpeedControl::ReturnCruise(desired, Closing, ship->GetThrottleRequest(), approach_frame_seconds,
                SSWReturnCruise::SettledSpeed(*ship, approach_frame_seconds,
                    Carrier ? (Carrier->GetVelocity() | ship->GetHeading()) : 0.))
            : bAutoReturn
            ? FAutoSpeedControl::ReturnStep(desired, Closing, ship->GetThrottleRequest(), approach_frame_seconds, .25)
            : FAutoSpeedControl::Step(desired, Closing, old_throttle, approach_frame_seconds, bAirborne ? 20.0 : 0.0, 0.25);
        throttle = Control.Throttle;
        brakes = Control.Brake;
    }

    // RTB / FARCASTER
    else if (rtb_code || farcaster) {
        desired = 750.0;

        if (threat || threat_missile) {
            throttle = 100.0;

            if (!threat_missile && ship->GetFuelLevel() > 15.0)
                augmenter = true;
        }

        else {
            throttle = 0.0;

            if (ship_speed > desired + 5.0)
                brakes = 0.25;

            else if (Ship::GetFlightModel() > 0) {
                throttle = old_throttle + 1.0;
            }

            else if (ship_speed < 0.85 * desired) {
                throttle = 100.0;

                if (ship_speed < 0.0 && ship->GetFuelLevel() > 10.0)
                    augmenter = true;
            }

            else if (ship_speed < desired - 5.0) {
                throttle = 30.0;
            }
        }
    }

    // RUN AWAY
    else if (evading) {
        throttle = 100.0;

        if (!threat_missile && ship->GetFuelLevel() > 15.0)
            augmenter = true;
    }

    else if (closeEscort && ward) {
        const FVector Relative = ship->GetLocation() - ward->GetLocation();
        const double Radial = Relative.GetSafeNormal() | (ship->GetVelocity()-ward->GetVelocity());
        const bool Outbound = Relative.Size() > 1800. && Radial > 40.;
        desired = objective.Z < 0. || Outbound ? 95. : returningToWard ? 360. :
            target ? FMath::Clamp(distance*.09,110.,300.) :
            FMath::Clamp(ward->GetVelocity().Size()+distance*.10,50.,300.);
        const auto Control = FAutoSpeedControl::Step(desired, ship_speed, old_throttle, approach_frame_seconds, 0., .25);
        throttle = Control.Throttle;
        brakes = Control.Brake;
    }

    // PATROL AND FORMATION
    else if (!navpt && !target && !ward) {
        if (!elem || !formation) { // element lead
            if (patrol) {
                desired = 250.0;

                if (distance > 10e3)
                    desired = 750.0;

                if (ship_speed > desired + 5.0) {
                    brakes = 0.25;
                    throttle = old_throttle - 5.0;
                }

                else if (ship_speed < 0.85 * desired) {
                    throttle = 100.0;

                    if (ship_speed < 0.0 && ship->GetFuelLevel() > 10.0)
                        augmenter = true;
                }

                else if (ship_speed < desired - 5.0) {
                    throttle = old_throttle + 5.0;
                }
            }

            else {
                throttle = 35.0;

                if (threat)
                    throttle = 100.0;

                brakes = accumulator.brake;

                if (brakes > 0.1)
                    throttle = 0.0;
            }
        }

        else { // wingman
            Ship* lead = elem ? elem->GetShip(1) : nullptr;
            const double zone = ship->GetRadius() * 3.0;

            if (lead)
                desired = (lead->GetVelocity() | lead->GetHeading());

            // An explicit regroup must close on the slot even when the gap is mostly lateral.
            if (form_up && lead && distance > 10e3 && objective.Z > 0.0) {
                throttle = 100.0;
                brakes = 0.0;
            }

            // try to prevent porpoising near the formation
            else if (FMath::Abs(slot_dist) < distance / 4.0) {
                throttle = old_throttle;
            }

            else if (slot_dist > zone * 2.0) {
                throttle = 100.0;

                if (objective.Z > 10e3 && ship_speed < desired && ship->GetFuelLevel() > 25.0)
                    augmenter = true;
            }

            else if (slot_dist > zone) {
                throttle = lead ? (lead->GetThrottle() + 10.0) : old_throttle;
            }

            else if (slot_dist < -zone * 2.0) {
                throttle = old_throttle - 10.0;
                brakes = 1.0;
            }

            else if (slot_dist < -zone) {
                throttle = old_throttle;
                brakes = 0.5;
            }

            else if (lead) {
                const double lv = lead->GetVelocity().Size();
                const double sv = ship_speed;
                const double dv = lv - sv;
                double dt = 0.0;

                if (dv > 0.0)       dt = dv * 1e-5 * frame_time;
                else if (dv < 0.0)  dt = dv * 1e-2 * frame_time;

                throttle = old_throttle + dt;
            }

            else {
                throttle = old_throttle;
            }
        }
    }

    // TARGET/WARD/NAVPOINT SEEKING
    else {
        throttle = old_throttle;

        if (target) {
            desired = 1250.0;

            if (ai_level < 1) {
                throttle = 70.0;
            }

            else if (ship->IsAirborne()) {
                throttle = 100.0;

                if (!threat_missile && FMath::Abs(objective.Z) > 6e3 && ship->GetFuelLevel() > 25.0)
                    augmenter = true;
            }

            else {
                throttle = 100.0;

                if (objective.Z > 20e3 && ship_speed < desired && ship->GetFuelLevel() > 35.0)
                    augmenter = true;

                else if (objective.Z > 0.0 && objective.Z < 10e3)
                    throttle = 50.0;
            }
        }

        else if (ward) {
            const double d = (ship->GetLocation() - ward->GetLocation()).Size();

            if (d > 5000.0) {
                throttle = (ai_level < 1) ? 50.0 : 80.0;
            }
            else {
                const double speed = ward->GetVelocity().Size();

                if (speed > 0.0) {
                    if (ship_speed > speed) {
                        throttle = old_throttle - 5.0;
                        brakes = 0.25;
                    }
                    else if (ship_speed < speed - 10.0) {
                        throttle = old_throttle + 1.0;
                    }
                }
            }
        }

        else if (navpt) {
            desired = navpt->GetSpeed();

            if (hold) {
                // go into a slow orbit if airborne:
                if (ship->IsAirborne() && ship->GetClassification() < CLASSIFICATION::LCA) {
                    throttle = 25.0;
                    brakes = 0.0;
                }
                else {
                    throttle = 0.0;
                    brakes = 1.0;
                }
            }

            else if (desired > 0.0) {
                if (ship_speed > desired) {
                    throttle = old_throttle - 5.0;
                    brakes = 0.25;
                }

                else if (ship_speed < 0.85 * desired) {
                    throttle = 100.0;

                    if ((ship->IsAirborne() || ship_speed < 0.35 * desired) && ship->GetFuelLevel() > 30.0)
                        augmenter = true;
                }

                else if (ship_speed < desired - 10.0) {
                    throttle = old_throttle + 1.0;
                }

                else if (Ship::GetFlightModel() > 0) {
                    throttle = old_throttle;
                }
            }
        }

        else {
            throttle = 0.0;
            brakes = 1.0;
        }
    }

    // clamp / floor behavior (preserve original semantics)
    if (ship->IsAirborne() && throttle < 20.0 && ship->GetClassification() < CLASSIFICATION::LCA)
        throttle = 20.0;
    else if (ship->Design()->auto_roll > 1 && throttle < 5.0)
        throttle = 5.0;
    else if (throttle < 0.0)
        throttle = 0.0;

    old_throttle = throttle;

    ship->SetThrottle(throttle);
    ship->SetAugmenter(augmenter);

    if (accumulator.stop && ship->GetFLCS() != nullptr) {
        ship->GetFLCS()->FullStop();
    }

    else if (inbound && brakes <= 0.0 && ship->GetEMCON() >= 2 && ship->GetFuelLevel() >= 10.0)
        ship->SetTransY(0.0);

    else if (ship_speed > 1.0 && brakes > 0.0)
        ship->SetTransY(-brakes * ship->Design()->trans_y);

    else if (throttle > 10.0 && (ship->GetEMCON() < 2 || ship->GetFuelLevel() < 10.0))
        ship->SetTransY(ship->Design()->trans_y);
}

Steer
FighterAI::AvoidTerrain()
{
    Steer avoid;

    terrain_warning = false;

    if (!ship || !ship->GetRegion() || !ship->GetRegion()->IsActive() ||
        (navpt && navpt->GetAction() == EInstruction::Launch)) {
        return avoid;
    }

    if (ship->IsAirborne() && ship->GetFlightPhase() == EOPSMode::ACTIVE) {
        // too high?
        if (ship->GetAltitudeMSL() > 25e3) {
            if (!navpt || (navpt->GetRegion() == ship->GetRegion() && navpt->GetLocation().Y < 27e3)) {
                terrain_warning = true;
                ship->SetDirectorInfo("Too High");

                // where will we be?
                const FVector SelfPt = ship->GetLocation() + ship->GetVelocity() + FVector(0.0, -15e3, 0.0);

                // transform into camera coords:
                const FVector Obj = Transform(SelfPt);

                // head down!
                avoid = Seek(Obj);
            }
        }

        // too low?
        else if (ship->GetAltitudeAGL() < 2500) {
            terrain_warning = true;
            ship->SetDirectorInfo("Too Low");

            // way too low?
            if (ship->GetAltitudeAGL() < 1500) {
                ship->SetDirectorInfo("Way Too Low!");
                target = nullptr;
                drop_time = 5.0;
            }

            // where will we be?
            const FVector SelfPt = ship->GetLocation() + ship->GetVelocity() + FVector(0.0, 10e3, 0.0);

            // transform into camera coords:
            const FVector Obj = Transform(SelfPt);

            // pull up!
            avoid = Seek(Obj);
        }
    }

    return avoid;
}

// +--------------------------------------------------------------------+

Steer
FighterAI::SeekTarget()
{
    if (ship->GetFlightPhase() < EOPSMode::ACTIVE)
        return Seek(objective);

    Ship* ward = ship->GetWard();

    if ((!target && !ward && !navpt && !farcaster && !patrol && !inbound && !rtb_code) ||
        ship->GetMissionClockMS() < 10000) {
        if (element_index > 1) {
            // break formation if threatened:
            if (threat_missile)
                return Steer();

            else if (threat && !form_up)
                return Steer();

            // otherwise, keep in formation:
            return SeekFormationSlot();
        }

        return Steer();
    }

    if (closeEscort && (returningToWard || !target))
        return Seek(objective);

    if (patrol) {
        Steer result = Seek(objective);
        ship->SetDirectorInfo("AI Seek Patrol Point");

        if (distance < 10 * self->GetRadius()) {
            patrol = 0;
            result.brake = 1;
            result.stop = 1;
        }

        return result;
    }

    if (inbound) {
        Steer result = Seek(objective);

        if (over_threshold && objective.Z < 0) {
            result = Steer();
            result.brake = 1;
            result.stop = 1;
        }
        else {
            ship->SetDirectorInfo("AI Seek Inbound");

            // approach legs:
            if (inbound->Approach() > 0) {
                if (distance < (inbound->IsLocalCircuit() ? 550. : 20 * self->GetRadius()))
                    inbound->SetApproach(inbound->Approach() - 1);
            }

            // marshall point and finals:
            else {
                if (inbound->Cleared() && distance < (inbound->IsLocalCircuit() ? 400. : 10 * self->GetRadius())) {
                    if (!inbound->Final()) {
                        time_to_dock = TIME_TO_DOCK;

                        FlightDeck* deck = inbound->GetDeck();
                        if (deck) {
                            const double TotalDist = (deck->EndPoint() - deck->StartPoint()).Size();
                            const double CurrentDist = (deck->EndPoint() - ship->GetLocation()).Size();

                            if (TotalDist > 1e-3)
                                time_to_dock *= (CurrentDist / TotalDist);
                        }

                        if (deck && ship->IsAirborne() && deck->GetCarrier()->IsGroundUnit())
                        {
                            RunwayStart = ship->GetLocation();
                            RunwayElapsed = 0.;
                            RunwayDirection = ship->GetVelocity().GetSafeNormal();
                            RunwayEntrySpeed = FMath::Clamp(ship->GetVelocity().Size(), 50.,
                                inbound->RestrictedApproach() ? SurfaceFlight::TrafficSpeed : 300.);
                            UE_LOG(LogTemp,Display,TEXT("Runway final entry=%.2f start=%s"),RunwayEntrySpeed,*RunwayStart.ToString());
                            inbound->SetGuidedFinal(true);
                        }
                        RadioTraffic::SendQuickMessage(ship, RadioMessageAction::CALL_FINALS);
                    }

                    inbound->SetFinal(true);
                    if (const FlightDeck* Deck = inbound->GetDeck(); Deck && !ship->IsAirborne() && (Deck->HasRecoveryDoorStop() || (Deck->GetCarrier() && TrainingCarrier::HasThroughDeck(*Deck->GetCarrier()))))
                        inbound->SetGuidedFinal(true);
                    if (!ship->IsAutoLandEngaged()) ship->LowerGear();
                    result.brake = 1;
                    result.stop = 1;
                }

                else if (!inbound->Cleared() && distance < 2000) {
                    ship->SetDirectorInfo("AI Hold Final");
                    result = Steer();
                    result.brake = 1;
                    result.stop = 1;
                }
            }
        }

        return result;
    }

    else if (rtb_code) {
        return Seek(objective);
    }

    SimObject* tgt = target;

    if (ward && !tgt)
        tgt = ward;

    if (tgt && too_close == tgt->GetIdentity()) {
        drop_time = 4.0;
        return Steer();
    }

    else if (navpt && navpt->GetAction() == EInstruction::Launch) {
        ship->SetDirectorInfo("Launch");
        return Seek(objective);
    }

    else if (farcaster) {
        // wingmen should:
        if (element_index > 1)
            return SeekFormationSlot();

        ship->SetDirectorInfo("Seek Farcaster");
        return Seek(objective);
    }

    else if (drop_time > 0.0) {
        return Steer();
    }

    if (tgt) {
        const double basis = self->GetRadius() + tgt->GetRadius();
        const double gap = distance - basis;

        // target behind:
        if (objective.Z < 0) {
            // Turn back onto a fighter after a merge once clear of the pass.
            // Retain the long setup for capital strikes and formation keeping.
            if (target && target->GetType() == ESimObject::SHIP && !ship->IsAirborne() &&
                !static_cast<Ship*>(target)->IsStarship() && !static_cast<Ship*>(target)->IsStatic() &&
                gap > FMath::Max(1250., 4. * basis))
                return Seek(objective);

            // leave some room for an attack run:
            if (gap < 8000) {
                Steer s;

                s.pitch = -0.1;
                if (objective.X > 0) s.yaw = 0.1;
                else                 s.yaw = -0.1;

                return s;
            }

            // start the attack run:
            return Seek(objective);
        }

        // target in front:
        else {
            if (tgt->GetType() == ESimObject::SHIP) {
                Ship* tgt_ship = (Ship*)tgt;

                // capital target strike:
                if (tgt_ship->IsStatic()) {
                    if (gap < 2500)
                        return Flee(objective);
                }

                else if (tgt_ship->IsStarship()) {
                    if (gap < 1000)
                        return Flee(objective);

                    else if (ship->GetFlightModel() == Ship::FM_STANDARD && gap < 20e3)
                        go_manual = true;
                }
            }

            // fighter melee:
            if ((tgt->GetVelocity() | ship->GetVelocity()) < 0) {
                // head-to-head pass:
                if (gap < 1250)
                    return Flee(objective);
            }

            else if (gap < 250) {
                return Steer();
            }

            ship->SetDirectorInfo("Seek Target");
            return Seek(objective);
        }
    }

    if (navpt) {
        ship->SetDirectorInfo("Seek Navpoint");
    }

    return Seek(objective);
}

// +--------------------------------------------------------------------+

Steer
FighterAI::SeekFormationSlot()
{
    Steer s;

    // advance memory pipeline:
    az[2] = az[1]; az[1] = az[0];
    el[2] = el[1]; el[1] = el[0];

    SimElement* elem = ship->GetElement();
    Ship* lead = elem ? elem->GetShip(1) : nullptr;

    if (lead) {
        SimRegion* self_rgn = ship->GetRegion();
        SimRegion* lead_rgn = lead->GetRegion();

        if (self_rgn != lead_rgn) {
            QuantumDrive* qdrive = ship->GetQuantumDrive();
            const bool use_farcaster = !qdrive || !qdrive->IsPowerOn() || qdrive->GetStatus() < SYSTEM_STATUS::DEGRADED;

            if (use_farcaster) {
                FindObjectiveFarcaster(self_rgn, lead_rgn);
            }
            else if (qdrive) {
                if (qdrive->ActiveState() == QuantumDrive::ACTIVE_READY) {
                    qdrive->SetDestination(lead_rgn, lead->GetLocation());
                    qdrive->Engage();
                }
            }
        }
    }

    // do station keeping?
    if (lead && distance < ship->GetRadius() * 10 && lead->GetVelocity().Size() < 50) {
        distance = -1;
        return s;
    }

    // approach
    if (objective.Z > ship->GetRadius() * -4) {
        az[0] = atan2(FMath::Abs(objective.X), objective.Z) * 50.0;
        el[0] = atan2(FMath::Abs(objective.Y), objective.Z) * 50.0;

        if (objective.X < 0) az[0] = -az[0];
        if (objective.Y > 0) el[0] = -el[0];

        s.yaw = az[0] - seek_damp * (az[1] + az[2] * 0.5);
        s.pitch = el[0] - seek_damp * (el[1] + el[2] * 0.5);
    }

    // reverse
    else {
        s.yaw = (objective.X > 0) ? 1.0 : -1.0;
        s.pitch = -objective.Y * 0.5;
    }

    seeking = 1;
    ship->SetDirectorInfo("AI Seek Formation");

    return s;
}

// +--------------------------------------------------------------------+

Steer
FighterAI::Seek(const Point& point)
{
    Steer s;

    // advance memory pipeline:
    az[2] = az[1]; az[1] = az[0];
    el[2] = el[1]; el[1] = el[0];

    // approach
    if (point.Z > 0.0) {
        az[0] = atan2(FMath::Abs(point.X), point.Z) * seek_gain;
        el[0] = atan2(FMath::Abs(point.Y), point.Z) * seek_gain;

        if (point.X < 0) az[0] = -az[0];
        if (point.Y > 0) el[0] = -el[0];

        s.yaw = az[0] - seek_damp * (az[1] + az[2] * 0.5);
        s.pitch = el[0] - seek_damp * (el[1] + el[2] * 0.5);

        // pull up:
        if (ship->IsAirborne() && point.Y > 5e3)
            s.pitch = -1.0;
    }

    // reverse
    else {
        if (ship->IsAirborne()) {
            // pull up:
            if (point.Y > 5e3) {
                s.pitch = -1.0;
            }

            // head down:
            else if (point.Y < -5e3) {
                s.pitch = 1.0;
            }

            // level turn:
            else {
                s.yaw = (point.X > 0) ? 1.0 : -1.0;
                s.brake = 0.5;
            }
        }

        else {
            s.yaw = (point.X > 0) ? 1.0 : -1.0;
        }
    }

    seeking = 1;

    return s;
}

// +--------------------------------------------------------------------+

Steer
FighterAI::EvadeThreat()
{
    // MISSILE THREAT REACTION:
    if (threat_missile) {
        evading = true;
        SetTarget(nullptr);
        drop_time = 3.0 * (3 - ai_level) * RosterPilotTimingScale(*ship);

        // dropped a decoy for this missile yet?
        if (decoy_missile != threat_missile) {
            ship->FireDecoy();
            decoy_missile = threat_missile;
        }

        // beam the missile:
        ship->SetDirectorInfo("AI Evade Missile");

        FVector BeamLine = FVector::CrossProduct(threat_missile->GetVelocity(), FVector(0.0, 1.0, 0.0));
        BeamLine.Normalize();
        BeamLine *= 1e6;

        FVector EvadeW1 = threat_missile->GetLocation() + BeamLine;
        FVector EvadeW2 = threat_missile->GetLocation() - BeamLine;

        const double D1 = (EvadeW1 - ship->GetLocation()).Size();
        const double D2 = (EvadeW2 - ship->GetLocation()).Size();

        const FVector EvadeP = (D1 > D2) ? Transform(EvadeW1) : Transform(EvadeW2);
        return Seek(EvadeP);
    }

    // Missile and collision avoidance still take priority. Avoid a continuous
    // full-augmenter break and repeated target drops under fighter gunfire.
    if (closeEscort && threat && !static_cast<Ship*>(threat)->IsStarship())
        return Steer();

    // GENERAL THREAT EVASION:
    if (threat && !form_up) {
        double threat_range = 20e3;

        Ship* threat_ship = (Ship*)threat;
        const double threat_dist = (threat->GetLocation() - ship->GetLocation()).Size();

        if (threat_ship->IsStarship()) {
            threat_range = CalcDefensePerimeter(threat_ship);
        }

        if (threat_dist <= threat_range) {
            ship->SetDirectorInfo("AI Evade Threat");

            if (ship->IsAirborne()) {
                evading = true;

                FVector BeamLine = FVector::CrossProduct(threat->GetVelocity(), FVector(0.0, 1.0, 0.0));
                BeamLine.Normalize();
                BeamLine *= threat_range;

                const FVector EvadeW = threat->GetLocation() + BeamLine;
                const FVector EvadeP = Transform(EvadeW);

                return Seek(EvadeP);
            }

            else if (threat_ship->IsStarship()) {
                evading = true;

                if (target == threat_ship && threat_dist < threat_range / 4.0) {
                    SetTarget(nullptr);
                    drop_time = 5.0;
                }

                if (!target) {
                    ship->SetDirectorInfo("AI Evade Starship");
                   
                    const int32 ClockTicks = static_cast<int32>(ship->GetMissionClock() * 1000.0);

                    if ((ClockTicks & 3) != 3)
                    {
                        return Flee(Transform(threat->GetLocation()));
                    }

                    // jink for one second:
                    else {
                        if (Game::GetGameTime() - jink_time > 1500) {
                            jink_time = Game::GetGameTime();
                            jink = FVector(
                                FMath::RandRange(-16384, 16384),
                                FMath::RandRange(-16384, 16384),
                                FMath::RandRange(-16384, 16384)
                            ) * 15e3;
                        }

                        const FVector EvadeW = ship->GetLocation() + jink;
                        const FVector EvadeP = Transform(EvadeW);

                        return Seek(EvadeP);
                    }
                }

                else {
                    ship->SetDirectorInfo("AI Evade and Seek");

                    const int32 ClockTicks = static_cast<int32>(ship->GetMissionClock() * 1000.0);

                    if ((ClockTicks & 3) < 3)
                    {
                        return Steer(); // no evasion
                    }

                    // jink for one second:
                    else {
                        if (Game::GetGameTime() - jink_time > 1000) {
                            jink_time = Game::GetGameTime();
                            jink = FVector(
                                FMath::RandRange(-16384, 16384),
                                FMath::RandRange(-16384, 16384),
                                FMath::RandRange(-16384, 16384)
                            );
                        }

                        const FVector EvadeW = target->GetLocation() + jink;
                        const FVector EvadeP = Transform(EvadeW);

                        return Seek(EvadeP);
                    }
                }
            }

            else {
                evading = true;

                if (target != nullptr) {
                    if (target == threat) {
                        if (target->GetType() == ESimObject::SHIP) {
                            Ship* tgt_ship = (Ship*)target;
                            if (tgt_ship->GetTrigger(0)) {
                                SetTarget(nullptr);
                                drop_time = 3.0;
                            }
                        }
                    }
                    else if (target && threat_dist < threat_range / 2.0) {
                        SetTarget(nullptr);
                        drop_time = 3.0;
                    }
                }

                if (target)
                    ship->SetDirectorInfo("AI Evade and Seek");
                else
                    ship->SetDirectorInfo("AI Random Evade");

                // beam the threat:
                FVector BeamLine = FVector::CrossProduct(threat->GetVelocity(), FVector(0.0, 1.0, 0.0));
                BeamLine.Normalize();
                BeamLine *= 1e6;

                FVector EvadeW1 = threat->GetLocation() + BeamLine;
                FVector EvadeW2 = threat->GetLocation() - BeamLine;

                const double D1 = (EvadeW1 - ship->GetLocation()).Size();
                const double D2 = (EvadeW2 - ship->GetLocation()).Size();

                FVector EvadeP = (D1 > D2) ? Transform(EvadeW1) : Transform(EvadeW2);

                if (!target) {
                    const uint32 JinkRate = static_cast<uint32>((400 + 200 * (3 - ai_level)) * RosterPilotTimingScale(*ship));

                    if ((uint32)(Game::GetGameTime() - jink_time) > JinkRate) {
                        jink_time = Game::GetGameTime();
                        jink = FVector(
                            FMath::RandRange(-16384, 16384),
                            FMath::RandRange(-16384, 16384),
                            FMath::RandRange(-16384, 16384)
                        ) * 2000.0;
                    }

                    EvadeP += jink;
                }

                Steer steer = Seek(EvadeP);

                if (target)
                    return steer / 4;

                return steer;
            }
        }
    }

    return Steer();
}

// +--------------------------------------------------------------------+

void
FighterAI::FireControl()
{
    // if nothing to shoot at, forget it:
    if (!target || target->GetIntegrity() < 1)
        return;

    // if the objective is a navpt or landing bay (not a target), then don't shoot!
    if (inbound || farcaster || (navpt && navpt->GetAction() < EInstruction::Defend))
        return;

    if (ship->GetRegion() && !ship->GetRegion()->AllowsPatrolFire(*ship,target))
        return;

    // Steering may be following a station or evasion point. Weapons must
    // always use the physical target and their own sight line.
    Weapon* primary = ship->GetPrimary();
    Weapon* secondary = ship->GetSecondary();
    const FVector Offset = target->GetLocation()-ship->GetLocation();
    const double Range = Offset.Size();
    if (Range <= 4 * self->GetRadius()) return;
    const FVector Sight = AimTransform(target->GetLocation()) / Range;
    FVector Aim = Sight;
    if (primary && primary->Design() && primary->Design()->firing_cone < 10 * DEGREES)
    {
        const FVector Relative = target->GetVelocity()-ship->GetVelocity();
        const double Lead = ShipTactics::LeadSeconds(Offset.SizeSquared(), Offset | Relative,
            Relative.SizeSquared(), primary->Velocity(), primary->Design()->max_range);
        if (Lead > 0.) Aim = AimTransform(target->GetLocation()+Relative*Lead).GetSafeNormal();
    }
    const double cross_section = 2.0 * target->GetRadius() / Range;
    double gun_basket = cross_section * 2.0;
    const WeaponDesign* dsgn_primary = nullptr;
    const WeaponDesign* dsgn_secondary = nullptr;
    bool use_primary = true;
    Ship* tgt_ship = nullptr;

    if (target->GetType() == ESimObject::SHIP) {
        tgt_ship = (Ship*)target;

        if (tgt_ship->InTransition())
            return;
    }

    if (primary) {
        dsgn_primary = primary->Design();

        if (dsgn_primary &&
            dsgn_primary->aim_az_max > 5 * DEGREES &&
            Range > dsgn_primary->max_range / 2.0) {
            gun_basket = cross_section * 4.0;
        }

        // Experienced pilots wait for a tighter firing solution.
        gun_basket *= (3 - ai_level) * RosterPilotTimingScale(*ship);

        if (tgt_ship) {
            if (!primary->CanTarget((uint32)tgt_ship->GetClassification()))
                use_primary = false;

            /*** XXX NEED TO SUBTARGET SYSTEMS IF TARGET IS STARSHIP...
            else if (tgt_ship->ShieldStrength() > 10)
                use_primary = false;
            ***/
        }

        if (use_primary && dsgn_primary) {
            // is target in the basket?
            const double dx = FMath::Abs(Aim.X);
            const double dy = FMath::Abs(Aim.Y);
#if WITH_EDITOR
            static const bool TraceEscort = FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_LAST_MILE_QA")) == TEXT("1");
            if (TraceEscort && ship->GetWard())
            {
                const auto* Rack = secondary ? secondary->Design() : nullptr;
                UE_LOG(LogTemp,Display,TEXT("[EscortAim] screen=%d returning=%d range=%.0f gunMax=%.0f forward=%.3f error=%.4f cone=%.4f blocked=%d missile=%hs ammo=%d manual=%d lock=%d needLock=%d match=%d eligible=%d clear=%d ready=%d min=%.0f max=%.0f sight=%.3f deviation=%.3f skill=%d"),
                    int(closeEscort),int(returningToWard),Range,double(dsgn_primary->max_range),Aim.Z,FMath::Max(dx,dy),gun_basket,
                    int(primary->IsBlockedFriendly()),Rack?Rack->name.data():"none",secondary?int(secondary->Ammo()):0,
                    int(secondary && secondary->GetFiringOrders()==WeaponsOrders::MANUAL),secondary?int(secondary->Locked()):0,
                    int(Rack && Rack->self_aiming),int(secondary && secondary->GetTarget()==target),
                    int(secondary && tgt_ship && secondary->CanTarget(uint32(tgt_ship->GetClassification()))),
                    int(secondary && !secondary->IsBlockedFriendly()),int(missile_time<=0.),
                    Rack?double(Rack->min_range):0.,Rack?double(Rack->max_range):0.,Sight.Z,
                    FMath::Max(FMath::Abs(Sight.X),FMath::Abs(Sight.Y)),int(ai_level));
            }
#endif

            if (primary->GetFiringOrders() == WeaponsOrders::MANUAL &&
                Aim.Z > 0. && dx < gun_basket && dy < gun_basket &&
                Range > dsgn_primary->min_range &&
                Range < dsgn_primary->max_range &&
                !primary->IsBlockedFriendly()) {
                // A lock change can leave the selected mount on the previous contact.
                // The weapon validates its own target again at discharge.
                if (closeEscort && primary->GetTarget() != target && ship->GetTarget() == target)
                    primary->SetTarget(target, ship->GetSubTarget());
                if (!closeEscort || primary->GetTarget() == target)
                    ship->FirePrimary();
            }
        }
    }

    if (secondary && secondary->GetFiringOrders() == WeaponsOrders::MANUAL) {
        dsgn_secondary = secondary->Design();

        if (missile_time <= 0.0 && secondary->Ammo() && !secondary->IsBlockedFriendly()) {
            if (secondary->Locked() || (dsgn_secondary && !dsgn_secondary->self_aiming)) {
                // is target in basket?
                const FVector tgt = Sight;
                const double tgt_range = Range;

                const int factor = 2 - ai_level;
                const double s_range = ShipTactics::LaunchFraction(
                    tgt_ship && tgt_ship->GetClassification()==CLASSIFICATION::MINE,
                    !tgt_ship || tgt_ship->IsDropship(), ai_level);
                double s_basket = 0.3 + 0.2 * factor;
                double extra_time = 10.0 * factor * factor + 5.0;

                if (dsgn_secondary && !dsgn_secondary->self_aiming)
                    s_basket *= 0.33;

                if (tgt_ship) {
                    if (tgt_ship->GetClassification() == CLASSIFICATION::MINE) {
                        extra_time = 10.0;
                    }

                    else if (!tgt_ship->IsDropship()) {
                        extra_time = 0.5 * factor + 0.5;
                    }
                }

                // is target in decent range?
                if (dsgn_secondary && !dsgn_secondary->probe && !dsgn_secondary->decoy_type &&
                    (!tgt_ship || secondary->CanTarget(uint32(tgt_ship->GetClassification()))) &&
                    tgt_range >= dsgn_secondary->min_range && tgt_range < dsgn_secondary->max_range * s_range) {

                    const double dx = FMath::Abs(tgt.X);
                    const double dy = FMath::Abs(tgt.Y);

                    if (dx < s_basket && dy < s_basket && tgt.Z > 0.0) {
                        if (SSWSalvo::AuthorizeAISalvo(ship, tgt_ship, dsgn_secondary) && ship->FireSecondary()) {
                            missile_time = secondary->Design()->salvo_delay + extra_time;

                            if (Game::GetGameTime() - last_call_time > 6000) {
                                // call fox:
                                RadioMessageAction call = RadioMessageAction::FOX_3;                 // A2A

                                if (secondary->CanTarget((int)CLASSIFICATION::GROUND_UNITS))   // AGM
                                    call = RadioMessageAction::FOX_1;

                                else if (secondary->CanTarget((int)CLASSIFICATION::DESTROYER)) // ASM
                                    call = RadioMessageAction::FOX_2;

                                RadioTraffic::SendQuickMessage(ship, call);
                                last_call_time = Game::GetGameTime();
                            }
                        }
                    }
                }
            }
        }
    }
}

// +--------------------------------------------------------------------+

double
FighterAI::CalcDefensePerimeter(Ship* starship)
{
    double perimeter = 15e3;

    if (starship) {
        ListIter<WeaponGroup> g_iter = starship->GetWeapons();
        while (++g_iter) {
            WeaponGroup* group = g_iter.value();

            ListIter<Weapon> w_iter = group->GetWeapons();
            while (++w_iter) {
                Weapon* weapon = w_iter.value();

                if (weapon->Ammo() &&
                    weapon->GetTarget() == ship &&
                    !weapon->IsBlockedFriendly()) {

                    const double range = weapon->Design()->max_range * 1.2;
                    if (range > perimeter)
                        perimeter = range;
                }
            }
        }
    }

    return perimeter;
}
