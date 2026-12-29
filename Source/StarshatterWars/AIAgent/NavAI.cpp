/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         NavAI.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC
    Copyright Â© 1997-2007. All Rights Reserved.

    OVERVIEW
    ========
    Automatic Navigator Artificial Intelligence class
*/

#include "NavAI.h"
#include "AutoSpeedControl.h"
#include "ReturnCruise.h"
#include "WaypointArrival.h"
#include "SurfaceFlightRoute.h"
#include "Terrain.h"
#include "SimRegion.h"

#include "TacticalAI.h"
#include "Instruction.h"
#include "NavSystem.h"
#include "QuantumDrive.h"
#include "Ship.h"
#include "SpaceBoost.h"
#include "ShipDesign.h"
#include "ShipManager.h"
#include "Drive.h"
#include "Farcaster.h"
#include "Shield.h"
#include "Sim.h"
#include "Mission.h"
#include "StarSystem.h"
#include "KeyMap.h"
#include "HUDView.h"
#include "HUDSounds.h"
#include "GameStructs.h"

#include "Game.h"
#include "ObjectiveArrivalUtils.h"

#include "CoreMinimal.h"              // UE_LOG
#include "Math/UnrealMathUtility.h"   // FMath
#include "Math/Vector.h"              // FVector

// +----------------------------------------------------------------------+

NavAI::NavAI(Ship* s)
    : ShipAI(s),
    complete(false),
    drop_state(0),
    quantum_state(0),
    terrain_warning(0),
    brakes(0),
    farcaster(0)
{
    seek_gain = 20;
    seek_damp = 0.55;

    delete tactical;
    tactical = 0;
}

// +--------------------------------------------------------------------+

NavAI::~NavAI()
{
}

// +--------------------------------------------------------------------+

void
NavAI::ExecFrame(double s)
{
    if (!ship || bCombatHandoffPending) return;

    seconds = s;

    ship->SetDirectorInfo(" ");

    if (ship->GetFlightPhase() == EOPSMode::TAKEOFF)
        takeoff = true;

    else if (takeoff && ship->GetMissionClockMS() > 10000)
        takeoff = false;

    FindObjective();

    //-------------------------------------------------------------
    // Shared objective arrival evaluation before Navigator applies
    // helm/throttle behavior.
    //-------------------------------------------------------------

    // Player autonav uses the legacy radius/hold rule in SeekTarget.

    Navigator();
    if (Game::IsTimeCompressed() && Sim::GetSim() && ship == Sim::GetSim()->GetPlayerShip()) return;

    // IA_AutoNav and the navigation panel own autonav changes in SSW.
    // Do not poll KEY_AUTO_NAV here: the runtime also has a MultiController,
    // and polling a held key can cancel the Enhanced Input Started event.

    if (Sim::GetSim() && ship == Sim::GetSim()->GetPlayerShip())
    {
        static double time_til_change = 0.0;

        if (time_til_change < 0.001) {
            if (ship->GetShield()) {
                Shield* shield = ship->GetShield();
                double  level = shield->GetPowerLevel();

                if (ShipManager::KeyDown(KEY_SHIELDS_FULL)) {
                    HUDSounds::PlaySound(HUDSounds::SND_SHIELD_LEVEL);
                    shield->SetPowerLevel(100);
                    time_til_change = 0.5f;
                }

                else if (ShipManager::KeyDown(KEY_SHIELDS_ZERO)) {
                    HUDSounds::PlaySound(HUDSounds::SND_SHIELD_LEVEL);
                    shield->SetPowerLevel(0);
                    time_til_change = 0.5f;
                }

                else if (ShipManager::KeyDown(KEY_SHIELDS_UP)) {
                    if (level < 25)      level = 25;
                    else if (level < 50) level = 50;
                    else if (level < 75) level = 75;
                    else                 level = 100;

                    HUDSounds::PlaySound(HUDSounds::SND_SHIELD_LEVEL);
                    shield->SetPowerLevel(level);
                    time_til_change = 0.5f;
                }

                else if (ShipManager::KeyDown(KEY_SHIELDS_DOWN)) {
                    if (level > 75)      level = 75;
                    else if (level > 50) level = 50;
                    else if (level > 25) level = 25;
                    else                 level = 0;

                    HUDSounds::PlaySound(HUDSounds::SND_SHIELD_LEVEL);
                    shield->SetPowerLevel(level);
                    time_til_change = 0.5f;
                }
            }
        }
        else {
            time_til_change -= seconds;
        }

        if (ShipManager::Toggled(KEY_DECOY))
            ship->FireDecoy();

        if (ShipManager::Toggled(KEY_LAUNCH_PROBE))
            ship->LaunchProbe();

        if (ShipManager::Toggled(KEY_GEAR_TOGGLE))
            ship->ToggleGear();

        if (ShipManager::Toggled(KEY_NAVLIGHT_TOGGLE))
            ship->ToggleNavlights();
    }

    if (drop_state < 0) {
        ship->DropOrbit();
        return;
    }

    if (drop_state > 0) {
        ship->MakeOrbit();
        return;
    }
}

// +--------------------------------------------------------------------+

void NavAI::FindObjective()
{
    navpt = nullptr;
    distance = 0.0;
    complete = false;
    bTrackingTarget = ship->IsAutoTrackEngaged();
    if (bTrackingTarget) {
        if (const FVector* Point = ship->GetFixedAutoTrackPoint()) {
            obj_w = *Point;
            // Use the hull attitude so lateral drift does not move the aim point.
            objective = AimTransform(obj_w);
            distance = objective.Size();
            const double Alignment = FVector::DotProduct(objective.GetSafeNormal(), FVector(0, 0, 1));
            const double TurnSpeedFactor = FMath::Clamp((Alignment - 0.5) * 2.0, 0.0, 1.0);
            TrackSpeed = FMath::Clamp((distance - 5000.0) * 0.05, 0.0, 350.0) * TurnSpeedFactor;
        }
        else if (const Ship* Contact = ship->GetAutoTrackTarget()) {
            obj_w = Contact->GetLocation();
            objective = ship->IsAirborne() ? Transform(obj_w) : AimTransform(obj_w);
            const FVector Separation = obj_w - ship->GetLocation();
            distance = Separation.Size();
            const double TargetSpeed = FVector::DotProduct(Contact->GetVelocity(), Separation.GetSafeNormal());
            // Close to a range shared by the Falcon's guns and SRMs, then match radial speed.
            TrackSpeed = FMath::Clamp(TargetSpeed + (distance - 7000.0) * 0.08, 0.0, 700.0);
        }
        else {
            objective = FVector::ZeroVector;
            TrackSpeed = 0.0;
        }
        return;
    }

    // runway takeoff:
    if (takeoff) {
        obj_w = ship->GetLocation() + ship->GetHeading() * 10e3;
        obj_w.Y = ship->GetLocation().Y + 2e3;

        objective = Transform(obj_w);
        ship->SetDirectorInfo("AI Takeoff");
        return;
    }

    // PART I: Find next NavPoint:
    if (ship->GetNavSystem())
        navpt = ship->GetNextNavPoint();

    if (navpt != PreviousRoutePoint) {
        PreviousRoutePoint = navpt;
        RouteTraceCountdown = 0.0;
        RouteTraceCount = 0;
        bHasPreviousRoutePosition = false;
        // The previous leg's angular error must not steer the new leg.
        for (int i = 0; i < 3; ++i) { az[i] = 0; el[i] = 0; }
    }
    complete = (navpt == nullptr);
    if (complete)
        return;

    // PART II: Compute Objective from NavPoint:
    const FVector npt = navpt->GetLocation();

    SimRegion* self_rgn = ship->GetRegion();
    SimRegion* nav_rgn = navpt->GetRegion();

    if (self_rgn && !nav_rgn) {
        nav_rgn = self_rgn;
        navpt->SetRegion(nav_rgn);
    }

    // Guard against null regions (UE safety; avoids null deref below)
    if (!self_rgn || !nav_rgn) {
        obj_w = OtherHand(npt);
        distance = FVector::Dist(obj_w, ship->GetLocation());
        objective = Transform(obj_w);

        if (!ship->IsStarship())
            objective.Normalize();

        return;
    }

    if (self_rgn == nav_rgn) {
        if (farcaster) {
            if (farcaster->GetShip() && farcaster->GetShip()->GetRegion() != self_rgn) {
                const Ship* DestShip = farcaster->GetDest();
                farcaster = (DestShip ? DestShip->GetFarcaster() : nullptr);
            }

            if (farcaster)
                obj_w = farcaster->EndPoint();
            else
                obj_w = OtherHand(npt);
        }
        else {
            // Route positions are authored coordinates; physics uses OtherHand.
            obj_w = OtherHand(npt);
        }

        // Keep the real waypoint for arrival and route progression.
        distance = FVector::Dist(obj_w, ship->GetLocation());
        if (!farcaster)
            obj_w=ship->GetLocation()+DefendRoute(*ship,obj_w-ship->GetLocation());

        // transform into camera coords:
        objective = Transform(obj_w);

        if (!ship->IsStarship())
            objective.Normalize();

        if (farcaster && distance < 1000.0)
            farcaster = nullptr;
    }

    // PART III: Deal with orbital transitions:
    else if (ship->IsDropship()) {

        // Extra null safety:
        const OrbitalRegion* SelfOrb = self_rgn->GetOrbitalRegion();
        const OrbitalRegion* NavOrb = nav_rgn->GetOrbitalRegion();

        if (SelfOrb && NavOrb && NavOrb->Primary() == SelfOrb->Primary()) {

            const FVector npt_rel = nav_rgn->GetLocation() - self_rgn->GetLocation();
            obj_w = OtherHand(npt_rel); // authored region delta to simulation coordinates

            distance = FVector::Dist(obj_w, ship->GetLocation());
            objective = Transform(obj_w);

            if (nav_rgn->IsAirSpace()) {
                drop_state = -1;
            }
            else if (nav_rgn->IsOrbital()) {
                drop_state = 1;
            }
        }

        // PART IIIa: Deal with farcaster jumps:
        else if (nav_rgn->IsOrbital() && self_rgn->IsOrbital()) {

            // A changed/removed link must not keep steering at yesterday's gate.
            if (farcaster && (!farcaster->HasValidApproach() || !farcaster->GetShip() ||
                farcaster->GetShip()->GetRegion() != self_rgn || !farcaster->GetDest() ||
                farcaster->GetDest()->GetRegion() != nav_rgn || farcaster->GetDest()->IsDead() ||
                farcaster->GetDest()->IsDying() || !farcaster->GetDest()->GetFarcaster()))
                farcaster = nullptr;
            ListIter<Ship> s = self_rgn->GetShips();
            while (++s && !farcaster) {
                if (s->GetFarcaster() && s->GetFarcaster()->HasValidApproach() && !s->IsDead() && !s->IsDying()) {
                    const Ship* Dest = s->GetFarcaster()->GetDest();
                    if (Dest && !Dest->IsDead() && !Dest->IsDying() && Dest->GetFarcaster() && Dest->GetRegion() == nav_rgn) {
                        farcaster = s->GetFarcaster();
                    }
                }
            }

            if (farcaster) {
                obj_w = farcaster->GetApproachTarget(ship->GetLocation());
                distance = FVector::Distance(obj_w, ship->GetLocation());
                objective = Transform(obj_w);
            }
        }
    }

    // PART IV: Deal with quantum jumps:
    else if (ship->IsStarship()) {
        quantum_state = 1;

        // Combine authored region and route coordinates, then convert once to simulation space.
        FVector npt_rel = nav_rgn->GetLocation() + navpt->GetLocation();
        npt_rel -= self_rgn->GetLocation();

        obj_w = OtherHand(npt_rel);

        distance = FVector::Dist(obj_w, ship->GetLocation());
        objective = Transform(obj_w);
    }
}


// +--------------------------------------------------------------------+

void
NavAI::Navigator()
{
    accumulator.Clear();
    magnitude = 0;
    brakes = 0;
    hold = false;

    if (bTrackingTarget) {
        ship->SetDirectorInfo("Auto Track");
    }
    else if (navpt) {
        if (navpt->GetStatus() == INSTRUCTION_STATUS::COMPLETE && navpt->GetHoldTime() > 0) {
            ship->SetDirectorInfo("AutoHold");
            hold = true;
        }
        else {
            ship->SetDirectorInfo("AutoNav");
        }
    }
    else {
        ship->SetDirectorInfo("AutoStop");
    }

    const Steer TerrainRecovery = AvoidTerrain();
    if (terrain_warning) {
        // Do not let a waypoint turn overwrite the atmospheric pull-up.
        accumulator = TerrainRecovery;
    }
    else {
        const bool bFixedTrack = bTrackingTarget && (ship->GetFixedAutoTrackPoint() || !ship->IsAirborne());
        const Steer Avoidance = AvoidCollision(bFixedTrack);
        if (bFixedTrack) {
            // Yield to collision avoidance instead of steering back toward the
            // contact while a rock is still in the flight path.
            if (Avoidance.Magnitude() > UE_SMALL_NUMBER || Avoidance.brake > 0.0) {
                accumulator = Avoidance;
                TrackSpeed = 0.0;
            }
            else {
                accumulator = SeekTarget();
            }
        }
        else if (bTrackingTarget) {
            Accumulate(Avoidance);
            Accumulate(SeekTarget());
        }
        else if (!hold) {
            accumulator = SeekTarget();
        }
        else {
            Accumulate(Avoidance);
        }
    }

    if (bTrackingTarget && !ship->IsAirborne() && !terrain_warning)
    {
        const double Alpha = 1.0 - FMath::Exp(-5.0 * FMath::Max(0.0, seconds));
        FilteredTrackSteering.yaw = FMath::Lerp(FilteredTrackSteering.yaw, accumulator.yaw, Alpha);
        FilteredTrackSteering.pitch = FMath::Lerp(FilteredTrackSteering.pitch, accumulator.pitch, Alpha);
        accumulator.yaw = FilteredTrackSteering.yaw;
        accumulator.pitch = FilteredTrackSteering.pitch;
        FilteredTrackSpeed = FMath::FInterpConstantTo(FilteredTrackSpeed, TrackSpeed,
            seconds, TrackSpeed < FilteredTrackSpeed ? 500.0 : 120.0);
        TrackSpeed = FilteredTrackSpeed;
    }
    else
    {
        FilteredTrackSteering.Clear();
        FilteredTrackSpeed = 0.0;
    }
    HelmControl();
    ThrottleControl();
}

// +--------------------------------------------------------------------+

void
NavAI::HelmControl()
{
    // ----------------------------------------------------------
    // STARSHIP HELM MODE
    // ----------------------------------------------------------

    if (ship->IsStarship()) {
        ship->SetFLCSMode(EFLCSMode::HELM);
        ship->SetHelmHeading(accumulator.yaw);

        if (accumulator.pitch > 45 * DEGREES)
            ship->SetHelmPitch(45 * DEGREES);

        else if (accumulator.pitch < -45 * DEGREES)
            ship->SetHelmPitch(-45 * DEGREES);

        else
            ship->SetHelmPitch(accumulator.pitch);
    }

    // ----------------------------------------------------------
    // FIGHTER FLCS AUTO MODE
    // ----------------------------------------------------------

    else {
        ship->SetFLCSMode(EFLCSMode::AUTO);

        // are we being asked to flee?
        const bool bFixedTrack = bTrackingTarget && (ship->GetFixedAutoTrackPoint() || !ship->IsAirborne());
        if (!bFixedTrack && fabs(accumulator.yaw) == 1.0 && accumulator.pitch == 0.0) {
            accumulator.pitch = -0.7f;
            accumulator.yaw *= 0.25f;
        }

        const bool ReturnTurn = !bTrackingTarget && navpt && navpt->GetAction()==EInstruction::RTB &&
            !ship->IsAirborne() && !terrain_warning && ship->GetFlightModel()==Ship::FM_ARCADE;
        const double Gain = ReturnTurn ? FAutoSpeedControl::ReturnTurnScale(accumulator.pitch, accumulator.yaw*.2) : 1.;
        self->ApplyRoll(accumulator.yaw * -0.4 * Gain);
        const FVector AngularVelocity = self->GetAngularVelocity();
        const double Yaw = accumulator.yaw * 0.2 * Gain;
        self->ApplyYaw(bFixedTrack ? FMath::Clamp(Yaw - AngularVelocity.Z * 0.4, -0.25, 0.25) : Yaw);

        if (!bFixedTrack && fabs(accumulator.yaw) > 0.5 && fabs(accumulator.pitch) < 0.1)
            accumulator.pitch -= 0.1f;

        // Clear the last leg's pitch demand even when the new command is zero.
        self->ApplyPitch(bFixedTrack && !terrain_warning
            ? FMath::Clamp(accumulator.pitch - AngularVelocity.X * 0.5, -0.25, 0.25)
            : accumulator.pitch * Gain);

        // if not turning, roll to orient with world coords:
        if (fabs(accumulator.yaw) < 0.1) {
            FVector vrt = ((Camera*)&(self->GetCam()))->vrt();
            double deflection = vrt.Y;
            if (deflection != 0) {
                double theta = asin(deflection / vrt.Length());
                self->ApplyRoll(-theta);
            }
        }

        // The player launch handoff retracts gear once. Keep pilot gear commands during AutoNav.
        if ((!Sim::GetSim() || ship != Sim::GetSim()->GetPlayerShip()) &&
            (!ship->IsAirborne() || ship->GetAltitudeAGL() > 100))
            ship->RaiseGear();
    }

    ship->SetTransX(0);
    ship->SetTransY(0);
    ship->SetTransZ(0);
    // Apply lateral drift compensation after clearing helm translation,
    // in this physics substep (the legacy HelmControl ordering).
    ship->ExecFLCSFrame();
}

// +--------------------------------------------------------------------+

void NavAI::ThrottleControl()
{
    if (!ship) {
        throttle = 0;
        old_throttle = 0;
        brakes = 0;
        return;
    }

    // UE: FVector dot product for forward speed along heading:
    const double ShipSpeed = FVector::DotProduct(ship->GetVelocity(), ship->GetHeading());

    bool bAugmenter = false;
    const bool bCruiseRoute = navpt && !bTrackingTarget;
    const bool bFighterRoute = bCruiseRoute && ship->GetClassification() < CLASSIFICATION::LCA;

    // Defaults each tick (prevents stale values from previous frames)
    brakes = 0.0;
    throttle = 0.0;

    if (hold) {
        throttle = 0.0;
        brakes = 1.0;
    }
    else if (bTrackingTarget || navpt) {
        double DesiredSpeed = bTrackingTarget ? TrackSpeed : navpt->GetSpeed();
        if (!bTrackingTarget && DesiredSpeed < 10.0)
            DesiredSpeed = 250.0;

        if (bTrackingTarget && !ship->IsAirborne()) {
            const double Error = DesiredSpeed - ship->GetVelocity().Size();
            const double Demand = FMath::Clamp(Error * 0.4, 0.0, 60.0);
            throttle = FMath::FInterpConstantTo(old_throttle, Demand, seconds, 80.0);
            brakes = FMath::Clamp((-Error - 5.0) / 100.0, 0.0, 1.0);
            if (brakes > 0.0) throttle = 0.0;
        }
        else if (bCruiseRoute) {
            const Drive* MainDrive = ship->GetMainDrive();
            const bool bCanBoost = MainDrive && MainDrive->MaxAugmenter() > 0.0f;
            const double Limit = ship->GetVLimit();
            // Keep the cruise band above the existing 250 m/s stall override.
            if (bFighterRoute && ship->IsAirborne()) DesiredSpeed = FMath::Max(265.0, DesiredSpeed);
            if (Limit > 0.0)
                DesiredSpeed = FMath::Min(DesiredSpeed, bCanBoost ? SSWBoost::Limit(*ship) : Limit);

            const double Speed = ship->GetVelocity().Size();
            const double IdleThrottle = ship->IsAirborne() ? 20.0 : 0.0;
            // RTB is still under NavAI until landing clearance. Use the same
            // spool-limited controller on both sides of the director handoff.
            const bool bReturn = !ship->IsAirborne() &&
                (ship->IsAutoLandEngaged() || navpt->GetAction() == EInstruction::RTB);
            const auto Control = bReturn && Ship::GetFlightModel() == Ship::FM_ARCADE && bFighterRoute
                ? FAutoSpeedControl::ReturnCruise(DesiredSpeed, Speed, ship->GetThrottleRequest(), seconds,
                    SSWReturnCruise::SettledSpeed(*ship, seconds))
                : bReturn
                ? FAutoSpeedControl::ReturnStep(DesiredSpeed, Speed, ship->GetThrottleRequest(), seconds, .25)
                : FAutoSpeedControl::Step(DesiredSpeed, Speed, old_throttle, seconds, IdleThrottle, 1.0);
            throttle = Control.Throttle;
            brakes = Control.Brake;

            // A proportional coast command cuts the augmenter before
            // reaching the rated ceiling. Keep it spooled on full-speed legs.
            const bool bRatedBoost = !bReturn && bFighterRoute && bCanBoost &&
                SSWBoost::IsSpaceFalcon(*ship) && DesiredSpeed >= SSWBoost::Limit(*ship);
            if (bRatedBoost)
            {
                throttle = FMath::FInterpConstantTo(old_throttle, 100.0, seconds, 80.0);
                brakes = 0.;
            }

            // Steering can run on a substep before the frame speed clamp.
            // Do not cycle the drive off on a transient overspeed at its ceiling.
            bAugmenter = bRatedBoost || (bCanBoost && Limit > 0.0 && DesiredSpeed > Limit &&
                (ship->GetAugmenter() ? Speed <= DesiredSpeed + 20.0 : DesiredSpeed - Speed > 15.0));
        }
        else if (Ship::GetFlightModel() > 0) {
            // Smooth throttle adjustments:
            if (ShipSpeed > DesiredSpeed + 10.0)
                throttle = old_throttle - 0.25;
            else if (ShipSpeed < DesiredSpeed - 10.0)
                throttle = old_throttle + 0.25;
            else
                throttle = old_throttle;
        }
        else {
            // Arcade-ish model: brake if fast, otherwise set a moderate throttle:
            if (ShipSpeed > DesiredSpeed + 5.0) {
                brakes = 0.25;
            }
            else if (ShipSpeed < DesiredSpeed - 5.0) {
                throttle = 50.0;
            }
        }
    }
    else {
        throttle = 0.0;
        brakes = 0.25;
    }

    // Ensure fighter-class airborne craft don't stall:
    if (ship->IsAirborne() && ship->GetClassification() < CLASSIFICATION::LCA) {
        if (terrain_warning || (bCruiseRoute ? ship->GetVelocity().Size() : ShipSpeed) < 250.0) {
            throttle = 100.0;
            brakes = 0.0;

            if (ShipSpeed < 200.0)
                bAugmenter = true;
        }
        else if (throttle < 20.0 && brakes <= 0.0) {
            throttle = 20.0;
        }
    }

    // Optional safety clamp (keeps behavior sane if upstream code overshoots)
    if (throttle < 0.0)   throttle = 0.0;
    if (throttle > 100.0) throttle = 100.0;
    if (brakes < 0.0)   brakes = 0.0;
    if (brakes > 1.0)   brakes = 1.0;

    old_throttle = throttle;

    ship->SetThrottle(throttle);
    ship->SetAugmenter(bAugmenter);

    // Braking thrust: negative Y translation (same intent as original)
    if (bCruiseRoute || (ShipSpeed > 1.0 && brakes > 0.0)) {
        const double MaxTransY = ship->Design() ? ship->Design()->trans_y : 0.0;
        ship->SetTransY(-brakes * MaxTransY);
    }
}

// +--------------------------------------------------------------------+

Steer
NavAI::SeekTarget()
{
    if (bTrackingTarget) {
        if (ship->IsAirborne() && !ship->GetFixedAutoTrackPoint()) return Seek(objective);

        // Space tracking uses continuous elevation through the side-on turn.
        // Legacy Seek switches pitch formulas as the target crosses the beam.
        Steer Result;
        if (objective.IsNearlyZero()) return Result;
        const double Horizontal = FMath::Sqrt(FMath::Square(objective.X) + FMath::Square(objective.Z));
        const double Azimuth = FMath::Atan2(objective.X, objective.Z);
        const double Elevation = FMath::Atan2(objective.Y, Horizontal);
        Result.yaw = FMath::Clamp(Azimuth * 0.6, -0.85, 0.85);
        Result.pitch = FMath::Clamp(-Elevation * 0.5, -0.25, 0.25);
        return Result;
    }

    if (!ship) return Steer();
    if (takeoff) return Seek(objective);
    if (navpt) {
        if (quantum_state == 1) {
            QuantumDrive* Q = ship->GetQuantumDrive();
            if (Q) {
                if (Q->ActiveState() == QuantumDrive::ACTIVE_READY) {
                    Q->SetDestination(navpt->GetRegion(), navpt->GetLocation());
                    Q->Engage();
                } else if (Q->ActiveState() == QuantumDrive::ACTIVE_POSTWARP) quantum_state = 0;
            }
        }
        const FVector Current = ship->GetLocation();
        const double ArrivalRadius = LegacyWaypointArrival::Radius(ship->GetNavigationHullRadius());
        // Only sweep continuous travel on this leg, never an orbital/quantum jump.
        const double MaxContinuousStep = FMath::Max(ArrivalRadius*4.0,
            ship->GetVelocity().Size()*FMath::Max(seconds,0.0)*4.0 + 1.0);
        const bool Sweep = bHasPreviousRoutePosition && !ship->InTransition() &&
            (Current-PreviousRoutePosition).SizeSquared() <= MaxContinuousStep*MaxContinuousStep;
        const bool Arrived = navpt->GetRegion() == ship->GetRegion() &&
            LegacyWaypointArrival::Reached(Current, PreviousRoutePosition, obj_w, ArrivalRadius, Sweep);
        // Bounded diagnostics distinguish a near miss from a stuck route/region.
        RouteTraceCountdown -= seconds;
        if (Sim::GetSim() && ship == Sim::GetSim()->GetPlayerShip() && RouteTraceCountdown <= 0.0) {
            UE_LOG(LogTemp, Display, TEXT("[AutoNavApproach] Nav=%d Range=%.3fm Radius=%.3fm SameRegion=%d Status=%d Hold=%.2fs"),
                ship->GetNavIndex(navpt), (Current-obj_w).Size(), ArrivalRadius,
                navpt->GetRegion() == ship->GetRegion() ? 1 : 0,
                int(navpt->GetStatus()), navpt->GetHoldTime());
            RouteTraceCountdown = 10.0;
            ++RouteTraceCount;
        }
        PreviousRoutePosition = Current;
        bHasPreviousRoutePosition = true;
        if (Arrived) {
            // An RTB marker starts recovery; it is not a completed vector leg.
            if (navpt->GetAction() == EInstruction::RTB && ship->IsDropship()) {
                if (NavSystem* Navigation = ship->GetNavSystem()) Navigation->BeginRTBRecovery();
                return Steer();
            }
            const int CompletedIndex = ship->GetNavIndex(navpt);
            ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
            // Target Practice hands control to the pilot at each combat waypoint.
            // NavAI is a route director; the pilot handles weapons during these exercises.
            Sim* Simulation = Sim::GetSim();
            const Mission* CurrentMission = Simulation ? Simulation->GetMission() : nullptr;
            if (CurrentMission && CurrentMission->GetIdentity() == 102 &&
                CurrentMission->GetMissionType() == int(EMissionType::TRAINING) &&
                ship == Simulation->GetPlayerShip() && CompletedIndex >= 2 && CompletedIndex <= 4)
            {
                bCombatHandoffPending = true;
                UE_LOG(LogTemp, Display, TEXT("[AutoNavCombatHandoff] Reached=%d"), CompletedIndex);
                return Steer();
            }
            Instruction* Next = ship->GetNextNavPoint();
            UE_LOG(LogTemp, Display, TEXT("[AutoNavRoute] Reached=%d Radius=%.2fm Next=%d Hold=%.2fs"),
                CompletedIndex, ArrivalRadius, Next ? ship->GetNavIndex(Next) : 0,
                Next ? Next->GetHoldTime() : 0.0);
            if (Next != navpt) {
                FindObjective();
                if (navpt) return Seek(objective);
            }
            return Steer();
        }
        return Seek(objective);
    }
    return Steer();
}

// +--------------------------------------------------------------------+

void
NavAI::Disengage()
{
    throttle = 0;
}

// +--------------------------------------------------------------------+

FVector
NavAI::Transform(const FVector& Point)
{
    if (ship && ship->IsStarship())
        return Point - self->GetLocation();

    return SteerAI::Transform(Point);
}

Steer
NavAI::Seek(const FVector& Point)
{
    // if ship is starship, the point is in relative world coordinates
    //   X: distance east(-)  / west(+)
    //   Y: altitude down(-)  / up(+)
    //   Z: distance north(-) / south(+)

    if (ship && ship->IsStarship()) {
        Steer Result;

        Result.yaw = atan2(Point.X, Point.Z) + PI;

        double Adjacent = sqrt(Point.X * Point.X + Point.Z * Point.Z);
        if (fabs(Point.Y) > ship->GetRadius() && Adjacent > ship->GetRadius())
            Result.pitch = atan(Point.Y / Adjacent);

#if PLATFORM_WINDOWS
        if (!FMath::IsFinite(Result.yaw))   Result.yaw = 0;
        if (!FMath::IsFinite(Result.pitch)) Result.pitch = 0;
#else
        if (!isfinite(Result.yaw))   Result.yaw = 0;
        if (!isfinite(Result.pitch)) Result.pitch = 0;
#endif

        return Result;
    }

    return SteerAI::Seek(Point);
}

Steer
NavAI::Flee(const FVector& Point)
{
    if (ship && ship->IsStarship()) {
        Steer Result = Seek(Point);
        Result.yaw += PI;
        Result.pitch *= -1;
        return Result;
    }

    return SteerAI::Flee(Point);
}

Steer
NavAI::Avoid(const FVector& Point, float Radius)
{
    if (ship && ship->IsStarship()) {
        Steer Result = Seek(Point);

        if ((Point | ship->GetBeamLine()) > 0)
            Result.yaw -= PI / 2;
        else
            Result.yaw += PI / 2;

        (void)Radius;
        return Result;
    }

    return SteerAI::Avoid(Point, Radius);
}

// +--------------------------------------------------------------------+

Steer
NavAI::AvoidTerrain()
{
    Steer Avoid;

    terrain_warning = 0;

    if (!ship || !ship->GetRegion() || !ship->GetRegion()->IsActive() ||
        takeoff || (navpt && navpt->GetAction() == EInstruction::Launch))
        return Avoid;

    if (ship->IsAirborne() && ship->GetFlightPhase() == EOPSMode::ACTIVE) {
        Terrain* Ground = ship->GetRegion()->GetTerrain();
        const FVector Position = ship->GetLocation();
        const double RequiredAltitude = Ground
            ? SurfaceFlightRoute::RecoveryAltitude(Position, ship->GetVelocity(),
                [Ground](double X, double Z) { return Ground->Height(X, Z); })
            : Position.Y;
        if (RequiredAltitude > Position.Y || ship->GetAltitudeAGL() < 1000) {
            terrain_warning = 1;
            ship->SetDirectorInfo("Too Low");

            // way too low?
            if (ship->GetAltitudeAGL() < 750) {
                ship->SetDirectorInfo("Way Too Low!");
            }

            // where will we be?
            FVector SelfPt = Position + ship->GetVelocity() * 8.0;
            SelfPt.Y = FMath::Max(RequiredAltitude, Position.Y + 2000.0);

            // transform into camera coords:
            FVector Obj = Transform(SelfPt);

            // pull up!
            Avoid = Seek(Obj);
        }
    }

    return Avoid;
}
