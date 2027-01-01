/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         Weapon.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC

    OVERVIEW
    ========
    Weapon class
*/

#include "Weapon.h"
#include "ShipTactics.h"
#include "WeaponGroup.h"
#include "PhalanxCannonTurretActor.h"
#include "SalvoPolicy.h"
#include "ShipAI.h"
#include "TacticalAI.h"

// Starshatter / SSW core:
#include "SimShot.h"
#include "IncomingOrdnance.h"
#include "Explosion.h"
#include "Drone.h"
#include "SimContact.h"
#include "Sensor.h"
#include "Ship.h"
#include "SimElement.h"
#include "SimRegion.h"
#include "ShipDesign.h"
#include "MountedWeaponGeometry.h"
#include "TurretDeckArc.h"
#include "Sim.h"
#include "SimEvent.h"
#include "GameStructs.h"

// Game systems:
#include "Game.h"

// Rendering (still Starshatter-side wrappers in your port):
#include "Solid.h"

// Unreal:
#include "Math/UnrealMathUtility.h" // FMath::RandRange, etc.
#include "Logging/LogMacros.h"

// If you don't already have a log category in your project, define one here.
// (This is safe in a .cpp TU; you can centralize later.)
DEFINE_LOG_CATEGORY_STATIC(LogSSWWeapon, Log, All);

// +----------------------------------------------------------------------+

Weapon::Weapon(WeaponDesign* d, int nmuz, FVector* muzzles, double az, double el)
    : SimSystem(SYSTEM_CATEGORY::WEAPON, d->type, d->name, d->value,
        d->capacity, d->capacity, d->recharge_rate),
    design(d),
    group(d->group),
    turret(0),
    turret_base(0),
    active_barrel(0),
    refire(0.0f),
    ammo(-1),
    ripple_count(0),
    mass(d->carry_mass),
    resist(d->carry_resist),
    guided(d->guided),
    enabled(true),
    locked(false),
    centered(false),
    firing(false),
    blocked(false),
    shot_speed(d->speed),
    index(0),
    orders(WeaponsOrders::MANUAL),
    control(WeaponsControl::SINGLE_FIRE),
    sweep(WeaponsSweep::SWEEP_TIGHT),
    target(0),
    subtarget(0),
    aim_azimuth((float)az),
    aim_elevation((float)el),
    old_azimuth(0.0f),
    old_elevation(0.0f),
    aim_time(0),
    beams(0)
{
    FMemory::Memzero(visible_stores, sizeof(visible_stores));
    FMemory::Memzero(muzzle_pts, sizeof(muzzle_pts));
    FMemory::Memzero(rel_pts, sizeof(rel_pts));

    if (design->primary)
        abrv = "Wep Pri";
    else
        abrv = "Wep Sec";

    nbarrels = FMath::Clamp(nmuz, 0, static_cast<int>(MAX_BARRELS));
    if (nmuz > MAX_BARRELS || nmuz < 0)
        UE_LOG(LogSSWWeapon, Warning, TEXT("[Weapon] Invalid muzzle count %d; clamped to [0,%d]"), nmuz, MAX_BARRELS);

    if (nbarrels == 0 && design->nbarrels > 0) {
        nbarrels = FMath::Clamp(static_cast<int>(design->nbarrels), 0, static_cast<int>(MAX_BARRELS));

        for (int i = 0; i < nbarrels; i++)
            muzzle_pts[i] = rel_pts[i] = design->muzzle_pts[i] * design->scale;

        ammo = design->ammo * nbarrels;
    }
    else if (nbarrels == 1 && design->nstores > 0) {
        nbarrels = FMath::Clamp(static_cast<int>(design->nstores), 0, static_cast<int>(MAX_BARRELS));

        for (int i = 0; i < nbarrels; i++)
            muzzle_pts[i] = rel_pts[i] = ((muzzles ? muzzles[0] : FVector::ZeroVector) + design->attachments[i]);

        ammo = nbarrels;
    }
    else {
        for (int i = 0; i < nbarrels; i++)
            muzzle_pts[i] = rel_pts[i] = muzzles ? muzzles[i] : FVector::ZeroVector;

        ammo = design->ammo * nbarrels;
    }

    if (design->syncro)
        active_barrel = -1;

    emcon_power[0] = 0;
    emcon_power[1] = 0;
    emcon_power[2] = 100;

    aim_az_max = design->aim_az_max;
    aim_az_min = design->aim_az_min;
    aim_az_rest = design->aim_az_rest;

    aim_el_max = design->aim_el_max;
    aim_el_min = design->aim_el_min;
    aim_el_rest = design->aim_el_rest;
    if (design->beam && nbarrels > 0) beams = new SimShot*[nbarrels]();
}

// +----------------------------------------------------------------------+

Weapon::Weapon(const Weapon& w)
    : SimSystem(w),
    design(w.design),
    group(w.group),
    turret(0),
    turret_base(0),
    active_barrel(0),
    refire(0.0f),
    ammo(-1),
    ripple_count(0),
    mass(w.mass),
    resist(w.resist),
    guided(w.guided),
    enabled(true),
    locked(false),
    centered(false),
    firing(false),
    blocked(false),
    shot_speed(w.shot_speed),
    orders(WeaponsOrders::MANUAL),
    control(WeaponsControl::SINGLE_FIRE),
    sweep(WeaponsSweep::SWEEP_TIGHT),
    target(0),
    subtarget(0),
    aim_azimuth(w.aim_azimuth),
    aim_elevation(w.aim_elevation),
    old_azimuth(0.0f),
    old_elevation(0.0f),
    aim_az_max(w.aim_az_max),
    aim_az_min(w.aim_az_min),
    aim_az_rest(w.aim_az_rest),
    aim_el_max(w.aim_el_max),
    aim_el_min(w.aim_el_min),
    aim_el_rest(w.aim_el_rest),
    aim_time(0),
    beams(0)
{
    Mount(w);
    FMemory::Memzero(visible_stores, sizeof(visible_stores));

    nbarrels = FMath::Clamp(w.nbarrels, 0, static_cast<int>(MAX_BARRELS));

    for (int i = 0; i < nbarrels; i++)
        muzzle_pts[i] = rel_pts[i] = w.muzzle_pts[i];

    // Internal banks inherit the fitted template. External stores use barrel count.
    ammo = design->visible_stores || design->nstores > 0 ? design->ammo * nbarrels : w.ammo;

    if (design->syncro)
        active_barrel = -1;

    if (design->beam) {
        beams = new SimShot * [nbarrels];
        FMemory::Memzero(beams, sizeof(SimShot*) * nbarrels);
    }

    if (aim_az_rest >= 2 * PI)
        aim_az_rest = design->aim_az_rest;

    if (aim_el_rest >= 2 * PI)
        aim_el_rest = design->aim_el_rest;
}

// +--------------------------------------------------------------------+

Weapon::~Weapon()
{
    KillBeams();
    delete[] beams;

    GRAPHIC_DESTROY(turret);
    GRAPHIC_DESTROY(turret_base);

    for (int i = 0; i < MAX_BARRELS; i++)
        GRAPHIC_DESTROY(visible_stores[i]);
}

// +--------------------------------------------------------------------+

void Weapon::KillBeams()
{
    if (!beams) return;
    for (int i = 0; i < nbarrels; ++i)
    {
        if (!beams[i]) continue;
        SimShot* Beam = beams[i];
        beams[i] = nullptr;
        Ignore(Beam);
        Beam->Destroy();
        // Inserted projectiles belong to SimRegion. Damage or weapon teardown
        // can run during UpdateShips, before that region advances its shots.
        // Defer deletion to its owning list instead of leaving a freed pointer.
        if (!Beam->GetRegion()) delete Beam;
    }
}

void Weapon::ApplyDamage(double damage)
{
    SimSystem::ApplyDamage(damage);
    CalcStatus();
    // A destroyed or disabled launcher cannot keep a beam alive.
    if (!enabled || availability <= crit_level)
        KillBeams();
}

bool Weapon::IsPrimary() const { return design->primary; }
bool Weapon::IsDrone()   const { return design->drone; }
bool Weapon::IsDecoy()   const { return design->decoy_type != 0; }
bool Weapon::IsProbe()   const { return design->probe != 0; }
bool Weapon::IsMissile() const { return !design->primary; }
bool Weapon::IsBeam()    const { return design->beam; }

// +--------------------------------------------------------------------+

SimShot* Weapon::GetBeam(int i)
{
    if (beams && i >= 0 && i < nbarrels)
        return beams[i];

    return 0;
}

// +--------------------------------------------------------------------+

void Weapon::SetOwner(Ship* s)
{
    ship = s;
    if (s && s->Design() && design->turret.length())
    {
        const double Fit=MountedWeaponGeometry::Fit(*s->Design(),*design);
        const double GunScale=design->scale>SMALL_NUMBER ? design->scale : 1.;
        for (int B=0; B<nbarrels; ++B)
        {
            const FVector Tip=MountedWeaponGeometry::ModelTip(*design,B,rel_pts[B]/GunScale);
            rel_pts[B]=Tip*(GunScale*Fit);
        }
    }

    if (design->turret_model) {
        Solid* t = new Solid;
        t->UseModel(design->turret_model);
        turret = t;
    }

    if (design->turret_base_model) {
        Solid* t = new Solid;
        t->UseModel(design->turret_base_model);
        turret_base = t;
    }

    if (!design->primary &&
        design->visible_stores &&
        ammo == nbarrels &&
        design->shot_model != 0)
    {
        for (int i = 0; i < nbarrels; i++) {
            Solid* s0 = new Solid;
            s0->UseModel(design->shot_model);
            visible_stores[i] = s0;
        }
    }
}

Solid* Weapon::GetTurret() { return turret; }
Solid* Weapon::GetTurretBase() { return turret_base; }

Solid* Weapon::GetVisibleStore(int i)
{
    if (i >= 0 && i < MAX_BARRELS)
        return visible_stores[i];

    return 0;
}

void Weapon::SetAmmo(int a)
{
    if (a < 0)
        return;
    const int PreviousAmmo=ammo;

    // Drop carried stores down to the requested count. Advance even when no
    // legacy store mesh exists so this cannot spin forever on a null store.
    if (active_barrel >= 0 && design->visible_stores)
    {
        int Guard = nbarrels + 1;
        while (a < ammo && Guard-- > 0)
        {
            if (active_barrel >= nbarrels)
                active_barrel = 0;

            if (visible_stores[active_barrel])
                GRAPHIC_DESTROY(visible_stores[active_barrel]);

            active_barrel++;
            ammo--;
        }
    }

    ammo = a;

    // Rearm restores the carried-store meshes when a model is available.
    if (!design->primary && design->visible_stores && design->shot_model && ammo > 0)
    {
        for (int i = 0; i < nbarrels && i < ammo; ++i)
        {
            if (!visible_stores[i])
            {
                Solid* s0 = new Solid;
                s0->UseModel(design->shot_model);
                visible_stores[i] = s0;
            }
        }
    }
    if(ammo!=PreviousAmmo) OnStoresChanged.Broadcast();
}

// +--------------------------------------------------------------------+

void Weapon::ExecFrame(double seconds)
{
    SimSystem::ExecFrame(seconds);
    if (DefenseHeat > 0.f && seconds > 0 && !Game::Paused())
    {
        DefenseHeat = FMath::Max(0.f, DefenseHeat - float(seconds) * .24f);
        if (DefenseHeat <= .35f) DefenseCooling = false;
    }

    if (refire > 0)
        refire -= (float)seconds;

    locked = false;
    centered = false;

    if (!ship)
        return;

    if (orders == WeaponsOrders::POINT_DEFENSE && enabled && !DefenseCooling)
        SelectTarget();

    // Simulated seconds. New tracks preempt the hold, including during return.
    if (orders != WeaponsOrders::POINT_DEFENSE)
        DefenseHoldRemaining = 0.f;
    else if (target)
        DefenseHoldRemaining = 3.f;
    else if (seconds > 0 && !Game::Paused())
        DefenseHoldRemaining = FMath::Max(0.f, DefenseHoldRemaining - float(seconds));

    // Destroyed or disabled weapons drop any live beams immediately.
    if (beams && (!enabled || availability <= crit_level))
    {
        KillBeams();
        return;
    }

    if (beams && !target) {
        for (int i = 0; i < nbarrels; i++) {
            if (beams[i]) {
                // aim beam straight:
                Aim();
                SetBeamPoints(false);
                return;
            }
        }
    }

    if (design->self_aiming) {
        // Automatic mounts also slew in dedicated and headless worlds without a UI clock.
        if (orders == WeaponsOrders::POINT_DEFENSE || orders == WeaponsOrders::AUTO)
            aim_time = Game::GetGameTime() - uint32(FMath::Clamp(seconds * 1000., 0., 1000.));
        Track(target, subtarget);
    }
    else if (turret) {
        ZeroAim();
    }

    if (ship->CheckFire())
        return;

    // aim beam at target:
    bool aim_beams = false;

    if (beams) {
        for (int i = 0; i < nbarrels; i++) {
            if (beams[i]) {
                aim_beams = true;
                SetBeamPoints(true);
                break;
            }
        }
    }

    if (!aim_beams) {
        if (ripple_count > 0) {
            if (Fire())
                ripple_count--;
        }
        else if (locked && !blocked) {
            if (!ship->IsHostileTo(target))
                return;

            if (orders == WeaponsOrders::AUTO && centered) {
                if (energy >= design->charge &&
                    (ammo < 0 || (target && target->GetIntegrity() >= 1)) &&
                    objective.Length() < design->max_range)
                {
                    Fire();
                }
            }
            else if (orders == WeaponsOrders::POINT_DEFENSE) {
                if (energy >= design->min_charge &&
                    (ammo < 0 || (target && target->GetIntegrity() >= 1)) &&
                    objective.Length() < design->max_range)
                {
                    Fire();
                }
            }
        }
    }
}

// +----------------------------------------------------------------------+

void Weapon::Distribute(double delivered_energy, double seconds)
{
    if (UsesWatts()) {
        if (seconds < 0.01)
            seconds = 0.01;

        // convert Joules to Watts:
        energy = (float)(delivered_energy / seconds);
    }
    else if (!Game::Paused()) {
        energy += (float)(delivered_energy * 1.25);

        if (energy > capacity)
            energy = capacity;
        else if (energy < 0)
            energy = 0.0f;
    }
}

// +--------------------------------------------------------------------+

bool Weapon::Update(SimObject* obj)
{
    if (obj == target) {
        target = 0;
    }
    else if (beams) {
        for (int i = 0; i < nbarrels; i++)
            if (obj == beams[i])
                beams[i] = 0;
    }

    return SimObserver::Update(obj);
}

const char* Weapon::GetObserverName() const
{
    static char iname[256];
    sprintf_s(iname, "Weapon %s", design->name.data());
    return iname;
}

// +--------------------------------------------------------------------+

void Weapon::SetFiringOrders(WeaponsOrders o)
{
    if (o >= WeaponsOrders::MANUAL && o <= WeaponsOrders::POINT_DEFENSE)
        orders = o;
}

void Weapon::SetControlMode(WeaponsControl m)
{
    if (m >= WeaponsControl::SINGLE_FIRE && m <= WeaponsControl::SALVO_FIRE)
        control = m;
}

void Weapon::SetSweep(WeaponsSweep s)
{
    if (s >= WeaponsSweep::SWEEP_NONE && s <= WeaponsSweep::SWEEP_WIDE)
        sweep = s;
}

// +--------------------------------------------------------------------+

bool Weapon::CanTarget(uint32 classification) const
{
    return (design->target_type & classification) ? true : false;
}

// +--------------------------------------------------------------------+

void Weapon::SetTarget(SimObject* targ, SimSystem* sub)
{
    // check self targeting:
    if (targ == (SimObject*)ship)
        return;

    // check target class filter:
    if (targ) {
        switch (targ->GetType()) {
        case ESimObject::SHIP: {
            Ship* tgt_ship = (Ship*)targ;

            if (((int)tgt_ship->GetClassification() & design->target_type) == 0)
                return;
        } break;

        case ESimObject::SHOT: {
            const auto* Incoming=static_cast<const SimShot*>(targ);
            if (!CanTarget(uint32(CLASSIFICATION::DRONE)) || !ship ||
                Incoming->GetIFF()==ship->GetIFF() || Incoming->GetLife()<=0 ||
                Incoming->IsPrimary() || Incoming->IsDecoy() || !Incoming->GetDesign() ||
                !Incoming->GetDesign()->guided || Incoming->GetDesign()->probe ||
                Incoming->GetDesign()->decoy_type || Incoming->GetDesign()->damage<=0) return;
        } break;

        case ESimObject::DRONE: {
            if ((design->target_type & (int)CLASSIFICATION::DRONE) == 0)
                return;
        } break;

        default:
            return;
        }
    }

    // if ok, target this object:
    if (target != targ) {
        Ignore(target);
        target = targ;

        if (target)
            Observe(target);
    }

    subtarget = sub;
}

// +--------------------------------------------------------------------+

// Use the same precision gate when slewing and when refining a bolt's launch axis.
static bool PrecisionDefenceGun(const WeaponDesign& Gun)
{
    return Gun.name == "Phalanx Cannon" || Gun.name == "Vanguard" ||
           Gun.name == "Rail-12" || Gun.name == "Rail-12 Inverted";
}

static FVector InterceptPoint(const SimObject& Incoming, const FVector& Muzzle,
    const FVector& BaseVelocity, double Speed)
{
    const FVector Position = Incoming.GetLocation();
    const FVector R = Position - Muzzle;
    const FVector V = Incoming.GetVelocity() - BaseVelocity;
    // At crossing angles a constant-speed lead can miss a boosting
    // missile by several hull lengths. Project its motor and drag over
    // the short bolt flight only, using Physical's integration order.
    if (Incoming.GetType()==ESimObject::SHOT && Speed>0. && R.SizeSquared()<=FMath::Square(Speed*.45))
    {
        const auto& Round=static_cast<const SimShot&>(Incoming);
        const auto* Motor=Round.GetDesign();
        const double Slice=Physical::GetSubFrameLength();
        if (Motor && Motor->guided && Round.GetMass()>0. && Slice>0. && !Round.IsPrimary())
        {
            const double Frame=FMath::Clamp(Game::FrameTime(),1./120.,.05);
            const double Drag=Round.GetDrag();
            const double Decay=FMath::Exp(-Drag*Slice);
            const FVector Axis=Round.GetCam().vpn()/Round.GetMass();
            FVector Delta=R, Velocity=Round.GetVelocity();
            double Force=Round.GetThrust(), Time=0.;
            double Gap=R.Size();
            // Bound prediction cost even at unusual substep settings.
            for (int Step=0; Step<64 && Time<.45; ++Step)
            {
                const FVector Before=Delta;
                double Remaining=Frame;
                while (Remaining>1.e-8 && Step<64)
                {
                    const double Dt=FMath::Min(Slice,Remaining);
                    Velocity=(Velocity+Axis*(Force*Dt))*(Dt==Slice ? Decay : FMath::Exp(-Drag*Dt));
                    Delta+=(Velocity-BaseVelocity)*Dt;
                    Remaining-=Dt;
                    if (Remaining>1.e-8) ++Step;
                }
                Time+=Frame;
                const double NextGap=Delta.Size()-Speed*Time;
                if (NextGap<=0.)
                    return Muzzle+FMath::Lerp(Before,Delta,Gap/FMath::Max(UE_SMALL_NUMBER,Gap-NextGap));
                Gap=NextGap;
                Force=Force<Motor->thrust ? Force+Frame*5000. : Motor->thrust;
            }
        }
    }
    const double Closing = -FVector::DotProduct(R, V);
    const double D = Closing*Closing + (Speed*Speed - V.SizeSquared()) * R.SizeSquared();
    if (D < 0.) return Position;
    const double Denominator = Closing + FMath::Sqrt(D);
    return Denominator > UE_SMALL_NUMBER ? Position + V * (R.SizeSquared() / Denominator) : Position;
}

void Weapon::SelectTarget()
{
    bool        select_locked = false;
    // Editor salvo diagnostics record only the furthest eligibility step per missile.
    const auto TraceGate = [this](SimObject* Candidate, uint8 Stage)
    {
        if (Candidate && orders == WeaponsOrders::POINT_DEFENSE && Candidate->GetType() == ESimObject::SHOT)
            static_cast<SimShot*>(Candidate)->NoteScreen(ship->GetIFF(),Stage);
#if WITH_EDITOR
        static const bool Enabled = FParse::Param(FCommandLine::Get(), TEXT("SSWOrionSalvo"));
        if (Enabled && Candidate)
        {
            static TMap<int32,uint8> Progress;
            uint8& Best = Progress.FindOrAdd(Candidate->GetIdentity());
            if (Stage > Best)
            {
                Best = Stage;
                UE_LOG(LogTemp, Display, TEXT("[SalvoGate] id=%d stage=%d"), Candidate->GetIdentity(), int32(Stage));
            }
        }
#endif
    };
    SimObject* targ = 0;
    double      dist = 1e9;
    double      az = 0;
    double      el = 0;

    if (ammo && enabled && (availability > crit_level)) {
        ZeroAim();

        ListIter<SimContact> contact = ship->GetContactList();
        const bool CloseIn = (design->name == "Phalanx Cannon") != 0;

        double BestCost = 1.e30;
        int BestPriority = 0;
        // Shared contacts can support another ship only under point-defence
        // orders. Do not broaden general AI threat or warning queries.
        const bool Defense = orders == WeaponsOrders::POINT_DEFENSE;
        const bool GridAuto = orders==WeaponsOrders::AUTO && ship->GetClassification()==CLASSIFICATION::DEFSAT;
        const bool Pulse = GridAuto && design->name=="GOD Pulse Cannon";
        const bool InterceptorOnly = Defense && design->name == "Mk7 Interceptor";
        const bool Assist = Defense && ship->IsStarship() && ship->GetIFF() > 0 &&
            ship->CanShareTracks();
        if (!GridAuto && (design->target_type & (int)CLASSIFICATION::DRONE)) {
            while (++contact) {
                SimShot* c_shot = contact->GetShot();
                TraceGate(c_shot,1);

                if (c_shot && c_shot->GetLife() > 0 && !c_shot->HasDefenseCover(ship->GetIFF())) {
                    const bool Direct = c_shot->IsTracking(ship) ||
                        (Defense && SSWPointDefence::Inbound(*ship,*c_shot));
                    const Ship* WardHull=ship->GetWard();
                    const bool WardThreat=Assist && contact->HasFix() && WardHull &&
                        SSWPointDefence::InboundToWard(*ship,*c_shot);
                    if (!Direct && !WardThreat && !contact->Threat(ship)) {
                        if (!Assist || !contact->HasFix() || !ship->IsHostileTo(c_shot) ||
                            c_shot->GetRegion() != ship->GetRegion() || c_shot->IsPrimary() ||
                            c_shot->IsDecoy() || !c_shot->GetDesign() || !c_shot->GetDesign()->guided ||
                            c_shot->GetDesign()->probe || c_shot->GetDesign()->decoy_type ||
                            c_shot->GetDesign()->damage <= 0) continue;
                        const auto* Aim = c_shot->GetTarget();
                        if (!Aim || Aim->GetType() != ESimObject::SHIP) continue;
                        const auto* Ally = static_cast<const Ship*>(Aim);
                        if (Ally->GetRegion() != ship->GetRegion() || Ally->GetIFF() != ship->GetIFF() ||
                            Ally->IsDead() || Ally->IsDying()) continue;
                    }
                    const bool CarrierThreat=WardThreat && WardHull->GetClassification()==CLASSIFICATION::CARRIER;
                    const int Priority=Defense ? (CarrierThreat ? 2 : Direct ? 1 : 0) : 0;
                    if (Priority<BestPriority) continue;
                    TraceGate(c_shot,2);
                    const double Distance = FVector::Dist(c_shot->GetLocation(), muzzle_pts[0]);
                    if (Distance < design->min_range) continue;
                    const bool PreTrack=Distance>design->max_range;
                    if (PreTrack)
                    {
                        // Slew in advance for a closing contact. FireBarrel
                        // still checks actual muzzle range at release.
                        if (!CloseIn || !Defense) continue;
                        const FVector R=c_shot->GetLocation()-muzzle_pts[0];
                        const FVector V=c_shot->GetVelocity()-ship->GetVelocity();
                        const double Closing=-FVector::DotProduct(R,V);
                        if (Closing<=0. || (R+V*FMath::Min(.4,Closing/FMath::Max(1.,V.SizeSquared()))).SizeSquared()>
                            FMath::Square(double(design->max_range))) continue;
                    }
                    // A Mk7 cannot arm during the first second. Do not
                    // reserve a terminal track that needs immediate gunfire.
                    if (InterceptorOnly)
                    {
                        const Ship* Protected=Direct ? ship : ship->GetWard();
                        if (Protected && SSWPointDefence::Inbound(*Protected,*c_shot))
                        {
                            const FVector R=c_shot->GetLocation()-Protected->GetLocation();
                            const FVector V=c_shot->GetVelocity()-Protected->GetVelocity();
                            if (-FVector::DotProduct(R,V)<=V.SizeSquared()) continue;
                        }
                    }
                    TraceGate(c_shot,3);
                    const FVector Point = Defense && design->primary && !design->beam && shot_speed > 0
                        ? InterceptPoint(*c_shot, muzzle_pts[0], ship->GetVelocity(), shot_speed)
                        : c_shot->GetLocation();
                    if (!CanLockPoint(Point, az, el)) {
                        if (InsideDeckArc(ship,design,mount_rel.Y,(Point-aim_cam.Pos()).GetSafeNormal()))
                            TraceGate(c_shot,4);
                        continue;
                    }
                    TraceGate(c_shot,5);

                    // Both axes slew concurrently. Charge the distance the threat can
                    // travel during traverse, retaining a small margin for a track in hand.
                    // Prefer shots that can be taken right now.
                    double Cost = Distance + (PreTrack ? design->max_range : 0.);
                    if (Defense && design->slew_rate > 0)
                    {
                        const double Turn = FMath::Max(fabs(FMath::FindDeltaAngleRadians(double(old_azimuth),az)), fabs(el+old_elevation));
                        const double Speed = (c_shot->GetVelocity()-ship->GetVelocity()).Size();
                        Cost += Speed * (Turn/design->slew_rate - (target == c_shot ? .06 : 0.));
                    }
                    // A traversing neighbour is a soft claim. Allow redundant
                    // coverage if nothing else can be engaged in time.
                    if (Defense && (!guided || InterceptorOnly) && c_shot->OtherStationTracking(ship->GetIFF(),ship->GetIdentity(),index))
                        Cost += .30 * (c_shot->GetVelocity()-ship->GetVelocity()).Size();
                    if (CloseIn && CarrierThreat)
                    {
                        // Sort on remaining distance to the protected hull,
                        // keeping some preference for a short bolt flight.
                        Cost += .75 * (FVector::Dist(c_shot->GetLocation(),WardHull->GetLocation())-Distance);
                    }
                    if (Priority>BestPriority || Cost < BestCost)
                    {
                        BestPriority = Priority;
                        BestCost = Cost;
                        targ = c_shot;
                        dist = Distance;
                    }
                }
            }
        }

        // Reserve close-in belts for incoming ordnance during point defence.
        dist *= 0.2;
        contact.reset();
        // A nearby ship cannot preempt an eligible missile on a defensive mount.
        const bool MissilePriority = orders == WeaponsOrders::POINT_DEFENSE && (CloseIn || InterceptorOnly || targ);
        const bool RankShips = !ship->IsPlayer() && !ship->HasNetworkPilot();
        Ship* Ward = ship->GetWard();
        double BestShipScore = 0.;
        bool FoundFighter = false;
        while (!MissilePriority && ++contact) {
            Ship* c_ship = contact->GetShip();
            if (!c_ship) continue;

            // can we lock onto this target?
            if (ship->IsHostileTo(c_ship) &&
                ((int)c_ship->GetClassification() & design->target_type) &&
                c_ship->GetWeapons().size() > 0)
            {
                // distance from self to target:
                double distance = FVector(c_ship->GetLocation() - muzzle_pts[0]).Length();

                if (GridAuto && distance < design->min_range) continue;
                if (distance < design->max_range && distance < dist) {
                    double Score = 0.;
                    const bool Fighter = Pulse && (uint32(c_ship->GetClassification()) & uint32(CLASSIFICATION::DROPSHIPS)) != 0;
                    if (RankShips)
                    {
                        if (c_ship->IsDead() || c_ship->IsDying() || c_ship->InTransition() ||
                            c_ship->GetRegion()!=ship->GetRegion() || !contact->HasFix()) continue;
                        Score = ShipTactics::Priority(distance, design->max_range,
                            Ward && c_ship->GetTarget()==Ward, c_ship->GetTarget()==ship,
                            c_ship==ship->GetTarget(), c_ship==target);
                        if ((FoundFighter && !Fighter) || (Fighter == FoundFighter && Score <= BestShipScore)) continue;
                    }
                    FVector Aim = c_ship->GetLocation();
                    if (RankShips && !guided && !design->beam &&
                        shot_speed > 0. && !c_ship->IsGroundUnit())
                    {
                        // An aircraft visible now may already be leaving this turret's arc.
                        const FVector R = contact->Location() - muzzle_pts[0];
                        const FVector V = contact->EstimatedVelocity() - ship->GetVelocity();
                        const double T = ShipTactics::LeadSeconds(R.SizeSquared(), R | V, V.SizeSquared(),
                                                                 shot_speed, design->max_range);
                        if (T <= 0. || T * shot_speed < design->min_range) continue;
                        Aim = contact->Location() + V*T;
                    }
                    select_locked = CanLockPoint(Aim, az, el);
                    if (select_locked) {
                        targ = c_ship;
                        if (RankShips) { BestShipScore = Score; FoundFighter=Fighter; }
                        else dist = distance;
                    }
                }
            }
        }
    }

    if (!ammo || !enabled) {
        SetTarget(0, 0);
        locked = false;
    }
    else {
        SetTarget(targ, 0);
        if (targ && target == targ && targ->GetType() == ESimObject::SHOT) {
            TraceGate(targ,6);
            if ((!guided || design->name=="Mk7 Interceptor") && orders == WeaponsOrders::POINT_DEFENSE && refire <= .1f && energy > design->min_charge &&
                IsPowerOn() && !blocked)
                static_cast<SimShot*>(targ)->TrackForDefense(ship->GetIFF(),ship->GetIdentity(),index);
        }
    }
}

// +--------------------------------------------------------------------+

int Weapon::Track(SimObject* targ, SimSystem* sub)
{
    if (ammo && enabled && (availability > crit_level)) {
        firing = 0;
        Aim();
    }
    else if (turret) {
        ZeroAim();
    }

    return locked;
}

// +--------------------------------------------------------------------+

bool SSWSalvo::HasSalvoCapacity(double Integrity, double Committed, int32 Count, bool Capital, bool Urgent)
{
    if (Integrity <= 0.) return false;
    // Permit one follow-up for a close threat even when a kill is predicted.
    if (Urgent && Count < 2) return true;
    return Count < (Capital ? 8 : 2) && Committed < Integrity;
}

bool SSWSalvo::AuthorizeAISalvo(Ship* Shooter, Ship* Victim, const WeaponDesign* Round, bool Reassign)
{
    if (!Shooter || !Victim || !Round || Round->probe ||
        (!Reassign && (Shooter->IsPlayer() || Shooter->HasNetworkPilot()))) return true;
    const auto Deny=[&](const TCHAR* Reason)
    {
        UE_LOG(LogTemp,VeryVerbose,TEXT("[Salvo] shooter=%d target=%d reassign=%d reason=%s"),
            Shooter->GetIdentity(),Victim->GetIdentity(),int32(Reassign),Reason);
        return false;
    };
    if (Reassign && Shooter->CheckFire()) return Deny(TEXT("ship-check-fire"));
    auto* Director = Shooter->GetDirector();
    auto* PilotAI = Director ? Director->AsShipAI() : nullptr;
    const auto* Controller = PilotAI ? PilotAI->GetTacticalController() : nullptr;
    const bool CountSalvo = !Round->primary && Round->guided;
    if (Controller && !Controller->PermitsShipEngagement(Victim,nullptr)) return Deny(TEXT("tactical-controller"));
    if (!CountSalvo) return true;
    SimContact* Track = Shooter->FindContact(Victim);
    if (!Track || !Track->HasFix()) return Deny(TEXT("sensor-fix"));
    if (const SimElement* Flight=Shooter->GetElement())
    {
        if (!Flight->Doctrine.AllowsRelease(Victim->IsStarship(),
            FVector::DistSquared(Track->Location(),Shooter->GetLocation()),Round->max_range))
        {
            return Deny(TEXT("mission-release-policy"));
        }
    }
    double Committed = 0.;
    int32 Count = 0;
    ListIter<SimShot> It = Victim->GetThreatList();
    while (++It) {
        SimShot* Inbound = It.value();
        if (!Inbound || !Inbound->GetLife() || Inbound->GetIFF() != Shooter->GetIFF() ||
            !Inbound->HasSeekerAssignment(Victim) || !Inbound->GetDesign() ||
            Inbound->GetDesign()->damage_type != Round->damage_type) continue;
        ++Count;
        Committed += FMath::Max(0.f, Inbound->GetDesign()->GetDamage());
    }
    const Ship* Ward = Shooter->GetWard();
    const bool Urgent = (Track->Threat(Shooter) && FVector::DistSquared(Track->Location(), Shooter->GetLocation()) < 25.e6) ||
        (Ward && Track->Threat(Ward) && FVector::DistSquared(Track->Location(), Ward->GetLocation()) < 25.e6);
    return HasSalvoCapacity(Victim->GetIntegrity(), Committed, Count, Victim->IsStarship(), Urgent) || Deny(TEXT("salvo-capacity"));
}

SimShot* Weapon::Fire()
{
    const Sim* Simulation = Sim::GetSim();
    if (Game::Paused() || (Simulation && !Simulation->HasSimulationAuthority()))
        return nullptr;

    if (!ship || !design || nbarrels <= 0)
        return nullptr;

    if (ship->CheckFire())
        return 0;

    if (design->damage>0 && !design->probe && !design->decoy_type && orders!=WeaponsOrders::POINT_DEFENSE &&
        ship->GetRegion() && !ship->GetRegion()->AllowsPatrolFire(*ship,target))
        return nullptr;

    if (target && target->GetType() == ESimObject::SHIP && orders != WeaponsOrders::POINT_DEFENSE &&
        !SSWSalvo::AuthorizeAISalvo(ship, static_cast<Ship*>(target), design)) return nullptr;

    if (ship->IsStarship() && target && !centered)
        return 0;

    if (beams && active_barrel >= 0 && active_barrel < nbarrels && beams[active_barrel])
        return 0;

    SimShot* shot = 0;

    if (ammo && enabled &&
        (refire <= 0) && (energy > design->min_charge) &&
        (availability > crit_level))
    {
        const bool DefensiveRelease = orders == WeaponsOrders::POINT_DEFENSE && target &&
            target->GetType() == ESimObject::SHOT;
        if (DefensiveRelease && design->name=="Phalanx Cannon" &&
            FVector::DistSquared(target->GetLocation(),muzzle_pts[0])>FMath::Square(double(design->max_range)))
            return nullptr;
        refire = design->refire_delay;

        // The authoritative simulation creates gun and missile shots.
        if (active_barrel < 0) {
            for (int i = 0; i < nbarrels; i++) {
                const bool LastRound = ammo == 1 && design->name == "Phalanx Cannon";
                SimShot* Released = FireBarrel(i);
                if (Released || !DefensiveRelease) shot = Released;
                if (LastRound && shot) break;
            }
        }
        else {
            shot = FireBarrel(active_barrel);
            ++active_barrel;

            if (active_barrel >= nbarrels) {
                active_barrel = 0;
                refire += design->salvo_delay;
            }
        }

        if (DefensiveRelease && !shot) {
            // A rejected release used no ammunition. Allow the next barrel to
            // try at the next simulation step without charging a reload.
            refire = 0.f;
            return nullptr;
        }
        if (design->ripple_count > 0 && ripple_count <= 0)
            ripple_count = design->ripple_count - 1;

        if (Status != SYSTEM_STATUS::NOMINAL)
            refire *= 2;
    }

    return shot;
}

// +--------------------------------------------------------------------+

SimShot* Weapon::NetFirePrimary(SimObject* tgt, SimSystem* sub, int count)
{
    SimShot* shot = 0;

    if (!ship || !design || nbarrels <= 0 || count <= 0 || !IsPrimary() || Game::Paused())
        return shot;

    // A batched release may not spill into the next belt during the feed delay.
    if (design->name == "Phalanx Cannon")
    {
        if (ammo <= 0 || refire > 0) return nullptr;
        count = FMath::Min(count, ammo);
    }
    if (active_barrel < 0 || active_barrel >= nbarrels)
        active_barrel = 0;

    target = tgt;
    subtarget = sub;
    aim_time = 0;

    for (int i = 0; i < count; i++) {
        shot = FireBarrel(active_barrel++);

        if (active_barrel >= nbarrels) {
            active_barrel = 0;
            refire += design->salvo_delay;
        }
    }

    if (target)
        Observe(target);

    return shot;
}

SimShot* Weapon::NetFireSecondary(SimObject* tgt, SimSystem* sub, DWORD objid)
{
    SimShot* shot = 0;

    if (!ship || !design || nbarrels <= 0 || IsPrimary() || Game::Paused())
        return shot;

    if (active_barrel < 0 || active_barrel >= nbarrels)
        active_barrel = 0;

    target = tgt;
    subtarget = sub;
    aim_time = 0;

    shot = FireBarrel(active_barrel++);

    if (active_barrel >= nbarrels) {
        active_barrel = 0;
        refire += design->salvo_delay;
    }

    if (shot)
        shot->SetObjID(objid);

    if (target)
        Observe(target);

    return shot;
}

// +--------------------------------------------------------------------+

// Solve in the firing ship's velocity frame. The rendered barrel may be
// displaced from the logical mount used for preliminary tracking.
SimShot* Weapon::FireBarrel(int n)
{
    if (!ship || !design || n < 0 || n >= nbarrels || (ammo == 0 && design->name == "Phalanx Cannon"))
        return nullptr;

    const FVector& base_vel = ship->GetVelocity();
    SimShot* shot = 0;
    SimRegion* region = ship->GetRegion();

    const Sim* Simulation = Sim::GetSim();
    if (!region || Game::Paused() || (Simulation && !Simulation->HasSimulationAuthority()))
        return nullptr;

    const bool Defending = target && target->GetType() == ESimObject::SHOT;
    if (orders==WeaponsOrders::POINT_DEFENSE && design->name=="Mk7 Interceptor" && !Defending)
        return nullptr;
    if (Defending)
    {
        const auto* Incoming = static_cast<const SimShot*>(target);
        if (DefenseCooling || Incoming->GetLife() <= 0 || Incoming->HasDefenseCover(ship->GetIFF()))
            return nullptr;
    }
    // Check each barrel as earlier barrels in a ripple may have filled the allocation.
    if (target && target->GetType() == ESimObject::SHIP && orders != WeaponsOrders::POINT_DEFENSE &&
        !SSWSalvo::AuthorizeAISalvo(ship, static_cast<Ship*>(target), design)) return nullptr;
    firing = 1;
    Aim();

    Camera rail_cam;
    rail_cam.Clone(aim_cam);

    // Aim can change between Orient and this individual barrel release.
    if (design->turret.length())
        muzzle_pts[n] = MountedWeaponGeometry::Muzzle(*ship,aim_cam,mount_rel,rel_pts[n]);
    else if (design->name=="Mk7 Interceptor")
        muzzle_pts[n] = MountedWeaponGeometry::Station(*ship,rel_pts[n]);
    FVector shotpos = muzzle_pts[n];
    Camera NativeRail;
    const bool HasNativeMuzzle=ship->GetNativeWeaponMuzzle(this,n,shotpos,NativeRail);
    // Keep defensive trajectories deterministic even when a presentation actor exists.
    const FVector FlashPosition=HasNativeMuzzle ? shotpos : muzzle_pts[n];
    if (Defending) shotpos = muzzle_pts[n];
    else if (HasNativeMuzzle) rail_cam.Clone(NativeRail);
    const bool bRackRelease = !design->primary && guided && !turret && ship->IsDropship();
    const bool CloseIn = (design->name == "Phalanx Cannon") != 0;
    if (CloseIn)
    {
        if (orders == WeaponsOrders::POINT_DEFENSE && !Defending) return nullptr;
        if (Defending && (!IsPowerOn() || !locked || !centered)) return nullptr;
        if (target)
        {
            const double RangeSq = FVector::DistSquared(shotpos, target->GetLocation());
            if (RangeSq < FMath::Square(double(design->min_range)) ||
                RangeSq > FMath::Square(double(design->max_range))) return nullptr;
        }
    }
    if (!bRackRelease && !CloseIn && !design->beam && design->length > 0)
        shotpos = shotpos + ((HasNativeMuzzle && !design->primary && !design->self_aiming)?rail_cam.vpn():aim_cam.vpn()) * design->length;

    // Recheck the physical launch axis after slew, spread and socket resolution.
    const FVector Axis = (design->primary || (turret && design->self_aiming)) ? aim_cam.vpn() : rail_cam.vpn();
    if (!InsideDeckArc(ship,design,mount_rel.Y,Axis)) return nullptr;
    // A short traverse may cross a blind sector, but cannot release there.
    if (design->turret.length() && design->self_aiming &&
        (old_azimuth < aim_az_min-1.e-5 || old_azimuth > aim_az_max+1.e-5)) return nullptr;

    // guns may be slewed towards target:
    if (design->primary) {
        shot = CreateShot(shotpos, aim_cam, design, ship);

        if (shot) {
            if (Defending && (CloseIn || (orders == WeaponsOrders::POINT_DEFENSE && PrecisionDefenceGun(*design))))
            {
                const FVector AimPoint = (InterceptPoint(*target, shotpos, base_vel, shot_speed) - shotpos).GetSafeNormal();
                if (FVector::DotProduct(AimPoint, aim_cam.vpn()) > .99985 && InsideDeckArc(ship,design,mount_rel.Y,AimPoint))
                    shot->SetVelocity(AimPoint * shot_speed);
            }
            shot->SetVelocity(shot->GetVelocity() + base_vel);
        }
    }

    // missiles always launch in rail direction:
    else {
        // unless they are on a mobile launcher
        if (turret && design->self_aiming) {
            shot = CreateShot(shotpos, aim_cam, design, ship);
            if (shot)
                shot->SetVelocity(base_vel);
        }
        else {
            shot = CreateShot(shotpos, rail_cam, design, ship);
            if (shot) {

                // Stars45 Weapon::Fire: local eject vector times legacy orientation.
                Matrix Orient = ship->GetCam().Orientation();
                if (aim_azimuth != 0.0) Orient.Yaw(aim_azimuth);
                if (aim_elevation != 0.0) Orient.Pitch(aim_elevation);
                const FVector& EjectLocal = design->eject;
                const FVector eject(
                    Orient(0,0)*EjectLocal.X + Orient(1,0)*EjectLocal.Y + Orient(2,0)*EjectLocal.Z,
                    Orient(0,1)*EjectLocal.X + Orient(1,1)*EjectLocal.Y + Orient(2,1)*EjectLocal.Z,
                    Orient(0,2)*EjectLocal.X + Orient(1,2)*EjectLocal.Y + Orient(2,2)*EjectLocal.Z);
                const FVector NativeEject=rail_cam.vrt()*EjectLocal.X+rail_cam.vup()*EjectLocal.Y+rail_cam.vpn()*EjectLocal.Z;
                if (bRackRelease)
                    shot->BeginRackRelease(base_vel, ship->GetCam().vup());
                else
                    shot->SetVelocity(base_vel + (HasNativeMuzzle && !Defending ? NativeEject : eject));
            }
        }

        if (shot && visible_stores[n]) {
            GRAPHIC_DESTROY(visible_stores[n]);
        }
    }

    if (shot) {
        shot->SetSourceWeapon(this);
        if (CloseIn) APhalanxCannonTurretActor::NotifyRelease(*ship,*this,n);
#if WITH_EDITOR
        if (Defending && FParse::Param(FCommandLine::Get(), TEXT("SSWOrionSalvo")))
            UE_LOG(LogTemp, Display, TEXT("[SalvoFire] %s gun=%s native=%d offset=%.4f range=%.0f railDot=%.6f leadDot=%.6f elevation=%.2f station=%s round=%d barrel=%d slot=%d ammoBefore=%d"),
                ANSI_TO_TCHAR(ship->GetName()), ANSI_TO_TCHAR(design->name.data()), int(HasNativeMuzzle),
                FVector::Distance(FlashPosition,muzzle_pts[n]), FVector::Distance(shotpos,target->GetLocation()),
                HasNativeMuzzle ? FVector::DotProduct(NativeRail.vpn(),aim_cam.vpn()) : 0.,
                FVector::DotProduct(aim_cam.vpn(),(obj_w-shotpos).GetSafeNormal()),
                FMath::RadiansToDegrees(FMath::Asin(FVector::DotProduct(NativeRail.vpn(),ship->GetCam().vup()))),
                *mount_rel.ToString(), shot->GetIdentity(), n+1, GetIndex(), ammo);
#endif
        if (target && target->GetType()==ESimObject::SHOT)
        {
            shot->AssignInterceptor(static_cast<SimShot*>(target));
            DefenseHeat = FMath::Min(1.f, DefenseHeat + .075f);
            DefenseCooling = DefenseHeat >= 1.f;
        }
        if (!shot->IsBeam() && design->graphic_type == Graphic::BOLT &&
            target && target->GetType() == ESimObject::SHIP &&
            ship->GetSensor() && ship->GetSensor()->IsTracking(target))
        {
            Ship* LockedShip = static_cast<Ship*>(target);
            if (LockedShip->GetIFF() > 0 && LockedShip->GetIFF() != ship->GetIFF())
                shot->SetBoltAssistTarget(LockedShip);
        }
        // Successful legacy fire event only; the flash never applies damage.
        if(!bRackRelease && (design->flash.length() || design->flash_img) && design->flash_scale>0)
            Explosion::QueueMuzzleFlash(FlashPosition,shot->GetCam().vpn(),design->flash_scale,region,ship,ANSI_TO_TCHAR(design->flash.data()));
        if (ammo > 0)
        {
            --ammo;
            if (!ammo && design->name == "Phalanx Cannon")
            {
                // Only an empty belt touches the armory. Keep the mount unavailable during transfer.
                for (ListIter<WeaponGroup> Groups=ship->GetWeapons(); ++Groups;)
                    if (Groups->LoadPhalanxBelt(*this)>0)
                    {
                        refire = FMath::Max(refire, 4.f);
                        break;
                    }
            }
            OnStoresChanged.Broadcast();
        }

        if (guided && target)
            shot->SeekTarget(target, subtarget);

        float shot_load;
        if (energy > design->charge)
            shot_load = design->charge;
        else
            shot_load = energy;

        energy -= shot_load;
        shot->SetCharge(shot_load * GetOperatingAvailability());

        if (target && design->flak && !design->guided) {
            double speed = shot->GetVelocity().Length();
            double range = (target->GetLocation() - shot->GetLocation()).Length();

            if (speed > KINDA_SMALL_NUMBER && range > design->min_range && range < design->max_range) {
                shot->SetFuse(range / speed);
            }
        }

        region->InsertObject(shot);
        if (design->damage>0 && !design->probe && !design->decoy_type)
            region->NoteOffensiveRelease(*ship,target);
        if (design->damage>0)
            region->RecordCombat(SimRegion::ECombatKind::Release,ship->GetIdentity(),
                target ? target->GetIdentity() : 0,shot->GetIdentity());

        if (beams) {
            beams[n] = shot;
            Observe(beams[n]);

            // aim beam at target:
            SetBeamPoints(true);
        }

        if (ship) {
            ShipStats* stats = ShipStats::Find(ship->GetName());

            if (stats) {
                if (design->primary)
                    stats->AddGunShot();
                else if (design->decoy_type == 0 && design->damage > 0)
                    stats->AddMissileShot();
            }
        }
    }

    return shot;
}

SimShot* Weapon::CreateShot(const FVector& loc, const Camera& cam, WeaponDesign* dsn, const Ship* own)
{
    if (!dsn) return nullptr;
    if (dsn->drone)
        return new Drone(loc, cam, dsn, own);
    else
        return new SimShot(loc, cam, dsn, own);
}

// +--------------------------------------------------------------------+

void Weapon::Orient(const Physical* rep)
{
    SimSystem::Orient(rep);

    if (!rep)
        return;

    const FVector ShipLoc = rep->GetLocation();

    // Build ship orientation from camera basis (vrt/right, vup/up, vpn/forward):
    FVector XAxis = rep->GetCam().vrt(); // right
    FVector YAxis = rep->GetCam().vup(); // up
    FVector ZAxis = rep->GetCam().vpn(); // forward

    XAxis = XAxis.GetSafeNormal();
    YAxis = YAxis.GetSafeNormal();
    ZAxis = ZAxis.GetSafeNormal();

    // Defensive orthonormalization:
    ZAxis = (ZAxis - FVector::DotProduct(ZAxis, XAxis) * XAxis).GetSafeNormal();
    YAxis = FVector::CrossProduct(ZAxis, XAxis).GetSafeNormal();

    // UE orientation matrix (rotation only):
    const FMatrix ShipRotM(
        FPlane(XAxis.X, XAxis.Y, XAxis.Z, 0.0f),
        FPlane(YAxis.X, YAxis.Y, YAxis.Z, 0.0f),
        FPlane(ZAxis.X, ZAxis.Y, ZAxis.Z, 0.0f),
        FPlane(0.0f, 0.0f, 0.0f, 1.0f)
    );

    // UE turrets retain their authored local barrels without a legacy Solid.
    // A missing render mesh must never move the battery to the hull origin.
    if (turret || design->turret.length() > 0)
    {
        if (!design->self_aiming)
            ZeroAim();

        // Aim orientation from aim_cam basis:
        FVector AimX = aim_cam.vrt();
        FVector AimY = aim_cam.vup();
        FVector AimZ = aim_cam.vpn();

        AimX = AimX.GetSafeNormal();
        AimY = AimY.GetSafeNormal();
        AimZ = AimZ.GetSafeNormal();

        AimZ = (AimZ - FVector::DotProduct(AimZ, AimX) * AimX).GetSafeNormal();
        AimY = FVector::CrossProduct(AimZ, AimX).GetSafeNormal();

        const FMatrix AimRotM(
            FPlane(AimX.X, AimX.Y, AimX.Z, 0.0f),
            FPlane(AimY.X, AimY.Y, AimY.Z, 0.0f),
            FPlane(AimZ.X, AimZ.Y, AimZ.Z, 0.0f),
            FPlane(0.0f, 0.0f, 0.0f, 1.0f)
        );

        // Turret itself uses aim orientation:
        if (turret)
        {
            turret->MoveTo(mount_loc);
            turret->SetOrientation(AimRotM);
        }

        // Turret base uses ship orientation with one-axis adjustment:
        if (turret_base)
        {
            FMatrix BaseRotM = ShipRotM;

            // Apply axis-specific rotation in local space:
            // NOTE: aim_azimuth/aim_elevation are assumed radians (as in legacy).
            if (design->turret_axis == 1)
            {
                // Pitch about ship "right" axis
                const FQuat PitchQ(XAxis, (float)(aim_elevation + old_elevation));
                BaseRotM = BaseRotM * FQuatRotationMatrix(PitchQ);
            }
            else
            {
                // Yaw about ship "up" axis
                const FQuat YawQ(YAxis, (float)(aim_azimuth + old_azimuth));
                BaseRotM = BaseRotM * FQuatRotationMatrix(YawQ);
            }

            turret_base->MoveTo(mount_loc);
            turret_base->SetOrientation(BaseRotM);
        }

        for (int i = 0; i < nbarrels; i++)
        {
            // muzzle_pts = mount_loc + (AimRot * rel_pt)
            muzzle_pts[i] = design->turret.length()
                ? MountedWeaponGeometry::Muzzle(*ship,aim_cam,mount_rel,rel_pts[i])
                : mount_loc + AimRotM.TransformVector(rel_pts[i]);

            if (visible_stores[i])
            {
                visible_stores[i]->SetOrientation(AimRotM);
                visible_stores[i]->MoveTo(muzzle_pts[i]);
            }
        }
    }
    else
    {
        for (int i = 0; i < nbarrels; i++)
        {
            // muzzle_pts = ShipLoc + (ShipRot * rel_pt)
            muzzle_pts[i] = ship && design->name=="Mk7 Interceptor"
                ? MountedWeaponGeometry::Station(*ship,rel_pts[i])
                : ShipLoc + ShipRotM.TransformVector(rel_pts[i]);

            if (visible_stores[i])
            {
                visible_stores[i]->SetOrientation(ShipRotM);
                visible_stores[i]->MoveTo(muzzle_pts[i]);
            }
        }
    }
}

// +--------------------------------------------------------------------+

void Weapon::SetBeamPoints(bool aim)
{
    for (int i = 0; i < nbarrels; i++) {
        if (beams && beams[i]) {
            FVector from = muzzle_pts[i];
            Camera NativeMuzzleFrame;
            if (ship && (!target || target->GetType()!=ESimObject::SHOT))
                ship->GetNativeWeaponMuzzle(this,i,from,NativeMuzzleFrame);
            FVector to;
            double  len = design->length;

            if (len < 1 || len > 1e7)
                len = design->max_range;

            if (len < 1)
                len = 3e5;
            else if (len > 1e7)
                len = 1e7;

            // always use the aim cam, to enforce slew_rate
            to = from + aim_cam.vpn() * len;

            beams[i]->SetBeamPoints(from, to);
        }
    }
}

// +--------------------------------------------------------------------+

void Weapon::Aim()
{
    locked = false;
    centered = false;

    FindObjective();

    if (target) {
        double az = 0;
        double el = 0;

        locked = CanLockPoint(obj_w, az, el, &objective);

        double spread_az = design->spread_az;
        double spread_el = design->spread_el;

        // beam sweep target:
        if (design->beam) {
            double factor = 0;
            double az_phase = 0;
            double el_phase = 0;

            if (target->GetType() == ESimObject::SHIP) {
                Ship* s = (Ship*)target;

                if (s->IsStarship()) {
                    switch (sweep) {
                    default:
                    case WeaponsSweep::SWEEP_NONE:  factor = 0; break;
                    case WeaponsSweep::SWEEP_TIGHT: factor = 1; break;
                    case WeaponsSweep::SWEEP_WIDE:  factor = 2; break;
                    }
                }
            }

            if (factor > 0) {
                factor *= atan2(target->GetRadius(), (double)objective.Z);

                for (int i = 0; i < nbarrels; i++) {
                    if (beams && beams[i]) {
                        az_phase = sin(beams[i]->GetLife() * 0.4 * PI);
                        el_phase = sin(beams[i]->GetLife() * 1.0 * PI);
                        break;
                    }
                }

                az += factor * spread_az * az_phase;
                el += factor * spread_el * el_phase * 0.25;
            }
        }
        else if (!design->beam) {
            if (spread_az > 0)
                az += FMath::FRandRange(-spread_az, spread_az);

            if (spread_el > 0)
                el += FMath::FRandRange(-spread_el, spread_el);
        }

        AimTurret(az, -el);

        // check range for guided weapons:
        if (locked && guided) {
            double range = objective.Length();

            if (range > design->max_track)
                locked = false;
            else if (range > design->max_range) {
                if (firing) {
                    // 1 in 4 chance of locking anyway
                    if (FMath::RandRange(1, 4) != 1)
                        locked = false;
                }
                else {
                    locked = false;
                }
            }
        }

        if (locked) {
            const bool Defense = orders == WeaponsOrders::POINT_DEFENSE && target->GetType() == ESimObject::SHOT;
            FVector tloc = Transform(Defense ? obj_w : target->GetLocation());

            if (tloc.Z > 1) {
                az = atan2(fabs(tloc.X), tloc.Z);
                el = atan2(fabs(tloc.Y), tloc.Z);

                double firing_cone = 10 * DEGREES;

                if (orders == WeaponsOrders::MANUAL)
                    firing_cone = 30 * DEGREES;

                if (Defense && PrecisionDefenceGun(*design))
                    centered = tloc.GetSafeNormal().Z > .99985;
                else if (az < firing_cone && el < firing_cone)
                    centered = true;
            }
        }
    }
    else {
        // A reserved missile drops out of selection while the bolt travels.
        // Hold the last bearing across gaps instead of slewing home between shots.
        if (orders == WeaponsOrders::POINT_DEFENSE && DefenseHoldRemaining > 0.f && design->turret.length())
            AimTurret(old_azimuth, old_elevation);
        else
            AimTurret(aim_az_rest, -aim_el_rest);
    }
}

void Weapon::FindObjective()
{
    ZeroAim();

    if (!target || !design->self_aiming) {
        objective = FVector::ZeroVector;
        return;
    }

    obj_w = target->GetLocation();

    if (subtarget) {
        obj_w = subtarget->GetMountLocation();
    }
    else if (target->GetType() == ESimObject::SHIP) {
        Ship* tgt_ship = (Ship*)target;

        if (tgt_ship->IsGroundUnit())
            obj_w += FVector(0, 150, 0);
    }

    if (target->GetType() == ESimObject::SHOT && design->primary && !design->beam && shot_speed > 0)
    {
        // Solve |R + Vt| = speed*t in the firing ship's local velocity frame.
        const int Barrel = active_barrel >= 0 && active_barrel < nbarrels ? active_barrel : 0;
        obj_w = InterceptPoint(*target, muzzle_pts[Barrel], ship->GetVelocity(), shot_speed);
    }
    else if (!ship->IsPlayer() && !ship->HasNetworkPilot() && !guided && !design->beam &&
             shot_speed > 0. && !subtarget && target->GetType() == ESimObject::SHIP &&
             !static_cast<Ship*>(target)->IsGroundUnit())
    {
        obj_w = InterceptPoint(*target, muzzle_pts[0], ship->GetVelocity(), shot_speed);
    }
    else if (!design->beam && shot_speed > 0) {
        // distance from self to target:
        double distance = FVector(obj_w - muzzle_pts[0]).Length();

        // TRUE shot speed is relative to ship speed:
        FVector eff_shot_vel = ship->GetVelocity() + aim_cam.vpn() * shot_speed - target->GetVelocity();
        double  eff_shot_speed = eff_shot_vel.Length();

        // time to reach target:
        double time = eff_shot_speed > KINDA_SMALL_NUMBER ? distance / eff_shot_speed : 0.0;

        // where the target will be when the shot reaches it:
        obj_w += (target->GetVelocity() - ship->GetVelocity()) * time +
            target->GetAcceleration() * (0.25 * time * time);
    }

    // transform into camera coords:
    objective = Transform(obj_w);
}

FVector Weapon::Transform(const FVector& pt)
{
    // Transform world-space point into aim_cam local camera space:
    //   X = dot(delta, right)
    //   Y = dot(delta, up)
    //   Z = dot(delta, forward)

    const FVector Delta = pt - aim_cam.Pos();

    return FVector(
        FVector::DotProduct(Delta, aim_cam.vrt()),
        FVector::DotProduct(Delta, aim_cam.vup()),
        FVector::DotProduct(Delta, aim_cam.vpn())
    );
}

bool Weapon::CanLockPoint(const FVector& test, double& az, double& el, FVector* obj)
{
    FVector pt = Transform(test);
    bool    bLocked = true;

    // first compute az:
    if (fabs(pt.Z) < 0.1) pt.Z = 0.1;
    az = atan(pt.X / pt.Z);
    if (pt.Z < 0) az -= PI;
    if (az < -PI) az += 2 * PI;

    // Selecting a track only needs elevation. Yaw preserves local Y
    // and aligns forward with the projection onto the XZ plane.
    if (!obj && orders==WeaponsOrders::POINT_DEFENSE && FMath::Abs(pt.Z)>.1)
    {
        pt.Z=FMath::Sqrt(pt.X*pt.X+pt.Z*pt.Z);
    }
    else
    {
        Camera tmp;
        tmp.Clone(aim_cam);
        aim_cam.Yaw(az);
        pt = Transform(test);
        aim_cam.Clone(tmp);
    }

    if (fabs(pt.Z) < 0.1) pt.Z = 0.1;
    el = atan(pt.Y / pt.Z);

    if (obj) *obj = pt;

    // is the target in the basket?
    // clamp if necessary:
    if (az > aim_az_max) { az = aim_az_max; bLocked = false; }
    else if (az < aim_az_min) { az = aim_az_min; bLocked = false; }

    if (el > aim_el_max) { el = aim_el_max; bLocked = false; }
    else if (el < aim_el_min) { el = aim_el_min; bLocked = false; }

    if (IsDrone() && guided) {
        double firing_cone = 10 * DEGREES;

        if (orders == WeaponsOrders::MANUAL)
            firing_cone = 20 * DEGREES;

        if (orders != WeaponsOrders::POINT_DEFENSE && fabs(az) < firing_cone && fabs(el) < firing_cone)
            bLocked = true;
    }

    return bLocked && InsideDeckArc(ship,design,mount_rel.Y,(test-aim_cam.Pos()).GetSafeNormal());
}

// +--------------------------------------------------------------------+

void Weapon::AimTurret(double az, double el)
{
    double seconds = (Game::GetGameTime() - aim_time) / 1000.0;

    // don't let the weapon turn faster than turret slew rate:
    double max_turn = design->slew_rate * seconds;

    az = TurretYawStep(old_azimuth, az, FMath::Max(0.,max_turn));

    if (fabs(el - old_elevation) > max_turn) {
        if (el > old_elevation)
            el = old_elevation + max_turn;
        else
            el = old_elevation - max_turn;
    }

    // On level mounts positive camera pitch points down. Clip after slew so a
    // target outside the basket cannot pull the displayed gun through the deck.
    if (design->turret.length() && !ship->IsGroundUnit() && FMath::Abs(FMath::Sin(aim_elevation))<1.e-6f)
    {
        const double Side=mount_rel.Y*FMath::Cos(aim_elevation);
        if (Side > 0.) el = FMath::Min(el,0.);
        if (Side < 0.) el = FMath::Max(el,0.);
    }
    aim_cam.Yaw(az);
    aim_cam.Pitch(el);

    old_azimuth = (float)az;
    old_elevation = (float)el;

    aim_time = Game::GetGameTime();
}

void Weapon::ZeroAim()
{
    if (!ship || nbarrels <= 0)
        return;

    aim_cam.Clone(ship->GetCam());
    if (aim_azimuth != 0) aim_cam.Yaw(aim_azimuth);
    if (aim_elevation != 0) aim_cam.Pitch(aim_elevation);

    aim_cam.MoveTo(muzzle_pts[0]);
}
