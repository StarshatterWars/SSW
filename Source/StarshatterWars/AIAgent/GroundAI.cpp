/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         GroundAI.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC
    Copyright © 1997-2004. All Rights Reserved.

    OVERVIEW
    ========
    Low-Level Artificial Intelligence class for Ground Units
*/

#include "GroundAI.h"

#include "SteerAI.h"
#include "SimSystem.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "Shield.h"
#include "Sensor.h"
#include "Sim.h"
#include "PlayerCharacter.h"
#include "CarrierAI.h"
#include "SimContact.h"
#include "Weapon.h"
#include "WeaponGroup.h"

#include "Game.h"
#include "Physical.h"
#include "GameStructs.h"

#include "CoreMinimal.h" // UE_LOG

// NOTE:
// - Removed MemDebug.h (not supported in UE builds).
// - Replaced sprintf_s debug naming with UE-safe snprintf variants.
// - Kept core Starshatter types (ListIter, etc.) intact.

// +----------------------------------------------------------------------+

GroundAI::GroundAI(SimObject* s)
    : ship((Ship*)s),
    target(0),
    subtarget(0),
    exec_time(0.0),
    carrier_ai(0)
{
    Sim* sim = Sim::GetSim();
    Ship* pship = sim ? sim->GetPlayerShip() : nullptr;
    int   player_team = 1;
    int   ai_level = 1;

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

    if (ship && ship->GetHangar() && ship->GetCommandAILevel() > 0)
        carrier_ai = new  CarrierAI(ship, ai_level);
}

// +--------------------------------------------------------------------+

GroundAI::~GroundAI()
{
    delete carrier_ai;
}

// +--------------------------------------------------------------------+

void
GroundAI::SetTarget(SimObject* targ, SimSystem* sub)
{
    if (target != targ) {
        target = targ;

        if (target)
            Observe(target);
    }

    subtarget = sub;
}

// +--------------------------------------------------------------------+

bool
GroundAI::Update(SimObject* obj)
{
    if (obj == target) {
        target = 0;
        subtarget = 0;
    }

    return SimObserver::Update(obj);
}

const char*
GroundAI::GetObserverName() const
{
    static thread_local char NameBuf[64];

#if PLATFORM_WINDOWS
    _snprintf_s(NameBuf, sizeof(NameBuf), _TRUNCATE, "GroundAI(%s)", ship ? ship->GetName() : "null");
#else
    snprintf(NameBuf, sizeof(NameBuf), "GroundAI(%s)", ship ? ship->GetName() : "null");
#endif

    return NameBuf;
}

// +--------------------------------------------------------------------+

void
GroundAI::SelectTarget()
{
    SimObject* potential_target = 0;

    // pick the closest combatant ship with a different IFF code:
    double target_dist = 1.0e15;

    Ship* current_ship_target = 0;

    ListIter<SimContact> c_iter = ship->GetContactList();
    while (++c_iter) {
        SimContact* contact = c_iter.value();
        int      c_iff = contact->GetIFF(ship);
        Ship* c_ship = contact->GetShip();
        SimShot* c_shot = contact->GetShot();
        bool     rogue = false;

        (void)c_shot;

        if (c_ship)
            rogue = c_ship->IsRogue();

        if (rogue || (c_iff > 0 && c_iff != ship->GetIFF() && c_iff < 1000)) {
            if (c_ship && !c_ship->InTransition()) {
                // found an enemy, check distance:
                const double dist = (ship->GetLocation() - c_ship->GetLocation()).Length();

                if (!current_ship_target ||
                    (c_ship->GetClassification() <= current_ship_target->GetClassification() && dist < target_dist)) {
                    current_ship_target = c_ship;
                    target_dist = dist;
                }
            }
        }

        potential_target = current_ship_target;
    }

    SetTarget(potential_target);
}

// +--------------------------------------------------------------------+

ESteerAIType
GroundAI::GetType() const
{
    return ESteerAIType::GROUND;
}

// +--------------------------------------------------------------------+

// The hull tracks the best confirmed approach. Mounts retain independent targets.
void GroundAI::UpdatePlatformAttitude(double Seconds, bool Refresh)
{
    const ShipDesign* Design = ship->Design();
    if (!Design || (Design->pitch_rate <= 0 && Design->yaw_rate <= 0) ||
        ship->IsDead() || ship->IsDying() || Seconds <= 0.) return;

    if (Refresh)
    {
        PlatformBearing = FVector::ZeroVector;
        double Best = 0.;
        Ship* Selected = nullptr;
        const Sensor* Radar = ship->GetSensor();
        if (Radar && Radar->IsPowerOn())
        {
            const double Reach = Radar->GetBeamRange();
            for (ListIter<SimContact> Track = ship->GetContactList(); ++Track;)
            {
                Ship* Candidate = Track->GetShip();
                if (!Candidate || !Track->HasFix() || Candidate->GetRegion() != ship->GetRegion() ||
                    !ship->IsHostileTo(Candidate) || Candidate->IsDead() || Candidate->IsDying() ||
                    Candidate->InTransition()) continue;
                const FVector Offset = Track->Location() - ship->GetLocation();
                const double Range = Offset.Size();
                if (Range < 1. || Range > Reach) continue;
                // Keep the main battery on capital threats while pulse guns cover fighters.
                const double Score = (Candidate->IsStarship() ? 4. : 1.) +
                    (1. - Range / Reach) + (Candidate == target ? .15 : 0.);
                if (Score > Best)
                {
                    Best = Score;
                    Selected = Candidate;
                    PlatformBearing = Offset / Range;
                }
            }
        }
        SetTarget(Selected);
    }

    const Camera& Frame = ship->GetCam();
    const double X = FVector::DotProduct(PlatformBearing, Frame.vrt());
    const double Y = FVector::DotProduct(PlatformBearing, Frame.vup());
    const double Z = FVector::DotProduct(PlatformBearing, Frame.vpn());
    const double Horizontal = FMath::Sqrt(X*X + Z*Z);
    const double YawError = target && Horizontal > 1.e-6 ? FMath::Atan2(X,Z) : 0.;
    const double PitchError = target ? -FMath::Atan2(Y,Horizontal) : 0.;
    const auto Slew = [Seconds](double Error, double LimitDegrees, double& Speed)
    {
        const double Limit = FMath::DegreesToRadians(FMath::Max(0., LimitDegrees));
        const double Desired = FMath::Clamp(Error * 1.5, -Limit, Limit);
        Speed += FMath::Clamp(Desired - Speed, -Limit * Seconds, Limit * Seconds);
        return Speed * Seconds;
    };
    const double PitchStep = Slew(PitchError, Design->pitch_rate, PitchSpeed);
    const double YawStep = Slew(YawError, Design->yaw_rate, YawSpeed);
    if (PitchStep != 0. || YawStep != 0.)
        ship->SetHeading(0., PitchStep, YawStep);
}

void
GroundAI::ExecFrame(double secs)
{
    if (!ship) return;
    const bool Satellite=ship->GetClassification()==CLASSIFICATION::DEFSAT;
    const double exec_period_ms=Satellite ? 250. : 1000.;

    // Advance with simulation time even in worlds without a viewport clock.
    exec_time += FMath::Max(0., secs) * 1000.;
    const bool Refresh=exec_time>=exec_period_ms;
    if (Refresh) {
        exec_time = FMath::Fmod(exec_time, exec_period_ms);
        if(!Satellite) SelectTarget();
    }

    if (Satellite) UpdatePlatformAttitude(secs, Refresh);
    if (ship) {
        Shield* shield = ship->GetShield();

        if (shield)
            shield->SetPowerLevel(100);

        ListIter<WeaponGroup> iter = ship->GetWeapons();
        while (++iter) {
            WeaponGroup* group = (WeaponGroup*)iter.value();

            if (Satellite)
            {
                // A close fighter must not take the beam or torpedo banks off
                // a capital ship. Each mount uses its own arc and current fix.
                if(Refresh)
                {
                    for(ListIter<Weapon> Gun=group->GetWeapons();++Gun;)
                    {
                        if(!Gun->Design())continue;
                        if(Gun->Design()->name=="Phalanx Cannon")
                        {
                            Gun->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
                            continue;
                        }
                        Gun->SetFiringOrders(WeaponsOrders::AUTO);
                        Gun->SelectTarget();
                    }
                }
                continue;
            }

            if (group->NumWeapons() > 1 && group->CanTarget((int)CLASSIFICATION::DROPSHIPS))
                group->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
            else
                group->SetFiringOrders(WeaponsOrders::AUTO);

            group->SetTarget((Ship*)target, 0);
        }

        if (carrier_ai)
            carrier_ai->ExecFrame(secs);
    }
}
