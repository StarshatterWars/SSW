/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         Sensor.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR: John DiCamillo
    ORIGINAL STUDIO: Destroyer Studios LLC

    OVERVIEW
    ========
    Integrated (Passive and Active) Sensor Package class implementation
*/

#include "Sensor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include "CoreMinimal.h"          // UE_LOG, FMemory, FVector
#include "Math/Vector.h"          // FVector

#include "SimContact.h"
#include "SimElement.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "SimShot.h"
#include "IncomingOrdnance.h"
#include "Drone.h"
#include "WeaponDesign.h"
#include "Sim.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "GameStructs.h"

#include "Game.h"

// +----------------------------------------------------------------------+

const double SENSOR_THRESHOLD = 0.25;

// +----------------------------------------------------------------------+

Sensor::Sensor()
    : 
    SimSystem(SYSTEM_CATEGORY::SENSOR, 1, "Dual Sensor Pkg", 1, 10, 10, 10),
    mode(ESensorMode::STD),
    nsettings(0),
    range_index(0),
    target(0)
{
    name = "Sensor";
    abrv = "Sensor";

    SetMode(mode);
    power_flags = POWER_WATTS;

    FMemory::Memzero(range_settings, sizeof(range_settings));
}

// +----------------------------------------------------------------------+

Sensor::Sensor(const Sensor& s)
    : 
    SimSystem(s),
    mode(ESensorMode::STD),
    nsettings(s.nsettings),
    range_index(0),
    target(0)
{
    Mount(s);

    SetMode(mode);
    power_flags = POWER_WATTS;

    FMemory::Memcpy(range_settings, s.range_settings, sizeof(range_settings));

    if (nsettings)
        range_index = nsettings - 1;
}

// +--------------------------------------------------------------------+

Sensor::~Sensor()
{
    ClearAllContacts();
}

// +--------------------------------------------------------------------+

void Sensor::ClearAllContacts()
{
    bSwept = false;
    contacts.destroy();
}

// +--------------------------------------------------------------------+

double Sensor::GetBeamLimit() const
{
    if (mode == ESensorMode::ACM)
        return 15 * DEGREES;

    if (mode <= ESensorMode::GM)
        return 45 * DEGREES;

    return 175 * DEGREES;
}

double Sensor::GetBeamRange() const
{
    return (double)range_settings[range_index];
}

void Sensor::IncreaseRange()
{
    if (nsettings <= 1)
        return;

    const float Current = range_settings[range_index];
    int Best = -1;
    float BestVal = Current;

    // Next higher range value, regardless of array order
    for (int i = 0; i < nsettings; ++i)
    {
        const float V = range_settings[i];
        if (V > Current && (Best < 0 || V < BestVal))
        {
            Best = i;
            BestVal = V;
        }
    }

    if (Best >= 0)
        range_index = Best;
}

void Sensor::DecreaseRange()
{
    if (nsettings <= 1)
        return;

    const float Current = range_settings[range_index];
    int Best = -1;
    float BestVal = Current;

    // Next lower range value, regardless of array order
    for (int i = 0; i < nsettings; ++i)
    {
        const float V = range_settings[i];
        if (V < Current && (Best < 0 || V > BestVal))
        {
            Best = i;
            BestVal = V;
        }
    }

    if (Best >= 0)
        range_index = Best;
}

void Sensor::AddRange(double r)
{
    if (nsettings < 8)
        range_settings[nsettings++] = (float)r;

    range_index = nsettings - 1;
}

void Sensor::SetMode(ESensorMode m)
{
    if (mode != m) {
        bSwept = false;
        // dump the contact list when changing in/out of GM:
        if (mode == ESensorMode::GM || m == ESensorMode::GM)
            ClearAllContacts();

        // dump the current target on mode changes:
        if (m <= ESensorMode::GM) {
            if (ship)
                ship->DropTarget();

            Ignore(target);
            target = 0;
        }
    }

    mode = m;
}

// +----------------------------------------------------------------------+

bool Sensor::Update(SimObject* obj)
{
    if (obj == target) {
        target = 0;
    }

    return SimObserver::Update(obj);
}

const char* Sensor::GetObserverName() const
{
    return "Sensor";
}

// +--------------------------------------------------------------------+

// The shared list owns contacts. Index it only for this sensor pass so
// removals by the simulation cannot leave stale pointers on the next tick.
using FTrackLookup=TMap<const SimObject*,SimContact*,TInlineSetAllocator<128>>;
static const SimObject* TrackObject(SimContact& Contact)
{
    return Contact.GetShip() ? static_cast<const SimObject*>(Contact.GetShip()) : Contact.GetShot();
}

static bool MergeObservation(SimContact& Local,List<SimContact>& Shared,int Level,FTrackLookup* Index)
{
    // A disconnected observer keeps only its latest sample. Merge retains
    // the original measurement time, including when the link comes back.
    if (!Sensor::SharesPicture(Level) || Local.Age()<=0. || !Local.ConsumeObservation()) return false;
    const SimObject* Key=TrackObject(Local);
    if (!Key) return false;
    if (Index && Index->IsEmpty())
        for (ListIter<SimContact> Entry=Shared; ++Entry;)
            if (const auto* Object=TrackObject(*Entry.value())) Index->Add(Object,Entry.value());
    SimContact* Report=Index ? Index->FindRef(Key) : Shared.find(&Local);
    if (!Report) {
        Report = Local.GetShip() ? new SimContact(Local.GetShip(),0.f,0.f)
                                 : new SimContact(Local.GetShot(),0.f,0.f);
        Shared.append(Report);
        if (Index) Index->Add(Key,Report);
    }
    Report->Merge(&Local);
    return true;
}

bool Sensor::PublishReport(SimContact& Local,List<SimContact>& Shared,int Level)
{
    return MergeObservation(Local,Shared,Level,nullptr);
}

void Sensor::ExecFrame(double seconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_SensorScan);
    UE_LOG(LogTemp, VeryVerbose,
        TEXT("[Sensor::ExecFrame] Ship='%hs' Power=%d Energy=%.2f AIMode=%d Region='%hs'"),
        ship ? ship->GetName() : "NULL",
        IsPowerOn() ? 1 : 0,
        energy,
        ship ? ship->GetAIMode() : -1,
        ship && ship->GetRegion() ? ship->GetRegion()->GetName() : "NULL");

    if (Game::Paused())
        return;

    SimSystem::ExecFrame(seconds);

    if (!IsPowerOn() || energy <= 0) {
        ClearAllContacts();
        return;
    }

    if (ship && ship->GetAIMode() < 2) {
        // just pretend to work this frame:
        energy = 0.0f;
        return;
    }

    if (ship && ship->GetRegion()) {
        const Camera* cam = &ship->GetCam();
        double az1 = -45 * DEGREES;
        double az2 = 45 * DEGREES;

        if (mode > ESensorMode::GM) {
            az1 = -175 * DEGREES;
            az2 = 175 * DEGREES;
        }

        // Keep player and close combat updates responsive. Inbound threats
        // and drones use the independent pass below even between ship sweeps.
        if (SweepDue(Game::GetGameTime(), ship->GetIdentity(),
                     ship->IsPlayer() || mode==ESensorMode::ACM)) {
            const Ship* Home = ship->IsPlayer() ? ship->GetCarrier() : nullptr;
            ListIter<Ship> ship_iter(ship->GetRegion()->GetShips());
            while (++ship_iter) {
                Ship* c_ship = ship_iter.value();

                const bool bHomeAirbase = c_ship == Home && c_ship->IsGroundUnit() &&
                    !c_ship->IsDead() && c_ship->GetIFF() == ship->GetIFF();
                if (c_ship != ship && !bHomeAirbase) {
                    ProcessContact(c_ship, az1, az2);
                }
                else {
                    SimContact* c = FindContact(c_ship);

                    if (!c) {
                        c = new SimContact(c_ship, 0.0f, 0.0f);
                        contacts.append(c);
                    }

                    // update track:
                    if (c) {
                        c->error = 0.;
                        c->probe = false;
                        c->d_pas = 2.0f;
                        c->d_act = bHomeAirbase ? 0.0f : 2.0f;

                        c->UpdateTrack();
                    }
                }
            }
        }

        ListIter<SimShot> threat_iter(ship->GetThreatList());
        while (++threat_iter) {
            ProcessContact(threat_iter.value(), az1, az2);
        }

        // Threat lists contain assigned seekers only. A powered capital
        // ship can also see an unassigned round crossing its hull envelope.
        if (ship->IsStarship() && capacity>0 && energy*GetOperatingAvailability()>capacity*SENSOR_THRESHOLD)
        {
            const double RangeSq=FMath::Square(GetBeamRange());
            for (ListIter<SimShot> It=ship->GetRegion()->GetShots(); ++It;)
            {
                if (It->IsPrimary() || It->HasSeekerAssignment(ship) ||
                    FVector::DistSquared(It->GetLocation(),ship->GetLocation())>RangeSq) continue;
                if (SSWPointDefence::Inbound(*ship,*It.value()) ||
                    SSWPointDefence::InboundToWard(*ship,*It.value()))
                    ProcessContact(It.value(),az1,az2);
            }
        }

        ListIter<Drone> drone_iter(ship->GetRegion()->GetDrones());
        while (++drone_iter) {
            ProcessContact(drone_iter.value(), az1, az2);
        }

        const bool LinkOnline=ship->CanShareTracks();
        List<SimContact>& track_list = ship->GetRegion()->GetTrackList(ship->GetIFF());
        FTrackLookup SharedIndex;
        FTrackLookup* Lookup=LinkOnline && contacts.size()>=32 && track_list.size()>=32 ? &SharedIndex : nullptr;
        ListIter<SimContact> c_iter(contacts);

        while (++c_iter) {
            SimContact* contact = c_iter.value();
            Ship* c_ship = contact->GetShip();
            SimShot* c_shot = contact->GetShot();
            double c_life = -1;

            if (c_ship) {
                c_life = c_ship->GetLife();

                // look for quantum jumps and orbit transitions:
                if (c_ship->GetRegion() != ship->GetRegion())
                    c_life = 0;
            }
            else if (c_shot) {
                c_life = c_shot->GetLife();
            }
            else {
                c_life = 0;
            }

            if (contact->Age() <= 0 || c_life == 0) {
                delete c_iter.removeItem();
            }
            else if (LinkOnline && ship->GetIFF() >= 0 && ship->GetIFF() < 5)
                MergeObservation(*contact,track_list,ship->GetEMCON(),Lookup);
        }

        if (mode == ESensorMode::ACM) {
            if (!ship->GetTarget())
                ship->LockTarget(ESimObject::SHIP, true, true);
        }
    }

    energy = 0.0f;
}

// +--------------------------------------------------------------------+

void
Sensor::ProcessContact(Ship* c_ship, double az1, double az2)
{
    if (!ship || !c_ship)
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[Sensor::ProcessContact] NULL Observer=%p Contact=%p"),
            ship,
            c_ship);

        return;
    }

    UE_LOG(LogTemp, VeryVerbose,
        TEXT("[Sensor::ProcessContact ENTER] Observer='%hs' Contact='%hs' ObsIFF=%d ContactIFF=%d ObsRegion='%hs' ContactRegion='%hs'"),
        ship->GetName(),
        c_ship->GetName(),
        ship->GetIFF(),
        c_ship->GetIFF(),
        ship->GetRegion() ? ship->GetRegion()->GetName() : "NULL",
        c_ship->GetRegion() ? c_ship->GetRegion()->GetName() : "NULL");

    if (c_ship->IsNetObserver())
    {
        UE_LOG(LogTemp, VeryVerbose,
            TEXT("[Sensor::ProcessContact] REJECT NetObserver Contact='%hs'"),
            c_ship->GetName());

        return;
    }

    double sensor_range =
        GetBeamRange();

    //-------------------------------------------------------------
    // Translate
    //-------------------------------------------------------------
    const Camera* cam =
        &ship->GetCam();

    FVector targ_pt =
        c_ship->GetLocation() - ship->GetLocation();

    //-------------------------------------------------------------
    // Rotate
    //-------------------------------------------------------------
    const double tx =
        FVector::DotProduct(targ_pt, cam->vrt());

    const double ty =
        FVector::DotProduct(targ_pt, cam->vup());

    const double tz =
        FVector::DotProduct(targ_pt, cam->vpn());

    UE_LOG(LogTemp, VeryVerbose,
        TEXT("[Sensor::Basis] Observer='%hs' Loc=%s Contact='%hs' ContactLoc=%s Delta=%s VRT=%s VUP=%s VPN=%s TX=%.2f TY=%.2f TZ=%.2f"),
        ship->GetName(),
        *ship->GetLocation().ToString(),
        c_ship->GetName(),
        *c_ship->GetLocation().ToString(),
        *targ_pt.ToString(),
        *cam->vrt().ToString(),
        *cam->vup().ToString(),
        *cam->vpn().ToString(),
        tx,
        ty,
        tz);

    //-------------------------------------------------------------
    // Spherical coords
    //-------------------------------------------------------------
    const double rng =
        targ_pt.Size();

    double min_range =
        rng;

    Drone* probe =
        ship->GetProbe();

    bool probescan =
        false;

    if (ship->GetIFF() == c_ship->GetIFF())
    {
        min_range = 1;
    }
    else if (probe)
    {
        FVector probe_pt =
            c_ship->GetLocation() - probe->GetLocation();

        double prng =
            probe_pt.Size();

        if (prng < probe->GetDesign()->GetLethalRadius() &&
            prng < rng)
        {
            min_range = prng;
            probescan = true;
        }
    }

    bool vis =
        tz > 1 &&
        (c_ship->GetRadius() / rng > 0.001);

    bool threat =
        (c_ship->GetLife() != 0 &&
            c_ship->GetIFF() &&
            c_ship->GetIFF() != ship->GetIFF() &&
            c_ship->GetEMCON() > 2 &&
            c_ship->IsTracking(ship));

    UE_LOG(LogTemp, VeryVerbose,
        TEXT("[Sensor::ProcessContact CHECK] Observer='%hs' Contact='%hs' Range=%.2f SensorRange=%.2f MinRange=%.2f TZ=%.2f Vis=%d Threat=%d"),
        ship->GetName(),
        c_ship->GetName(),
        rng,
        sensor_range,
        min_range,
        tz,
        vis ? 1 : 0,
        threat ? 1 : 0);

    if (!threat)
    {
        if (mode == ESensorMode::GM &&
            !c_ship->IsGroundUnit())
        {
            UE_LOG(LogTemp, VeryVerbose,
                TEXT("[Sensor::ProcessContact] REJECT GM NonGround '%hs'"),
                c_ship->GetName());

            return;
        }

        if (mode != ESensorMode::GM &&
            c_ship->IsGroundUnit())
        {
            UE_LOG(LogTemp, VeryVerbose,
                TEXT("[Sensor::ProcessContact] REJECT NonGM Ground '%hs'"),
                c_ship->GetName());

            return;
        }

        if (min_range > sensor_range ||
            min_range > c_ship->Design()->detet)
        {
            UE_LOG(LogTemp, VeryVerbose,
                TEXT("[Sensor::ProcessContact] REJECT Range Observer='%hs' Contact='%hs' MinRange=%.2f SensorRange=%.2f Detect=%.2f"),
                ship->GetName(),
                c_ship->GetName(),
                min_range,
                sensor_range,
                c_ship->Design()->detet);

            if (c_ship == target)
            {
                ship->DropTarget();
                Ignore(target);
                target = 0;
            }

            return;
        }
    }

    //-------------------------------------------------------------
    // Clip
    //-------------------------------------------------------------
    if (threat || vis || mode >= ESensorMode::PST || tz > 1)
    {
        // Only calculate angles for contacts that survive range/type clipping.
        double az =
            asin(fabs(tx) / rng);
    
        double el =
            asin(fabs(ty) / rng);
    
        if (tx < 0)
        {
            az = -az;
        }
    
        if (ty < 0)
        {
            el = -el;
        }

        if (tz < 0)
        {
            if (az < 0)
            {
                az = -PI - az;
            }
            else
            {
                az = PI - az;
            }
        }

        double d_pas = 0;
        double d_act = 0;

        double effectivity =
            energy / capacity * GetOperatingAvailability();

        if (effectivity > SENSOR_THRESHOLD)
        {
            if (az >= az1 &&
                az <= az2 &&
                (mode >= ESensorMode::PST || fabs(el) < 45 * DEGREES))
            {
                double passive_range_limit =
                    500e3;

                if (c_ship->Design()->detet > passive_range_limit)
                {
                    passive_range_limit =
                        c_ship->Design()->detet;
                }

                d_pas =
                    c_ship->PCS() *
                    effectivity *
                    (1 - min_range / passive_range_limit);

                if (d_pas < 0)
                {
                    d_pas = 0;
                }

                if (probescan)
                {
                    double max_range =
                        probe->GetDesign()->GetLethalRadius();

                    d_act =
                        c_ship->ACS() *
                        (1 - min_range / max_range);
                }
                else if (mode != ESensorMode::PAS &&
                    mode != ESensorMode::PST)
                {
                    double max_range =
                        sensor_range;

                    d_act =
                        c_ship->ACS() *
                        effectivity *
                        (1 - min_range / max_range);
                }

                if (d_act < 0)
                {
                    d_act = 0;
                }
            }
        }

        UE_LOG(LogTemp, VeryVerbose,
            TEXT("[Sensor::ProcessContact SIGNAL] Observer='%hs' Contact='%hs' d_pas=%.4f d_act=%.4f Threshold=%.4f"),
            ship->GetName(),
            c_ship->GetName(),
            d_pas,
            d_act,
            SENSOR_THRESHOLD);

        const bool Friendly = ship->GetIFF() == c_ship->GetIFF();
        if (!Friendly && !probescan && d_act > 0.)
            d_act = SimContact::MaskReturn(d_act, min_range, c_ship->GetActiveDecoys().size());
        if (threat ||
            vis ||
            d_pas > SENSOR_THRESHOLD ||
            d_act > SENSOR_THRESHOLD)
        {
            SimContact* c =
                FindContact(c_ship);

            if (!c)
            {
                c = new SimContact(c_ship, 0.0f, 0.0f);

                contacts.append(c);

                UE_LOG(LogTemp, VeryVerbose,
                    TEXT("[Sensor::ProcessContact ADD] Observer='%hs' Contact='%hs' Contacts=%d"),
                    ship->GetName(),
                    c_ship->GetName(),
                    contacts.size());
            }

            if (c)
            {
                const bool Precise = Friendly || vis || d_act > SENSOR_THRESHOLD;
                if (!Precise)
                    c->loc = SimContact::BearingEstimate(ship->GetLocation(), c_ship->GetLocation());
                c->error = Precise ? 0. : 12500.;
                c->d_pas = (float)d_pas;
                c->d_act = (float)d_act;
                c->probe = probescan;

                c->UpdateTrack();

                UE_LOG(LogTemp, VeryVerbose,
                    TEXT("[Sensor::ProcessContact TRACK] Observer='%hs' Contact='%hs' d_pas=%.4f d_act=%.4f"),
                    ship->GetName(),
                    c_ship->GetName(),
                    d_pas,
                    d_act);
            }
        }
        else
        {
            UE_LOG(LogTemp, VeryVerbose,
                TEXT("[Sensor::ProcessContact] REJECT Threshold Observer='%hs' Contact='%hs'"),
                ship->GetName(),
                c_ship->GetName());
        }
    }
    else
    {
        UE_LOG(LogTemp, VeryVerbose,
            TEXT("[Sensor::ProcessContact] REJECT Clip Observer='%hs' Contact='%hs' TZ=%.2f"),
            ship->GetName(),
            c_ship->GetName(),
            tz);
    }
}

// +--------------------------------------------------------------------+

void Sensor::ProcessContact(SimShot* c_shot, double az1, double az2)
{
    double sensor_range = GetBeamRange();

    if (c_shot->IsPrimary() || c_shot->IsDecoy())
        return;

    // translate:
    const Camera* cam = &ship->GetCam();
    FVector targ_pt = c_shot->GetLocation() - ship->GetLocation();

    // rotate:
    const double tx = FVector::DotProduct(targ_pt, cam->vrt());
    const double ty = FVector::DotProduct(targ_pt, cam->vup());
    const double tz = FVector::DotProduct(targ_pt, cam->vpn());

    // convert to spherical coords:
    const double rng = targ_pt.Size();
    double az = asin(fabs(tx) / rng);
    double el = asin(fabs(ty) / rng);
    if (tx < 0)
        az = -az;
    if (ty < 0)
        el = -el;

    bool vis = tz > 1 && (c_shot->GetRadius() / rng > 0.001);
    // A short-range launch can arrive before the seeker activates. Only
    // acquire an inbound hostile within the powered local sensor envelope.
    const bool Launch = rng <= sensor_range && capacity>0 &&
        energy*GetOperatingAvailability()>capacity*SENSOR_THRESHOLD &&
        (SSWPointDefence::Inbound(*ship,*c_shot) ||
         (ship->IsStarship() && SSWPointDefence::InboundToWard(*ship,*c_shot)));
    const bool threat = Launch || c_shot->IsTracking(ship);

    // clip:
    if (threat || vis || ((mode >= ESensorMode::PST || tz > 1) && rng <= sensor_range)) {

        // correct az/el for back hemisphere:
        if (tz < 0) {
            if (az < 0)
                az = -PI - az;
            else
                az = PI - az;
        }

        double d_pas = 0;
        double d_act = 0;
        double effectivity = energy / capacity * GetOperatingAvailability();

        // did this contact get scanned this frame?
        if (effectivity > SENSOR_THRESHOLD) {
            if (az >= az1 && az <= az2 && (mode >= ESensorMode::PST || fabs(el) < 45 * DEGREES)) {
                if (rng < sensor_range / 2)
                    d_pas = 1.5;
                else
                    d_pas = 0.5;

                if (mode != ESensorMode::PAS && mode != ESensorMode::PST)
                    d_act = effectivity * (1 - rng / sensor_range);

                if (d_act < 0)
                    d_act = 0;
            }
        }

        // yes, update or add new contact:
        if (threat || vis || d_pas > SENSOR_THRESHOLD || d_act > SENSOR_THRESHOLD) {
            if (threat && ship->GetRegion() && (vis || d_pas>SENSOR_THRESHOLD || d_act>SENSOR_THRESHOLD))
                ship->GetRegion()->ObserveAttack(*ship,*c_shot);
            SimContact* c = FindContact(c_shot);

            if (!c) {
                c = new SimContact(c_shot, 0.0f, 0.0f);
                contacts.append(c);
            }

            // update track:
            if (c) {
                c->error = 0.;
                c->d_pas = (float)d_pas;
                c->d_act = (float)d_act;

                c->UpdateTrack();
            }
        }
    }
}

SimContact* Sensor::FindContact(Ship* s)
{
    ListIter<SimContact> iter(contacts);
    while (++iter) {
        SimContact* c = iter.value();
        if (c->GetShip() == s)
            return c;
    }

    return 0;
}

SimContact* Sensor::FindContact(SimShot* s)
{
    ListIter<SimContact> iter(contacts);
    while (++iter) {
        SimContact* c = iter.value();
        if (c->GetShot() == s)
            return c;
    }

    return 0;
}

// +--------------------------------------------------------------------+

bool Sensor::IsTracking(SimObject* tgt)
{
    if (tgt && mode != ESensorMode::GM && mode != ESensorMode::PAS && mode != ESensorMode::PST && IsPowerOn()) {
        if (tgt == target)
            return true;

        SimContact* c = 0;

        if (tgt->GetType() == ESimObject::SHIP) {
            c = FindContact((Ship*)tgt);
        }
        else {
            c = FindContact((SimShot*)tgt);
        }

        return (c != 0 && c->ActReturn() > SENSOR_THRESHOLD && !c->IsProbed());
    }

    return false;
}

// +--------------------------------------------------------------------+

const double sensor_lock_threshold = 0.5;

struct TargetOffset {
    static const char* TYPENAME() { return "TargetOffset"; }

    SimObject* target;
    double offset;

    TargetOffset() : target(0), offset(10) {}
    TargetOffset(SimObject* t, double o) : target(t), offset(o) {}
    int operator< (const TargetOffset& o) const { return offset < o.offset; }
    int operator<=(const TargetOffset& o) const { return offset <= o.offset; }
    int operator==(const TargetOffset& o) const { return offset == o.offset; }
};

SimObject* Sensor::LockTarget(ESimObject obj_type, bool closest, bool hostile, SimElement* target_element)
{
    if (!ship || ship->GetEMCON() < 3) {
        Ignore(target);
        target = 0;
        return target;
    }

    SimObject* test = 0;
    ListIter<SimContact> contact(ship->GetContactList());

    List<TargetOffset> targets;

    if (target_element) {
        // T2's assigned practice drones are known targets within this sector.
        for (int index = 1; index <= target_element->GetNumShips(); ++index) {
            Ship* drone = target_element->GetShip(index);
            if (!drone || drone == ship || drone->IsDead() || drone->IsDying() ||
                drone->InTransition() || drone->GetRegion() != ship->GetRegion())
                continue;

            targets.append(new TargetOffset(drone, FVector::Dist(ship->GetLocation(), drone->GetLocation())));
        }
    }

    while (!target_element && ++contact) {
        if (obj_type == ESimObject::SHIP)
            test = contact->GetShip();
        else
            test = contact->GetShot();

        if (!test)
            continue;

        const Ship* candidate = contact->GetShip();

        // do not target own missiles:
        if (contact->GetShot() && contact->GetShot()->Owner() == ship)
            continue;

        double tgt_range = contact->Range(ship);

        // Ordinary targeting retains the legacy detection-distance cutoff.
        if (candidate && candidate->Design()->detet < tgt_range)
            continue;

        double d_pas = contact->PasReturn();
        double d_act = contact->ActReturn();
        bool vis = contact->Visible(ship) || contact->Threat(ship);

        if (!vis && d_pas < sensor_lock_threshold && d_act < sensor_lock_threshold)
            continue;

        if (closest) {
            if (hostile && ((contact->GetIFF(ship)==0 && !ship->IsHostileTo(test)) || contact->GetIFF(ship)==ship->GetIFF()))
                continue;

            targets.append(new TargetOffset(test, tgt_range));
        }

        // clip:
        else if (contact->InFront(ship)) {
            double az, el, rng;
            contact->GetBearing(ship, az, el, rng);
            az = fabs(az / PI);
            el = fabs(el / PI);

            if (az <= 0.2 && el <= 0.2)
                targets.append(new TargetOffset(test, az + el));
        }
    }

    targets.sort();

    if (target_element && targets.size() == 0) {
        Ignore(target);
        target = nullptr;
        return nullptr;
    }

    if (target) {
        int index = 100000;
        int i = 0;

        if (targets.size() > 0) {
            ListIter<TargetOffset> iter(targets);
            while (++iter) {
                if (iter->target == target) {
                    index = i;
                    break;
                }
                i++;
            }

            if (index < targets.size() - 1)
                index++;
            else
                index = 0;

            SimObject* next_target = targets[index]->target;
            if (next_target != target) {
                Ignore(target);
                target = next_target;
                Observe(target);
            }
        }
    }
    else if (targets.size() > 0) {
        target = targets[0]->target;
        Observe(target);
    }
    else {
        target = 0;
    }

    targets.destroy();

    if (target && mode < ESensorMode::STD)
        mode = ESensorMode::STD;

    return target;
}

// +--------------------------------------------------------------------+

SimObject* Sensor::LockTarget(SimObject* candidate)
{
    Ignore(target);
    target = 0;

    if (ship->GetEMCON() < 3)
        return target;

    if (!candidate)
        return target;

    ESimObject candidate_type = candidate->GetType();
    SimObject* test = 0;
    ListIter<SimContact> contact(ship->GetContactList());

    while (++contact) {
        if (candidate_type == ESimObject::SHIP)
            test = contact->GetShip();
        else
            test = contact->GetShot();

        if (test == candidate) {
            double d_pas = contact->PasReturn();
            double d_act = contact->ActReturn();
            bool vis = contact->Visible(ship) || contact->Threat(ship);

            if (vis || d_pas > sensor_lock_threshold || d_act > sensor_lock_threshold) {
                target = test;
                Observe(target);
            }

            break;
        }
    }

    if (target && mode < ESensorMode::STD)
        mode = ESensorMode::STD;

    return target;
}

// +--------------------------------------------------------------------+

SimObject* Sensor::AcquirePassiveTargetForMissile()
{
    SimObject* pick = 0;
    double min_off = 2;

    ListIter<SimContact> contact(ship->GetContactList());

    while (++contact) {
        SimObject* test = contact->GetShip();
        double d = contact->PasReturn();

        if (d < 1)
            continue;

        // clip:
        if (contact->InFront(ship)) {
            double az, el, rng;

            contact->GetBearing(ship, az, el, rng);
            az = fabs(az / PI);
            el = fabs(el / PI);

            if (az + el < min_off) {
                min_off = az + el;
                pick = test;
            }
        }
    }

    return pick;
}

// +--------------------------------------------------------------------+

SimObject* Sensor::AcquireActiveTargetForMissile()
{
    SimObject* pick = 0;
    double min_off = 2;

    ListIter<SimContact> contact(ship->GetContactList());

    while (++contact) {
        SimObject* test = contact->GetShip();
        double d = contact->ActReturn();

        if (d < 1)
            continue;

        if (contact->InFront(ship)) {
            double az, el, rng;

            contact->GetBearing(ship, az, el, rng);
            az = fabs(az / PI);
            el = fabs(el / PI);

            if (az + el < min_off) {
                min_off = az + el;
                pick = test;
            }
        }
    }

    return pick;
}

// +--------------------------------------------------------------------+

void Sensor::DoEMCON(int index)
{
    if (index < 1 || index > 3) return;
    const bool Changed = emcon != index;
    SimSystem::DoEMCON(index);
    // Use the requested level, not the outgoing one. A steady level 3
    // still allows the pilot to choose passive, ground map or ACM.
    const bool Tracking = GetMode() == ESensorMode::CST || GetMode() == ESensorMode::PST;
    if (index < 3)
        SetMode(Tracking ? ESensorMode::PST : ESensorMode::PAS);
    else if (Changed && IsPowerOn())
        SetMode(Tracking ? ESensorMode::CST : ESensorMode::STD);
}

ESensorMode Sensor::GetNextSensorMode(ESensorMode Mode)
{
    switch (Mode)
    {
    case ESensorMode::PAS: return ESensorMode::STD;
    case ESensorMode::STD: return ESensorMode::ACM;
    case ESensorMode::ACM: return ESensorMode::GM;
    case ESensorMode::GM:  return ESensorMode::PST;
    case ESensorMode::PST: return ESensorMode::CST;
    default:               return ESensorMode::PAS;
    }
}

