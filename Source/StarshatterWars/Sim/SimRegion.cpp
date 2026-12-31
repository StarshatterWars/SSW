/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright © 2025–2026. All Rights Reserved.

    ORIGINAL WORK:
    Starshatter 4.5
    Copyright © 1997–2004 Destroyer Studios LLC
    Original Author: John DiCamillo

    SUBSYSTEM:    StarshatterWars
    FILE:         SimRegion.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Simulation Region implementation (FVector-only, no networking, no stubs)
*/

#include "SimRegion.h"
#include "NativeSimulationWorker.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "OrdnanceMagazine.h"
#include "BoltCollisionCandidates.h"
#include "Mission.h"
#include "AsteroidFieldLayout.h"
#include "Sim.h"
#include "MissionEvent.h"
#include "MiningCrystalCatalog.h"
#include "FractalVerseSubsystem.h"
#include "Misc/CommandLine.h"
#include "MiningCrystalEquipment.h"

// Core world types:
#include "StarSystem.h"
//#include "OrbitalRegion.h"
#include "TerrainRegion.h"
#include "Terrain.h"
#include "Grid.h"

// Sim objects:
#include "SimObject.h"
#include "SimElement.h"
#include "SimEvent.h"
#include "Ship.h"
#include "ShipAI.h"
#include "Sensor.h"
#include "SimShot.h"
#include "Drone.h"
#include "WeaponDesign.h"
#include "Explosion.h"
#include "Debris.h"
#include "Asteroid.h"
#include "ShipDesign.h"
#include "SimContact.h"
#include "FlightDeck.h"
#include "Hangar.h"
#include "Instruction.h"
#include "GameStructs.h"
#include "Random.h"

// Systems:
#include "Game.h"

// Unreal:
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SSWRuntimeSubsystem.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "ShipActor.h"
#include "OrionSortieBoard.h"
#include "UObject/UObjectIterator.h"

// The simulation owns Ship, while UE owns AShipActor. Break that link before
// releasing simulation storage. Snapshot first because Destroy mutates objects.
static void DetachRegionShipActors(const TSet<Ship*>& OwnedShips)
{
    TArray<TWeakObjectPtr<AShipActor>> Actors;
    for (TObjectIterator<AShipActor> It; It; ++It) {
        AShipActor* Actor = *It;
        if (IsValid(Actor) && !Actor->HasAnyFlags(RF_ClassDefaultObject) &&
            OwnedShips.Contains(Actor->GetRuntimeShip()))
            Actors.Add(Actor);
    }
    for (const TWeakObjectPtr<AShipActor>& WeakActor : Actors) {
        if (AShipActor* Actor = WeakActor.Get()) {
            Actor->BindRuntimeShip(nullptr);
            Actor->Destroy();
        }
    }
}

// +--------------------------------------------------------------------+
// Local helpers (single edit point if your API differs)
// +--------------------------------------------------------------------+

static FORCEINLINE int ClampIFF(int iff)
{
    if (iff < 0) return 0;
    if (iff > 4) return 4;
    return iff;
}

static FORCEINLINE bool IsDeadShip(const Ship* s)
{
    if (!s)
    {
        return true;
    }

    // TEMP UE PORT:
    // Do not use GetLife() here yet. Some runtime ships/static ships
    // may not have legacy life initialized correctly.
    if (s->IsDead())
    {
        return true;
    }

    if (s->IsDying())
    {
        return true;
    }

    return false;
}

static FORCEINLINE bool IsDeadShot(const SimShot* s)
{
    if (!s) return true;
    if (s->GetLife() <= 0) return true;
    return false;
}

static FORCEINLINE bool IsDeadExplosion(const Explosion* e)
{
    if (!e) return true;
    if (e->GetLife() <= 0) return true;
    return false;
}

// IMPORTANT: ObjID getter name can vary across your port.
// If your build fails here, change ONLY these helpers.
static FORCEINLINE uint32 GetObjID_Ship(const Ship* s)
{
    return s ? (uint32)s->GetObjID() : 0;
}

static FORCEINLINE uint32 GetObjID_Shot(const SimShot* s)
{
    return s ? (uint32)s->GetObjID() : 0;
}

// +--------------------------------------------------------------------+

int SimRegion::operator<(const SimRegion& r) const
{
    return name < r.name;
}

int SimRegion::operator<=(const SimRegion& r) const
{
    return (*this < r) || (*this == r);
}

// +--------------------------------------------------------------------+


static TAutoConsoleVariable<int32> CVarThreadedCollision(TEXT("ssw.Simulation.ThreadedCollision"),1,
    TEXT("Use immutable collision worker batches (0 disables the dedicated collision worker for A/B profiling)."),ECVF_Default);

// Opt in until a live-scene trace demonstrates useful overlap; immediate-wait
// microbenchmarks show queue/mask consumption overhead exceeds the serial kernel.
static TAutoConsoleVariable<int32> CVarThreadedShipPairs(TEXT("ssw.Simulation.ThreadedShipPairs"),0,
    TEXT("Profile the bounded ship-pair worker extension (0 keeps established ship collision path)."),ECVF_Default);

static TAutoConsoleVariable<int32> CVarSpatialBoltGrid(TEXT("ssw.Simulation.SpatialBoltGrid"), 1,
    TEXT("Use a sparse hull grid for bolt collision candidates in busy space battles."), ECVF_Default);

static bool ShouldUseSpatialBoltGrid(SimRegion& Region)
{
    return CVarSpatialBoltGrid.GetValueOnGameThread() != 0 && Region.IsOrbital() &&
        Region.GetNumShips() >= 32 && Region.GetShots().size() >= 4;
}

// This adapter stays on the game thread. Its worker receives only the copied
// geometry below, while explosions/debris continue updating before the barrier.
struct FRegionCollisionBatch
{
    Sim* Simulation=nullptr;
    FNativeSimulationWorker* Worker=nullptr;
    uint64 Epoch=0,Sequence=0;
    bool bSubmitted=false,bFinished=false,bShipPairsValid=false;
    TArray<SSWBoltCollision::FHull> Hulls;
    TArray<uint32> HullIds;
    TArray<FNativeBoltQuery> Queries;
    TMap<uint32,int32> QueryIndex;
    TUniquePtr<FNativeCollisionResult> Result;
    FRegionCollisionBatch(Sim* InSim,SimRegion& Region):Simulation(InSim)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_CollisionSnapshot);
        const int32 Count=Region.GetNumShips();if(!Simulation || Count<256 || CVarThreadedCollision.GetValueOnGameThread()==0)return;
        const bool ShipPairs=CVarThreadedShipPairs.GetValueOnGameThread()!=0 && Region.IsActive() && FNativeSimulationWorker::WorthShipPairs(Count);
        const int32 Budget=FMath::Min(512,4194304/Count);
        if (!ShouldUseSpatialBoltGrid(Region))
            for(auto* Shot:Region.GetProjectiles())
                if(Shot && !IsDeadShot(Shot) && Shot->GetDesign() && !Shot->IsMissile() && !Shot->IsBeam())
                {Queries.Add({Shot->GetObjID(),Shot->GetOrigin(),Shot->GetLocation()});if(Queries.Num()>=Budget)break;}
        if(!ShipPairs && !FNativeSimulationWorker::WorthDispatching(Count,Queries.Num()))return;
        Hulls.SetNum(Count);HullIds.SetNumZeroed(Count);
        for(int32 I=0;I<Count;++I)if(const auto* Hull=Region.GetShips()[I]){Hulls[I]={Hull->GetLocation(),Hull->GetRadius()};HullIds[I]=Hull->GetObjID();}
        Epoch=Simulation->GetSimulationEpoch();Sequence=Simulation->NextSimulationRequest();
        FNativeCollisionInput Input;Input.Epoch=Epoch;Input.Sequence=Sequence;Input.Hulls=Hulls;Input.Queries=Queries;Input.bShipPairs=ShipPairs;
        Worker=&Simulation->GetSimulationWorker();bSubmitted=Worker->Submit(MoveTemp(Input));
        if(bSubmitted)for(int32 I=0;I<Queries.Num();++I)QueryIndex.Add(Queries[I].ObjectId,I);
    }
    ~FRegionCollisionBatch(){Finish();}
    void Finish()
    {
        if(bFinished || !bSubmitted)return;bFinished=true;
        if(Simulation->GetSimulationEpoch()!=Epoch)return; // unload already joined and retired the old worker
        Result=Worker->Finish();
    }
    void PrepareShipPairs(SimRegion& Region)
    {
        Finish();bShipPairsValid=false;
        if(!Result || Result->ShipPairs.IsEmpty() || Region.GetNumShips()!=Hulls.Num() || !FNativeSimulationWorker::Matches(*Result,Simulation->GetSimulationEpoch(),Sequence))return;
        TArray<SSWBoltCollision::FHull> Live;Live.Reserve(Hulls.Num());
        for(int32 I=0;I<Hulls.Num();++I)
        {
            const auto* Hull=Region.GetShips()[I];if(!Hull || Hull->GetObjID()!=HullIds[I])return;
            Live.Add({Hull->GetLocation(),Hull->GetRadius()});
        }
        bShipPairsValid=FNativeSimulationWorker::MatchesGeometry(*Result,Hulls,Live);
    }
    bool RejectShipPair(int32 A,int32 B)const
    {return bShipPairsValid && !FNativeSimulationWorker::PreparedPair(*Result,Hulls.Num(),A,B);}
    void InvalidateShipPairs(){bShipPairsValid=false;}
    bool Find(const SimShot& Shot,SimRegion& Region,TArray<uint8>& Mask)
    {
        const auto* Index=QueryIndex.Find(Shot.GetObjID());if(!Index)return false;
        Finish();
        if(!Result || !FNativeSimulationWorker::Matches(*Result,Simulation->GetSimulationEpoch(),Sequence) || !Result->Candidates.IsValidIndex(*Index) || Region.GetNumShips()!=Hulls.Num())return false;
        const auto& Query=Queries[*Index];
        if(Query.Start!=Shot.GetOrigin() || Query.End!=Shot.GetLocation())return false;
        Mask=Result->Candidates[*Index];
        if(Mask.Num()!=Hulls.Num())return false;
        // Earlier hits/explosions may change a live hull. Conservatively restore
        // narrow-phase eligibility rather than discard a hit using stale geometry.
        for(int32 I=0;I<Mask.Num();++I)if(!Mask[I])if(const auto* Hull=Region.GetShips()[I])
            if(Hull->GetObjID()!=HullIds[I] || Hull->GetLocation()!=Hulls[I].Position || Hull->GetRadius()!=Hulls[I].Radius)Mask[I]=1;
        return true;
    }
};

SimRegion::SimRegion(Sim* s, const char* n, int t)
    : sim(s), name(n), type(t)
{
    if (sim)
        star_system = sim->GetStarSystem();

    orbital_region = nullptr;
    location = FVector::ZeroVector;
    grid = nullptr;
    terrain = nullptr;
    active = false;
    player_ship = nullptr;
    current_view = 0;
    sim_time = 0;
    ai_index = 0;
}

SimRegion::SimRegion(Sim* SimPtr, OrbitalRegion* OrbitalRegionPtr)
    : 
    sim(SimPtr),
    type(REAL_SPACE),
    orbital_region(OrbitalRegionPtr)
{
    star_system = nullptr;
    location = FVector::ZeroVector;
    grid = nullptr;
    terrain = nullptr;
    active = false;
    player_ship = nullptr;
    current_view = 0;
    sim_time = 0;
    ai_index = 0;

    if (orbital_region) {
        star_system = orbital_region->System();
        name = orbital_region->GetName();
        location = orbital_region->Location();

        grid = new class Grid(
            (int32)orbital_region->Radius(),
            (int32)orbital_region->GetGridSpace()
        );

        if (orbital_region->GetType() == Orbital::TERRAIN) {
            TerrainRegion* TerrainRegionPtr = (TerrainRegion*)orbital_region;
            terrain = new Terrain(TerrainRegionPtr);
            type = AIR_SPACE;
        }
        else if (sim && orbital_region->GetAsteroids() > 0) {
            // Match the legacy belt dimensions while keeping placement stable across reloads.
            VisitAsteroidField(UTF8_TO_TCHAR(name.data()), orbital_region->GetAsteroids(),
                [this](const FVector& Position, int32 Index, double Mass)
                {
                    sim->CreateAsteroid(Position, Index, Mass, this);
                });
        }
    }
    else {
        name = "Unknown";
        location = FVector::ZeroVector;
    }
}

SimRegion::~SimRegion()
{
    // Also support destruction of a standalone region. Sim::UnloadMission
    // calls this phase across every region first, leaving this set empty.
    TSet<Ship*> OwnedShips;
    ReleaseMissionObjects(OwnedShips);
    for (Ship* OwnedShip : OwnedShips) OwnedShip->Destroy();
    for (Ship* OwnedShip : OwnedShips) delete OwnedShip;
    delete terrain;
    terrain = nullptr;
    delete grid;
    grid = nullptr;
    links.clear();
}

void SimRegion::ReleaseMissionObjects(TSet<Ship*>& OwnedShips)
{
    player_ship = nullptr;
    recovered_player = nullptr;
    TSet<Ship*> RegionShips;
    for (int i = 0; i < ships.size(); ++i) if (ships[i]) RegionShips.Add(ships[i]);
    for (int i = 0; i < dead_ships.size(); ++i) if (dead_ships[i]) RegionShips.Add(dead_ships[i]);
    for (int i = 0; i < retired_ships.size(); ++i) if (retired_ships[i]) RegionShips.Add(retired_ships[i]);
    DetachRegionShipActors(RegionShips);
    for (Ship* RegionShip : RegionShips) OwnedShips.Add(RegionShip);
    ships.clear();
    dead_ships.clear();
    retired_ships.clear();
    carriers.clear();
    selection.clear();

    // Sensor creates these contacts with new; this database owns them.
    for (int i = 0; i < 5; ++i) track_database[i].destroy();
    shots.destroy();
    drones.destroy(); // Separate owning list in SSW, unlike legacy.
    explosions.destroy();
    debris.destroy();
    asteroids.destroy();
    TrainingAsteroidField.Reset();
}

// +--------------------------------------------------------------------+

FVector SimRegion::GetLocation() const
{
    return orbital_region && star_system && star_system->UsesOnDemandOrbitPositions()
        ? orbital_region->Location() : location;
}

void SimRegion::Activate()
{
    if (active)
        return;

    active = true;

    if (star_system && orbital_region) {
        const bool bWasBackground = star_system->UsesOnDemandOrbitPositions();
        star_system->SetActiveRegion(orbital_region);
        if (bWasBackground)
        {
            star_system->SetOnDemandOrbitPositions(false);
            star_system->ExecFrame();
        }
        location = orbital_region->Location();
    }
}

void SimRegion::Deactivate()
{
    if (!active)
        return;

    active = false;

    for (int i = 0; i < 5; ++i)
        track_database[i].destroy();
}

// +--------------------------------------------------------------------+

void
SimRegion::ExecFrame(double seconds)
{
    if (seconds <= 0)
    {
        return;
    }

    // Legacy inactive regions accumulate elapsed game time between queue turns.
    if (sim && !active) {
        seconds = FMath::Min((Game::GetGameTime()-sim_time)/1000.0,3*Game::GetMaxFrameLength());
    }
    sim_time = Game::GetGameTime();
    if (orbital_region) location = orbital_region->Location();

    // A camera cut to another aircraft must not change the mission weather.
    if (active && terrain && sim)
    {
        auto* Pilot = sim->GetPlayerShip();
        if (Pilot && Pilot->GetRegion() == this)
            if (auto* Site = terrain->GetRegion())
                Site->UpdateWeatherObserver(Pilot->GetLocation(), *terrain);
    }

    // Stars45 updated asteroids in the active region's sky pass.
    if (active) {
        ListIter<Asteroid> Rock = asteroids;
        while (++Rock)
            if (Rock.value()) Rock->ExecFrame(seconds);
    }

    UpdateTracking(seconds);
    UpdateShips(seconds);
    UpdateShots(seconds);
    FRegionCollisionBatch CollisionWork(sim,*this);
    TGuardValue<FRegionCollisionBatch*> CollisionScope(CollisionFrame,&CollisionWork);
    UpdateExplosions(seconds);

    // Legacy advances and expires debris alongside explosions.
    for (int i = 0; i < debris.size(); ) {
        Debris* Piece = debris[i];
        if (Piece && Piece->GetLife() > 0) Piece->ExecFrame(seconds);
        if (!Piece || Piece->GetLife() <= 0) {
            debris.removeIndex(i);
            delete Piece;
        }
        else ++i;
    }

    if (!Game::Paused()) {
        DamageShips();
        DockShips();
        if (active) { CollideShips(); CrashShips(); }
        DestroyShips();
    }
}

// +--------------------------------------------------------------------+

void SimRegion::ShowGrid(int show)
{
    if (grid)
        grid->ShowGrid(show ? true : false);
}

void SimRegion::NextView()
{
    current_view++;
    if (current_view > 3)
        current_view = 0;
}

// +--------------------------------------------------------------------+

bool SimRegion::CanTimeSkip() const
{
    if (!player_ship || shots.size() > 0 || drones.size() > 0) return false;

    const FVector PlayerLocation = player_ship->GetLocation();
    const int PlayerIFF = player_ship->GetIFF();

    for (int i = 0; i < ships.size(); ++i) {
        Ship* s = ships[i];
        if (!s) continue;

        if (s->IsInCombat())
            return false;

        if (s->IsDying() || s->IsDead())
            return false;

        // Legacy safety also stops the skip before an undetected hostile is reached.
        if (s != player_ship && s->GetIFF() > 0 && s->GetIFF() != PlayerIFF)
        {
            const double Limit = s->IsStarship() ? 60e3 : 30e3;
            if (FVector::DistSquared(PlayerLocation, s->GetLocation()) <= FMath::Square(Limit))
                return false;
        }
    }

    return true;
}

void
SimRegion::ResolveTimeSkip(double seconds)
{
    if (seconds <= 0)
        return;

    for (int32 i = 0; i < ships.size(); i++) {
        Ship* ship = ships[i];

        if (!ship)
            continue;

        Ship* ward = ship->GetWard();

        ship->ExecSystems(seconds);
        ship->ExecMaintFrame(seconds);

        ship->ClearTrack();

        ListIter<SimContact> contact = ship->GetContactList();
        while (++contact) {
            contact->ClearTrack();
        }

        if (ship->IsStatic())
            continue;

        InboundSlot* inbound = ship->GetInbound();

        if (inbound) {
            if (inbound->Cleared()) {
                FlightDeck* deck = inbound->GetDeck();

                if (deck) {
                    ship->SetCarrier((Ship*)deck->GetCarrier(), deck);
                    ship->SetFlightPhase(EOPSMode::DOCKED);
                    ship->Stow();
                    deck->Clear(inbound->Index());
                }
            }

            continue;
        }

        if (ship->GetHangar()) {
            ship->GetHangar()->ExecFrame(seconds);

            List<FlightDeck>& flight_decks = ship->GetFlightDecks();

            for (int32 n = 0; n < flight_decks.size(); n++) {
                if (flight_decks[n])
                    flight_decks[n]->ExecFrame(seconds);
            }
        }

        Instruction* navpt = ship->GetNextNavPoint();

        FVector dest = ship->GetLocation();
        double  speed = 500.0;
        double  space = 2.0e3 * (ship->GetElementIndex() - 1);

        if (ship->IsStarship())
            space *= 5.0;

        if (navpt && navpt->GetAction() == EInstruction::Launch) {
            ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
            navpt = ship->GetNextNavPoint();
        }

        if (navpt) {
            dest = OtherHand(navpt->GetLocation());
            speed = navpt->GetSpeed();
        }
        else if (ward) {
            FVector delta = ship->GetLocation() - ward->GetLocation();
            delta.Y = 0.0f;

            if (delta.Size() > 25e3) {
                delta.Normalize();
                dest = ward->GetLocation() + delta * 25e3;
            }
        }

        FVector delta = dest - ship->GetLocation();
        FVector unit = delta;

        double dist = unit.Size();

        if (dist > SMALL_NUMBER)
            unit /= dist;
        else
            unit = FVector::ZeroVector;

        dist -= space;

        if (dist > 1e3) {
            if (speed < 50.0)
                speed = 500.0;

            double etr = dist / speed;

            if (etr > seconds)
                etr = seconds;

            FVector trans = unit * (speed * etr);

            if (ship->GetFuelLevel() > 1) {
                ship->MoveTo(ship->GetLocation() + trans);
                ship->SetVelocity(unit * speed);
            }

            ship->LookAt(dest);

            if (ship->IsStarship()) {
                ship->SetFLCSMode(EFLCSMode::HELM);
                ship->SetHelmHeading(ship->GetCompassHeading());
                ship->SetHelmPitch(ship->GetCompassPitch());
            }
        }
        else if (navpt && navpt->GetStatus() <= INSTRUCTION_STATUS::ACTIVE) {
            ship->SetNavptStatus(navpt, INSTRUCTION_STATUS::COMPLETE);
        }

        if (ward) {
            FVector ward_heading = ward->GetHeading();
            ward_heading.Y = 0.0f;

            if (!ward_heading.IsNearlyZero())
                ward_heading.Normalize();

            if (ship->GetFuelLevel() > 1) {
                ship->SetVelocity(ward->GetVelocity());
            }

            ship->LookAt(ship->GetLocation() + ward_heading * 1e6);

            if (ship->IsStarship()) {
                ship->SetFLCSMode(EFLCSMode::HELM);
                ship->SetHelmHeading(ship->GetCompassHeading());
                ship->SetHelmPitch(ship->GetCompassPitch());
            }
        }

        if (dist > 1.0 || ward) {
            for (int32 j = 0; j < ships.size(); j++) {
                Ship* test = ships[j];

                if (!test)
                    continue;

                if (ship != test && test->GetMass() >= ship->GetMass()) {
                    FVector sep = ship->GetLocation() - test->GetLocation();

                    if (sep.Size() < ship->GetRadius() * 2 + test->GetRadius() * 2) {
                        ship->MoveTo(test->GetLocation() + OtherHand(RandomPoint()));
                    }
                }
            }
        }
    }

    DockShips();
}

// +--------------------------------------------------------------------+

Ship* SimRegion::FindShip(const char* n)
{
    if (!n || !*n)
        return nullptr;

    const size_t NameLength = strlen(n);
    Ship* ElementMatch = nullptr;
    for (int i = 0; i < ships.size(); i++) {
        Ship* s = ships[i];
        if (!s) continue;

        const char* ShipName = s->GetName();
        if (!_stricmp(ShipName, n))
            return s;

        // Element orders can name "Alpha" while the individual ships are "Alpha 1", etc.
        if (!ElementMatch && !s->IsDead() && !_strnicmp(ShipName, n, NameLength) &&
            ShipName[NameLength] == ' ')
            ElementMatch = s;
    }

    return ElementMatch;
}

Ship* SimRegion::FindShipByObjID(uint32 objid)
{
    if (!objid)
        return nullptr;

    for (int i = 0; i < ships.size(); i++) {
        Ship* s = ships[i];
        if (!s) continue;

        if (GetObjID_Ship(s) == objid)
            return s;
    }

    return nullptr;
}

SimShot* SimRegion::FindShotByObjID(uint32 objid)
{
    if (!objid)
        return nullptr;

    for (int i = 0; i < drones.size(); i++) {
        Drone* d = drones[i];
        if (!d) continue;

        if (GetObjID_Shot((SimShot*)d) == objid)
            return (SimShot*)d;
    }

    for (int i = 0; i < shots.size(); i++) {
        SimShot* s = shots[i];
        if (!s) continue;

        if (GetObjID_Shot(s) == objid)
            return s;
    }

    return nullptr;
}

// +--------------------------------------------------------------------+

// Region travel must move ownership as well as the ship's region pointer.
void SimRegion::TransferObject(Ship* ShipToMove)
{
    if (!ShipToMove) return;
    SimRegion* Previous = ShipToMove->GetRegion();
    const bool bChangingRegion = Previous && Previous != this;
    const bool bMovingPlayer = bChangingRegion && Previous->player_ship == ShipToMove;
    if (bChangingRegion)
    {
        Previous->ships.remove(ShipToMove);
        Previous->carriers.remove(ShipToMove);
        Previous->selection.remove(ShipToMove);
        if (bMovingPlayer) Previous->player_ship = nullptr;
    }
    InsertObject(ShipToMove);
    if (bMovingPlayer) SetPlayerShip(ShipToMove);
    if (sim && bChangingRegion) sim->OnShipTransferred.Broadcast(*ShipToMove, *Previous, *this);
}

void SimRegion::InsertObject(Ship* s)
{
    if (!s)
        return;

    if (sim) sim->AssignNetworkObjectId(*s);
    if (!ships.contains(s))
        ships.append(s);

    if (s->NumFlightDecks() > 0) {
        if (!carriers.contains(s))
            carriers.append(s);
    }

    TranslateObject((SimObject*)s);
    if (sim)
        if (AShipActor* Visual = s->GetNativePresentation())
            Visual->RefreshRuntimePresentationRegion(sim->GetActiveRegion(), sim->GetPlayerShip());
}

void SimRegion::InsertObject(SimShot* shot)
{
    if (!shot)
        return;

    bool bAdded = false;
    if (shot->IsDrone()) {
        auto* d = static_cast<Drone*>(shot);
        if (!drones.contains(d)) {
            if (sim) sim->AssignNetworkObjectId(*shot);
            drones.append(d);
            bAdded = true;
        }
    }
    else if (!shots.contains(shot)) {
        if (sim) sim->AssignNetworkObjectId(*shot);
        shots.append(shot);
        bAdded = true;
    }

    TranslateObject((SimObject*)shot);
    if (sim && bAdded) sim->OnProjectileAdded.Broadcast(*shot, *this);
}

void SimRegion::InsertObject(Explosion* e)
{
    if (!e)
        return;

    if (!explosions.contains(e))
        explosions.append(e);

    TranslateObject((SimObject*)e);
}

void SimRegion::InsertObject(Debris* d)
{
    if (!d)
        return;

    if (!debris.contains(d))
        debris.append(d);

    TranslateObject((SimObject*)d);
}

void SimRegion::InsertObject(Asteroid* a)
{
    if (!a)
        return;

    if (!asteroids.contains(a))
        asteroids.append(a);

    TranslateObject((SimObject*)a);
}

// +--------------------------------------------------------------------+

void SimRegion::SetPlayerShip(Ship* s)
{
    if (player_ship && player_ship!=s && player_ship->HasManualCombatAllocation())
        player_ship->ResetCombatAllocation();
    player_ship = s;
}

// +--------------------------------------------------------------------+
// Selection
// +--------------------------------------------------------------------+

void SimRegion::SetSelection(Ship* s)
{
    selection.clear();
    if (s)
        selection.append(s);
}

bool SimRegion::IsSelected(Ship* s)
{
    return s && selection.contains(s);
}

ListIter<Ship> SimRegion::GetSelection()
{
    return selection;
}

void SimRegion::ClearSelection()
{
    selection.clear();
}

void SimRegion::AddSelection(Ship* s)
{
    if (s && !selection.contains(s))
        selection.append(s);
}

// +--------------------------------------------------------------------+
// Tracking
// +--------------------------------------------------------------------+

// Release permission is separate from IFF and does not create a track or
// reveal a shooter. Only the firing craft becomes eligible for return fire.
void SimRegion::NoteOffensiveRelease(const Ship& Shooter, const SimObject* Victim)
{
    if ((sim && !sim->HasSimulationAuthority()) || !Victim || Victim->GetType()!=ESimObject::SHIP ||
        Shooter.GetRegion()!=this || Victim->GetRegion()!=this || Shooter.GetIFF()==1 || static_cast<const Ship*>(Victim)->GetIFF()!=1) return;
    if (FiredOnAlliance.Contains(Shooter.GetIdentity())) return;
    FiredOnAlliance.Add(Shooter.GetIdentity());
    UE_LOG(LogTemp,Display,TEXT("[PatrolROE] first hostile release by %hs against %hs at %u ms"),
        Shooter.GetName(),Victim->GetName(),uint32(Game::GetGameTime()));
}

bool SimRegion::AllowsPatrolFire(Ship& Shooter, const SimObject* Candidate) const
{
    if (Shooter.GetIFF()!=1 || Shooter.GetClassification()!=CLASSIFICATION::FIGHTER) return true;
    const auto* Order=Shooter.GetNextNavPoint();
    const auto* Flight=Shooter.GetElement();
    const bool Patrol=Order && (Order->GetAction()==EInstruction::Patrol || Order->GetAction()==EInstruction::Escort);
    // PATROL is also the zero-initialized element type. Do not restrict
    // unrelated free flights, strikes or intercept missions with no CAP order.
    const bool CarrierPatrol = Flight && Flight->GetCarrier() && Flight->GetMissionType()==int(EMissionType::PATROL);
    if (!Patrol && !CarrierPatrol && !(Flight && Flight->GetMissionType()==int(EMissionType::AIR_PATROL))) return true;
    if (!Candidate || Candidate->GetRegion()!=this) return false;
    if (Candidate->GetType()==ESimObject::SHOT) return true;
    return Candidate->GetType()==ESimObject::SHIP && static_cast<const Ship*>(Candidate)->GetIFF()!=1 && (FiredOnAlliance.Contains(Candidate->GetIdentity()) ||
        IsKnownAggressor(1,Candidate->GetIdentity()));
}

bool SimRegion::IsKnownAggressor(int Side, int ShipId) const
{
    return Side>=0 && Side<5 && Aggressors[Side].Contains(ShipId);
}

bool SimRegion::ObserveAttack(Ship& Observer, SimShot& Weapon)
{
    const Ship* Source=Weapon.Owner();
    const int Side=Observer.GetIFF();
    if ((sim && !sim->HasSimulationAuthority()) || Side<0 || Side>=5 ||
        Observer.GetRegion()!=this || Weapon.GetRegion()!=this || !Source || Source->GetRegion()!=this ||
        Source->GetIFF()==Side || Weapon.GetLife()<=0 || Weapon.IsDecoy() || !Weapon.GetDesign() ||
        Weapon.GetDesign()->damage<=0 || Weapon.GetDesign()->probe || Weapon.GetDesign()->decoy_type || !Weapon.HasSeekerAssignment(&Observer) ||
        IsKnownAggressor(Side,Source->GetIdentity())) return false;

    // Missile ownership alone cannot identify an unseen launcher.
    SimContact* Track=Observer.FindContact(const_cast<Ship*>(Source));
    if (!Track || !Track->HasFix() || Track->GetIFF(&Observer)<0 || !Observer.CanShareTracks()) return false;
    Aggressors[Side].Add(Source->GetIdentity());
    RecordCombat(ECombatKind::Aggression,Source->GetIdentity(),Observer.GetIdentity(),Weapon.GetIdentity(),Side);
    return true;
}

void SimRegion::RecordCombat(ECombatKind Kind, int Source, int Target, int Projectile, int Observer)
{
    if (sim && !sim->HasSimulationAuthority()) return;
    const int Index = int(CombatSequence % CombatCapacity);
    const FCombatRecord Entry{++CombatSequence, uint32(Game::GetGameTime()), Kind, Source, Target, Projectile, Observer};
    if (CombatHistory.Num()<CombatCapacity) CombatHistory.Add(Entry);
    else CombatHistory[Index]=Entry;
    UE_LOG(LogTemp, VeryVerbose, TEXT("[Combat] Seq=%llu Kind=%d Source=%d Target=%d Shot=%d Observer=%d"),
        Entry.Sequence, int(Kind), Source, Target, Projectile, Observer);
}

const SimRegion::FCombatRecord* SimRegion::CombatRecord(uint64 Sequence) const
{
    if (!Sequence || Sequence>CombatSequence || CombatSequence-Sequence>=CombatCapacity) return nullptr;
    return &CombatHistory[(Sequence-1)%CombatCapacity];
}

List<SimContact>& SimRegion::GetTrackList(int iff)
{
    return track_database[ClampIFF(iff)];
}

// +--------------------------------------------------------------------+
// Internal mechanics
// +--------------------------------------------------------------------+

void SimRegion::TranslateObject(SimObject* obj)
{
    if (!obj)
        return;

    obj->SetRegion(this);

    // Migration-safe: do not mutate coordinates here.
    // Treat SimObject::Location() as region-local and use region->GetLocation() when needed.
}

// +--------------------------------------------------------------------+

bool SimRegion::ContainsProjectile(const SimObject* Object) const
{
    if (!Object) return false;
    for (int Index = 0; Index < shots.size(); ++Index)
        if (shots[Index] == Object) return true;
    for (int Index = 0; Index < drones.size(); ++Index)
        if (drones[Index] == Object) return true;
    return false;
}

TArray<SimShot*> SimRegion::GetProjectiles()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_CollectProjectiles);
    TArray<SimShot*> Result;
    Result.Reserve(shots.size() + drones.size());
    // InsertObject routes each projectile into exactly one list and rejects duplicates.
    for (int Index = 0; Index < shots.size(); ++Index)
        if (SimShot* Shot = shots[Index]) Result.Add(Shot);
    for (int Index = 0; Index < drones.size(); ++Index)
        if (Drone* Shot = drones[Index]) Result.Add(Shot);
    return Result;
}

void SimRegion::DamageShips()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ProjectileCollision);
    if (shots.size() == 0 && drones.size() == 0) return;
    // Restore legacy shot/ship damage dispatch after projectile movement.
    // HitBy owns shields, subsystem damage, arming and friendly-fire rules.
    TMap<Ship*, double> OreLoadedThisFrame;
    TArray<SSWBoltCollision::FHull> HullSnapshot;
    TArray<uint8> BoltCandidates;
    SSWBoltCollision::FSpatialGrid HullGrid;
    TArray<int32> SpatialCandidates;
    const bool bUseGrid = ShouldUseSpatialBoltGrid(*this);
    bool bGridCurrent = false;
    const auto SnapshotHulls = [&]()
    {
        HullSnapshot.SetNum(ships.size());
        for (int32 Index = 0; Index < ships.size(); ++Index)
            if (const Ship* Hull = ships[Index])
                HullSnapshot[Index] = {Hull->GetLocation(), Hull->GetRadius()};
            else
                HullSnapshot[Index] = {};
    };
    const auto Projectiles=GetProjectiles();
    // Resolve point defence before ship hits regardless of launch order.
    for (SimShot* Projectile : Projectiles)
        if (Projectile && !IsDeadShot(Projectile)) Projectile->TryIntercept();
    for (SimShot* Shot : Projectiles) {
        if (!Shot || IsDeadShot(Shot) || !Shot->GetDesign()) continue;
        // Dedicated defensive pulses resolve only against their designated projectile.
        if (Shot->IsBeam() && Shot->GetDesign()->target_type == uint32(CLASSIFICATION::DRONE)) continue;
        if (Shot->GetDesign()->IsMiningLaser())
        {
            Shot->SetMiningContact(false);
            if (!Shot->IsArmed() || !Shot->IsBeam()) continue;
            const FVector Start = Shot->GetOrigin();
            const FVector Segment = Shot->GetLocation() - Start;
            const double Length = Segment.Size();
            if (Length <= UE_SMALL_NUMBER) continue;
            const FVector Direction = Segment / Length;
            double Nearest = Length;
            Asteroid* Deposit = nullptr;
            for (int Index = 0; Index < asteroids.size(); ++Index)
            {
                Asteroid* Rock = asteroids[Index];
                if (!Rock) continue;
                const FVector Offset = Rock->GetLocation() - Start;
                const double Along = FVector::DotProduct(Offset, Direction);
                const double RadiusSquared = FMath::Square(Rock->GetRadius());
                const double LateralSquared = FMath::Max(0.0, Offset.SizeSquared() - Along * Along);
                if (Along < 0.0 || LateralSquared >= RadiusSquared) continue;
                const double Entry = FMath::Max(0.0, Along - FMath::Sqrt(RadiusSquared - LateralSquared));
                if (Entry < Nearest)
                {
                    Nearest = Entry;
                    Deposit = Rock;
                }
            }
            if (Deposit)
            {
                Shot->SetBeamPoints(Start, Start + Direction * Nearest);
                const auto& ContactResource=Deposit->GetResource();
                Shot->SetMiningContact(ContactResource.AmountTonnes>0,
                    FName(*StaticEnum<ESSWMineral>()->GetNameStringByValue(static_cast<int64>(ContactResource.Mineral))));
                if (Ship* Miner = const_cast<Ship*>(Shot->Owner()); Miner && ships.contains(Miner) && !Miner->IsDead() && Miner->Design())
                {
                    const auto& Resource = Deposit->GetResource();
                    Sim* Simulation=Sim::GetSim();
                    const FName Hull=Miner->GetCargoInventoryKey();
                    const auto* FittedCrystal = FMiningCrystalCatalog::Get().Find(Shot->GetMiningCrystal());
                    if(Simulation && Simulation->HasSimulationAuthority() &&
                        (!FittedCrystal || !FittedCrystal->Supports(Resource.Mineral)))
                    {
                        const FName Fitted=FMiningCrystalService::FitConfigured(Simulation->GetEconomy(),Hull,
                            FName(UTF8_TO_TCHAR(Miner->DesignName())),Resource.Mineral);
                        Shot->SetMiningCrystal(Fitted);
                    }
                    // No fitted crystal is exactly the existing Wep.def extraction rate.
                    // An explicit compatible focusing crystal is evaluated by the authority.
                    const double Multiplier=Simulation?FMiningCrystalService::Multiplier(Simulation->ReadEconomy(),Hull,Shot->GetMiningCrystal(),Resource.Mineral):1;
                    const double Rate = Shot->GetDesign()->MiningTonnesPerSecond * Multiplier;
                    const double Seconds = Shot->MiningStepSeconds();
                    double& Loaded = OreLoadedThisFrame.FindOrAdd(Miner);
                    const double Intake = FMath::Max(0.0, Miner->Design()->CargoCapacity.LoadTonnesPerSecond * Seconds - Loaded);
                    if (IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(),TEXT("SSWFreeverseWorker")) &&
                        !GetTrainingAsteroidField().IsSet())
                    {
                        // No speculative inventory credit while the service saves the debit.
                        if (auto* World=GEngine?GEngine->GetCurrentPlayWorld():nullptr)
                            if (auto* Instance=World->GetGameInstance())
                                if (auto* Worker=Instance->GetSubsystem<UFractalVerseSubsystem>())
                                {
                                    const double Amount=FMath::Min3(Resource.AmountTonnes,Rate*Seconds,Intake);
                                    Worker->MineContact(*Miner,*Deposit,Amount,Shot->GetMiningCrystal());
                                    Loaded+=Amount;
                                }
                        continue;
                    }
                    const double Accepted = Miner->LoadMinedOre(Resource.GetMineralName().ToString(),
                        FMath::Min3(Resource.AmountTonnes, Rate * Seconds, Intake));
                    Deposit->ExtractOre(Accepted);
                    if(Simulation && Simulation->HasSimulationAuthority())
                        FMiningCrystalService::RecordExtraction(Simulation->GetEconomy(),Hull,Shot->GetMiningCrystal(),Accepted);
                    Loaded += Accepted;
                }
            }
            continue;
        }
        // Snapshot after the previous shot commits: damage/death ordering is unchanged.
        const bool bBolt = !Shot->IsMissile() && !Shot->IsBeam();
        if (bBolt && bUseGrid && (!bGridCurrent || HullSnapshot.Num() != ships.size()))
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(SSW_BuildBoltGrid);
            SnapshotHulls();
            HullGrid.Build(HullSnapshot);
            bGridCurrent = true;
        }
        const bool bSpatialQuery = bBolt && bUseGrid && HullGrid.Query(Shot->GetOrigin(), Shot->GetLocation(), SpatialCandidates);
        const bool FilterBolts = bBolt && !bSpatialQuery && ships.size() >= 256;
        const bool WorkerCandidates=FilterBolts && CollisionFrame && CollisionFrame->Find(*Shot,*this,BoltCandidates);
        if(FilterBolts && !WorkerCandidates)
        {
            SnapshotHulls();
            SSWBoltCollision::FindCandidates(HullSnapshot,Shot->GetOrigin(),Shot->GetLocation(),BoltCandidates);
        }
        for (int32 CandidateIndex = 0; CandidateIndex < (bSpatialQuery ? SpatialCandidates.Num() : ships.size()); ++CandidateIndex) {
            const int32 ShipIndex = bSpatialQuery ? SpatialCandidates[CandidateIndex] : CandidateIndex;
            if(FilterBolts && !BoltCandidates[ShipIndex]) continue;
            Ship* Victim=ships[ShipIndex];
            if (!Victim || Victim==Shot->Owner() || Victim->IsDead() || Victim->IsDying()) continue;
            FVector Impact=FVector::ZeroVector;
            if (!Victim->HitBy(Shot,Impact)) continue;
            // A hit can change native presentation or ship state. Rebuild before the next bolt.
            bGridCurrent = false;
            if (Shot->Damage() < 0 && Shot->Owner()) {
                if (auto* Stats = ShipStats::Find(Shot->Owner()->GetName()))
                    Stats->AddEvent(ESimEvent::SCAN_TARGET, Victim->GetName());
            }
            if (!Shot->HitTarget()) Shot->ReportScreenImpact(Victim);
            if (!Shot->HitTarget() && Shot->Damage()>0)
                RecordCombat(ECombatKind::Impact,Shot->Owner()?Shot->Owner()->GetIdentity():0,
                    Victim->GetIdentity(),Shot->GetIdentity());
            if (!Shot->HitTarget() && Shot->Owner()) {
                ShipStats* Stats=ShipStats::Find(Shot->Owner()->GetName());
                if (Stats) {if(Shot->IsPrimary())Stats->AddGunHit();else if(Shot->Damage()>0)Stats->AddMissileHit();}
            }
            Shot->SetHitTarget(true);
            if (Shot->Damage() > 0 && Victim->GetIntegrity() < 1 && !Victim->InTransition()) {
                const Ship* Owner = Shot->Owner();
                RecordCombat(ECombatKind::Kill,Owner?Owner->GetIdentity():0,Victim->GetIdentity(),Shot->GetIdentity());
                const char* KillerName = Owner ? Owner->GetName() : "[KIA]";
                if (auto* VictimStats = ShipStats::Find(Victim->GetName()))
                    VictimStats->AddEvent(ESimEvent::DESTROYED, KillerName);

                if (Owner) {
                    if (auto* Director = Owner->GetDirector())
                        if (Director->GetType() > ESteerAIType::SEEKER && Director->GetType() < ESteerAIType::GROUND)
                            static_cast<ShipAI*>(Director)->Splash(Victim);

                    auto* KillerStats = ShipStats::Find(KillerName);
                    if (KillerStats)
                        KillerStats->AddEvent(Shot->IsMissile() ? ESimEvent::MISSILE_KILL : ESimEvent::GUNS_KILL,
                            Victim->GetName());

                    if (Owner->GetIFF() != Victim->GetIFF() && (Victim->GetIFF() > 0 || Owner->GetIFF() > 1)) {
                        if (KillerStats) KillerStats->AddPoints(Victim->Value());
                        if (SimElement* Flight = Owner->GetElement()) {
                            const auto AwardCommandPoints = [Victim](SimElement* Element) {
                                if (Ship* Leader = Element ? Element->GetShip(1) : nullptr)
                                    if (auto* Stats = ShipStats::Find(Leader->GetName()))
                                        Stats->AddCommandPoints(Victim->Value() / 2);
                            };
                            if (Owner->GetElementIndex() > 1) AwardCommandPoints(Flight);
                            AwardCommandPoints(Flight->GetCommander());
                        }
                    }
                }
                Victim->DeathSpiral();
            }
            if (!Shot->IsBeam()) {Shot->SetLife(0);break;}
        }
        // Legacy allows weapons whose mask contains DRONE to intercept drones.
        // Keep the owning lists separate and defer deletion to UpdateShots.
        if (!IsDeadShot(Shot) && (Shot->GetDesign()->target_type & static_cast<uint32>(CLASSIFICATION::DRONE))) {
        for (int I=0; I<drones.size(); ++I) {
            Drone* Victim = drones[I];
            if (!Victim || Victim==Shot || IsDeadShot(Victim) || Victim->Owner()==Shot->Owner()) continue;
            FVector Impact=FVector::ZeroVector;
            if (!Victim->HitBy(Shot,Impact)) continue;
            if (Victim->GetIntegrity()<1) {
                if (sim) sim->CreateExplosion(Victim->GetLocation(),Victim->GetVelocity(),EExplosionType::SHOT_BLAST,1,1,this);
                Victim->SetLife(0);
            }
            if (!Shot->IsBeam()) {
                if (Shot->Owner()) if (auto* Stats=ShipStats::Find(Shot->Owner()->GetName())) {
                    if (Shot->IsPrimary()) Stats->AddGunHit(); else Stats->AddMissileHit();
                }
                Shot->SetLife(0);
                break;
            }
        }
        }
        if (IsDeadShot(Shot)) continue;
        // Legacy ignores debris smaller than 50 simulation units.
        for (int I=0; I<debris.size(); ++I) {
            Debris* Piece=debris[I];
            if (!Piece || Piece->GetRadius()<50) continue;
            FVector Impact;
            if (!Piece->HitBy(Shot,Impact)) continue;
            if (Piece->GetIntegrity()<1) {
                if(sim) sim->CreateExplosion(Piece->GetLocation(),Piece->GetVelocity(),EExplosionType::LARGE_EXPLOSION,1,1,this);
                debris.removeIndex(I--);
                delete Piece;
            }
            if (!Shot->IsBeam()) {Shot->SetLife(0);break;}
        }
        if (IsDeadShot(Shot)) continue;
        for (int I=0; I<asteroids.size(); ++I) {
            Asteroid* Rock=asteroids[I];FVector Impact;
            if (!Rock || !Rock->HitBy(Shot, Impact)) continue;
            if (Rock->GetIntegrity() < 1.0f)
            {
                if (sim) sim->CreateExplosion(Rock->GetLocation(), Rock->GetVelocity(),
                    EExplosionType::LARGE_EXPLOSION, 1.0f, 1.0f, this);
                asteroids.removeIndex(I--);
                delete Rock;
            }
            if (!Shot->IsBeam()) {Shot->SetLife(0);break;}
        }
    }
}

void SimRegion::UpdateShips(double seconds)
{
    if (ships.size() == 0)
        return;

    carriers.clear();
    if (ai_index > ships.size()) ai_index=0;
    int ShipIndex=0;

    auto QueueDestroyedShip = [this](Ship* Destroyed) {
        if (dead_ships.contains(Destroyed)) return;
        dead_ships.append(Destroyed);
        if (auto* Presentation = Destroyed->GetNativePresentation())
            if (auto* Instance = Presentation->GetGameInstance())
                RecordOrionFighterLoss(*Destroyed, *Instance);
        if (sim) {
            sim->OnShipRetired.Broadcast(*Destroyed, *this);
            sim->ProcessEventTrigger(MissionEvent::TRIGGER_DESTROYED, 0, Destroyed->GetName());
        }
    };

    for (int i = 0; i < ships.size(); /* manual */) {
        Ship* s = ships[i];

        if (!s || s->IsDead()) {
            if (s) QueueDestroyedShip(s);

            ships.removeIndex(i);
            continue;
        }

        if (s->GetRegion() != this)
            s->SetRegion(this);

        s->SetAIMode(ShipIndex == ai_index || s == player_ship ? 2 : 1);
        s->ExecFrame(seconds);
        ++ShipIndex;

        if (s->NumFlightDecks() > 0)
            carriers.append(s);

        if (s->IsDead()) {
            QueueDestroyedShip(s);

            ships.removeIndex(i);
            continue;
        }

        ++i;
    }

    if (player_ship && player_ship->GetRegion() != this)
        player_ship = nullptr;

    if (player_ship && player_ship->IsDead())
        player_ship = nullptr;
    ++ai_index;
}

void SimRegion::UpdateShots(double seconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_AdvanceProjectiles);
    for (int i = 0; i < shots.size(); /* manual */) {
        SimShot* s = shots[i];

        if (!s || IsDeadShot(s)) {
            shots.removeIndex(i);
            delete s;
            continue;
        }

        if (s->GetRegion() != this)
            s->SetRegion(this);

        s->ExecFrame(seconds);

        if (IsDeadShot(s)) {
            // Shots already killed by collisions are removed above. This
            // airburst is presentation only and belongs to natural expiry.
            const WeaponDesign* Design = s->GetDesign();
            if (sim && Design && !s->IsBeam() && Design->graphic_type == Graphic::BOLT)
                sim->CreateExplosion(s->GetLocation(), FVector::ZeroVector,
                    EExplosionType::SHOT_BLAST, 0.35f, 0.35f, this);
            shots.removeIndex(i);
            delete s;
            continue;
        }

        ++i;
    }

    for (int i = 0; i < drones.size(); /* manual */) {
        Drone* d = drones[i];

        if (!d || IsDeadShot((SimShot*)d)) {
            drones.removeIndex(i);
            delete d;
            continue;
        }

        if (d->GetRegion() != this)
            d->SetRegion(this);

        d->ExecFrame(seconds);

        if (IsDeadShot((SimShot*)d)) {
            drones.removeIndex(i);
            delete d;
            continue;
        }

        ++i;
    }
}

void SimRegion::UpdateExplosions(double seconds)
{
    for (int i = 0; i < explosions.size(); /* manual */) {
        Explosion* e = explosions[i];

        if (!e || IsDeadExplosion(e)) {
            explosions.removeIndex(i);
            delete e;
            continue;
        }

        if (e->GetRegion() != this)
            e->SetRegion(this);

        e->ExecFrame(seconds);

        if (IsDeadExplosion(e)) {
            explosions.removeIndex(i);
            delete e;
            continue;
        }

        ++i;
    }
}

void
SimRegion::UpdateTracking(double seconds)
{
    UE_LOG(LogTemp, VeryVerbose,
        TEXT("[SimRegion::UpdateTracking] ENTER Region='%hs' Ships=%d Active=%d"),
        GetName(),
        ships.size(),
        active ? 1 : 0);

    (void)seconds;

    // Channel confidence decays from measurement time. Expire old tracks
    // before sensors contribute new readings.
    for (int IFF = 0; IFF < 5; ++IFF) {
        ListIter<SimContact> Tracks = track_database[IFF];
        while (++Tracks) {
            SimContact* Contact = Tracks.value();
            Ship* ContactShip = Contact->GetShip();
            SimShot* ContactShot = Contact->GetShot();
            const bool bLost = ContactShip
                ? (ContactShip->GetRegion() != this || IsDeadShip(ContactShip))
                : (!ContactShot || ContactShot->GetLife() <= 0);
            if (Contact->Age() <= 0 || bLost) {
                RecordCombat(ECombatKind::LostTrack,0,Contact->ObservedId,0,IFF);
                delete Tracks.removeItem();
            }

        }
    }

    // Sensor::ExecFrame publishes observations. A discarded FindContact
    // for every observer/target pair cannot change the shared picture.
}

// +--------------------------------------------------------------------+

void SimRegion::DestroyShips()
{
    if (dead_ships.size() == 0)
        return;

    for (int i = 0; i < dead_ships.size(); ++i) {
        Ship* s = dead_ships[i];
        if (!s) continue;
        DestroyShip(s);
    }

    dead_ships.clear();
}

void
SimRegion::DestroyShip(Ship* ship)
{
    if (!ship)
    {
        return;
    }

    if (ships.contains(ship))
    {
        ships.remove(ship);
    }

    if (carriers.contains(ship))
    {
        carriers.remove(ship);
    }

    if (selection.contains(ship))
    {
        selection.remove(ship);
    }

    if (player_ship == ship)
    {
        player_ship = nullptr;
    }

    // Retain ownership rather than orphaning the allocation. Final deletion
    // occurs at region teardown after actors are unbound.
    if (!retired_ships.contains(ship)) {
        retired_ships.append(ship);
        TSet<Ship*> DetachedShip;
        DetachedShip.Add(ship);
        DetachRegionShipActors(DetachedShip);
        if (sim) sim->OnShipRetired.Broadcast(*ship, *this);
    }
}

void SimRegion::CommitMission()
{
    FiredOnAlliance.Reset();
    for (auto& Side : Aggressors) Side.Reset();
    CombatHistory.Reset();
    CombatSequence=0;
    // Region is being finalized at mission end.
    // Purpose: detach volatile runtime state that should not persist past mission end.

    // 1) Clear selection + player references (avoid dangling pointers later):
    ClearSelection();

    if (player_ship)
    {
        // Ensure the ship doesn’t keep region-local transient state:
        Sensor* S = player_ship->GetSensor();
        if (S)
            S->ClearAllContacts();
    }

    player_ship = nullptr;

    // 2) Flush per-ship transient states that should not persist:
    //    (Do NOT delete ships here; Sim/Scene GC handles dead objects separately.)
    ListIter<Ship> s_iter = ships;
    while (++s_iter)
    {
        Ship* S = s_iter.value();
        if (!S) continue;

        // Stop “tracking” / region-local cached lists:
        S->ClearTrack();

        // Clear sensor contacts so they don’t persist into post-mission menus:
        Sensor* SensorPtr = S->GetSensor();
        if (SensorPtr)
            SensorPtr->ClearAllContacts();

        // If you have any per-mission flags that need clearing, do it here.
        // Examples (only if they exist in your Ship class):
        // S->SetAutoNav(false);
        // S->SetInCombat(false);
    }

    // 3) Clean up transient shots/drones lists (if region owns these containers):
    //    If your region uses Scene GC via SetLife(0) etc., mark them.
    ListIter<SimShot> sh_iter = shots;
    while (++sh_iter)
    {
        SimShot* Shot = sh_iter.value();
        if (Shot)
            Shot->SetLife(0);
    }

    ListIter<Drone> d_iter = drones;
    while (++d_iter)
    {
        Drone* D = d_iter.value();
        if (D)
            D->SetLife(0);
    }

    // 4) Terrain/grid end-of-mission housekeeping:
    if (terrain)
    {
        // If your Terrain class has an end-mission/cleanup call, invoke it.
        // Otherwise, at minimum ensure it is not “active”.
        if (terrain && sim && sim->GetScene())
        {
            terrain->Deactivate(*sim->GetScene());
        }
    }

    if (grid)
    {
        // If grid has any dynamic render buffers, reset them.
        // This is harmless even if ShowGrid was used.
        grid->ShowGrid(false);
    }

    // 5) Region is no longer considered active after commit:
    active = false;
}

void
SimRegion::DockShips()
{
    if (ships.size() == 0)
        return;

    ListIter<Ship> ship_iter = ships;

    while (++ship_iter) {
        Ship* ship = ship_iter.value();

        if (!ship)
            continue;

        const bool bDocked =
            (ship->GetFlightPhase() == EOPSMode::DOCKED);

        if (!bDocked && ship==recovered_player) recovered_player=nullptr;
        if (bDocked) {
            if (ship == recovered_player) continue; // recovery events are recorded once
            if (sim) sim->ProcessEventTrigger(
                (int)MISSIONEVENT_TRIGGER::TRIGGER_DOCK,
                0,
                ship->GetName());

            // who did this ship dock with?
            Ship* carrier = ship->GetCarrier();

            if (carrier) {
                ShipStats* ShipStatsPtr =
                    ShipStats::Find(ship->GetName());

                if (ShipStatsPtr) {
                    if (ship->IsAirborne()) {
                        ShipStatsPtr->AddEvent(
                            ESimEvent::LAND,
                            carrier->GetName());
                    }
                    else {
                        ShipStatsPtr->AddEvent(
                            ESimEvent::DOCK,
                            carrier->GetName());
                    }
                }

                ShipStats* CarrierStats =
                    ShipStats::Find(carrier->GetName());

                if (CarrierStats) {
                    CarrierStats->AddEvent(
                        ESimEvent::RECOVER_SHIP,
                        ship->GetName());
                }
            }

            // Player recovery is staged; NPCs retain legacy immediate removal.
            const bool bPlayerDocked =
                (player_ship == ship);

            if (bPlayerDocked)
            {
                recovered_player = ship;
                // Preserve the final objective evaluation previously performed
                // by Destroy(), but keep the parked fighter and its systems alive.
                if (SimElement* Element = ship->GetElement())
                    for (int Index=0;Index<Element->NumObjectives();++Index)
                        if (Instruction* Objective = Element->GetObjective(Index))
                            if (Objective->GetStatus() <= INSTRUCTION_STATUS::ACTIVE) Objective->Evaluate(ship);
                if (sim) sim->NotifyPlayerDocked();
                if (!sim || !sim->GetMission() || !sim->GetMission()->IsFreeFlight())
                    if (UWorld* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr)
                        if (UGameInstance* GI = World->GetGameInstance())
                            if (auto* Runtime = GI->GetSubsystem<USSWRuntimeSubsystem>()) Runtime->SetGameMode(EGameMode::PLAN);
                UE_LOG(LogTemp,Display,TEXT("[MissionRecovery] Parked fighter '%hs' retained until debrief is visible"),ship->GetName());
                continue;
            }

            char ship_name[33];
            strcpy_s(ship_name, ship->GetName());

            selection.remove(ship);
            dead_ships.insert(ship_iter.removeItem());

            UE_LOG(LogTemp, Log,
                TEXT("[SimRegion::DockShips] Destroying Docked Ship='%s'"),
                ANSI_TO_TCHAR(ship->GetName()));

            if(carrier)OrdnanceMagazine::ReturnAI(*carrier,*ship);
            ship->Destroy();

            if (carrier) {
                UE_LOG(LogTemp, Log,
                    TEXT("[SimRegion::DockShips] Ship='%s' DockedWith='%s'"),
                    ANSI_TO_TCHAR(ship_name),
                    ANSI_TO_TCHAR(carrier->GetName()));
            }
            else {
                UE_LOG(LogTemp, Warning,
                    TEXT("[SimRegion::DockShips] Ship='%s' Docked with NULL carrier"),
                    ANSI_TO_TCHAR(ship_name));
            }
        }
    }
}

SimObject*
SimRegion::FindObject(const char* obj_name)
{
    if (!obj_name || !*obj_name)
    {
        return nullptr;
    }

    //-------------------------------------------------------------
    // Ships, stations, farcasters, carriers loaded as Ship
    //-------------------------------------------------------------

    ListIter<Ship> ship_iter =
        ships;

    while (++ship_iter)
    {
        Ship* s =
            ship_iter.value();

        if (s &&
            s->GetName() &&
            !_stricmp(s->GetName(), obj_name))
        {
            return s;
        }
    }

    //-------------------------------------------------------------
    // Carriers may also be tracked separately
    //-------------------------------------------------------------

    ListIter<Ship> carrier_iter =
        carriers;

    while (++carrier_iter)
    {
        Ship* s =
            carrier_iter.value();

        if (s &&
            s->GetName() &&
            !_stricmp(s->GetName(), obj_name))
        {
            return s;
        }
    }

    return nullptr;
}
// Legacy local collision/crash pass, adapted from Stars45 Sim.cpp (9972413).
void
SimRegion::CollideShips()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ShipCollisions);
	if (ships.size() < 2 && debris.size() < 1)
	return;

	List<Ship> kill_list;
    const auto IsCapturedBy = [](const Ship* Craft, const Ship* Carrier)
    {
        const EOPSMode Phase = Craft->GetFlightPhase();
        const FlightDeck* Deck = Craft->GetDock();
        return (Phase == EOPSMode::DOCKING || Phase == EOPSMode::DOCKED) &&
            Craft->GetCarrier() == Carrier && Deck && Deck->IsRecoveryDeck() &&
            Deck->GetCarrier() == Carrier;
    };
    if(CollisionFrame)CollisionFrame->PrepareShipPairs(*this);
    int32 PhysicalIndex=0;

	ListIter<Ship> ship_iter = ships;
	while (++ship_iter) {
		Ship* ship = ship_iter.value();
        const int32 AIndex=PhysicalIndex++;

		if (ship->InTransition()                  ||
				ship->GetFlightPhase() < EOPSMode::ACTIVE ||
				ship->GetMissionClockMS() < 10000          ||
				ship->IsNetObserver())
		continue;

		int t_index = 0;
		ListIter<Ship> targ_iter = ships;
		while (++targ_iter) {
			Ship* targ = targ_iter.value();

			// Compare physical list indices even when an earlier ship was skipped.
			// Otherwise the same hull pair can be tested and resolved twice.
			if (t_index++ <= AIndex) continue;

			if (targ == ship) continue;

			if (targ->InTransition()                  ||
					targ->GetFlightPhase() < EOPSMode::ACTIVE ||
					targ->GetMissionClockMS() < 10000          ||
					targ->IsNetObserver())
			continue;

			// ignore AI fighter collisions:
			if (ship->IsDropship()     &&
					ship != player_ship    &&
					targ->IsDropship()     &&
					targ != player_ship)
			continue;

			// don't collide with own runway!
			if (ship->IsAirborne() && ship->GetCarrier() == targ)
			continue;
			if (targ->IsAirborne() && targ->GetCarrier() == ship)
			continue;

            if (ship->IsClearingLaunchCarrier(targ) || targ->IsClearingLaunchCarrier(ship))
                continue;

            // Once captured, the recovery deck owns the fighter's position.
            if (IsCapturedBy(ship, targ) || IsCapturedBy(targ, ship))
                continue;

			// Snapshot was validated once; any collision response disables further rejections.
            if(CollisionFrame && CollisionFrame->RejectShipPair(AIndex,t_index-1))continue;
			// impact:
			if (ship->CollidesWith(*targ)) {
                if(CollisionFrame)CollisionFrame->InvalidateShipPairs();
				FVector3f tv1(targ->GetVelocity());
				FVector3f sv1(ship->GetVelocity());

				Physical::SemiElasticCollision(*ship, *targ);

				FVector3f tv2(targ->GetVelocity());
				FVector3f sv2(ship->GetVelocity());

				double dvs = (sv2-sv1).Size();
				double dvt = (tv2-tv1).Size();
                if ((ship == player_ship || targ == player_ship) && (dvs > 20 || dvt > 20))
                    UE_LOG(LogTemp,Display,TEXT("[NativeCollision] '%hs' vs '%hs' dV=%.2f/%.2f positions=%s / %s"),
                        ship->GetName(),targ->GetName(),dvs,dvt,*ship->GetLocation().ToString(),*targ->GetLocation().ToString());


				if (dvs > 20) dvs *= dvs;
				if (dvt > 20) dvt *= dvt;

				{ // Local simulation owns collision damage.

					ship->InflictDamage(dvs);


					targ->InflictDamage(dvt);


				}

				// then delete the ship:
				if (targ->GetIntegrity() < 1.0f) {


					if (!kill_list.contains(targ)) {
						ShipStats* r = ShipStats::Find(targ->GetName());
						if (r) r->AddEvent(ESimEvent::COLLIDE, ship->GetName());

						if (targ->GetIFF() > 0 && ship->GetIFF() != targ->GetIFF()) {
							r = ShipStats::Find(ship->GetName());
							if (r) r->AddPoints(targ->Value());
						}

						kill_list.insert(targ);
					}
				}

				if (ship->GetIntegrity() < 1.0f) {


					if (!kill_list.contains(ship)) {
						ShipStats* r = ShipStats::Find(ship->GetName());
						if (r) r->AddEvent(ESimEvent::COLLIDE, targ->GetName());

						if (ship->GetIFF() > 0 && ship->GetIFF() != targ->GetIFF()) {
							r = ShipStats::Find(targ->GetName());
							if (r) r->AddPoints(ship->Value());
						}

						kill_list.insert(ship);
					}
				}
			}
		}

		ListIter<Debris> debris_iter = debris;
		while (++debris_iter) {
			Debris* d = debris_iter.value();

			if (d->GetRadius() < 50)
			continue;

			if (ship->CollidesWith(*d)) {
				FVector3f tv1(d->GetVelocity());
				FVector3f sv1(ship->GetVelocity());

				if(CollisionFrame)CollisionFrame->InvalidateShipPairs();
                Physical::SemiElasticCollision(*ship, *d);

				FVector3f tv2(d->GetVelocity());
				FVector3f sv2(ship->GetVelocity());

				{ // Local simulation owns collision damage.
					ship->InflictDamage((sv2-sv1).Size());
				}

				d->InflictDamage((tv2-tv1).Size());

				// then delete the debris:
				if (d->GetIntegrity() < 1.0f) {
					if (sim) sim->CreateExplosion(d->GetLocation(), d->GetVelocity(), EExplosionType::LARGE_EXPLOSION, 1.0f, 1.0f, this);
					debris_iter.removeItem();
					delete d;
				}

				if (ship->GetIntegrity() < 1.0f) {
					if (!kill_list.contains(ship)) {
						ShipStats* r = ShipStats::Find(ship->GetName());
						if (r) r->AddEvent(ESimEvent::COLLIDE, "Debris");

						kill_list.insert(ship);
					}
				}
			}
		}

		ListIter<Asteroid> a_iter = asteroids;
		while (++a_iter) {
			Asteroid* a = a_iter.value();

			if (ship->CollidesWith(*a)) {
				FVector3f sv1(ship->GetVelocity());
				if(CollisionFrame)CollisionFrame->InvalidateShipPairs();
                Physical::SemiElasticCollision(*ship, *a);
				FVector3f sv2(ship->GetVelocity());

				{ // Local simulation owns collision damage.
					ship->InflictDamage((sv2-sv1).Size() * 10);
				}

				if (ship->GetIntegrity() < 1.0f) {
					if (!kill_list.contains(ship)) {
						ShipStats* r = ShipStats::Find(ship->GetName());
						if (r) r->AddEvent(ESimEvent::COLLIDE, "Asteroid");

						kill_list.insert(ship);
					}
				}
			}
		}

	}

	ListIter<Ship> killed(kill_list);
	while (++killed) {
		Ship* kill = killed.value();
		kill->DeathSpiral();
	}
}

void
SimRegion::CrashShips()
{
	if (type != AIR_SPACE || !terrain)
	return;

	ListIter<Ship> ship_iter = ships;
	while (++ship_iter) {
		Ship* ship = ship_iter.value();

		if (!ship->IsGroundUnit() &&
				!ship->InTransition() &&
				ship->GetClassification() != CLASSIFICATION::LCA &&
				ship->GetAltitudeAGL() < ship->GetRadius()/2) {
			if (ship->GetFlightPhase() == EOPSMode::ACTIVE || ship->GetFlightPhase() == EOPSMode::APPROACH) {
				ship->InflictDamage(1e6);

				if (ship->GetIntegrity() < 1.0f) {

                    UE_LOG(LogTemp, Display, TEXT("[TerrainImpact] Ship='%hs' MSL=%.2f AGL=%.2f Velocity=%s Heading=%s"),
                        ship->GetName(), ship->GetAltitudeMSL(), ship->GetAltitudeAGL(),
                        *ship->GetVelocity().ToString(), *ship->GetCam().vpn().ToString());
					ShipStats* r = ShipStats::Find(ship->GetName());
					if (r) r->AddEvent(ESimEvent::CRASH);

					ship->DeathSpiral();
				}
			}
		}
	}

	ListIter<SimShot> shot_iter = shots;
	while (++shot_iter) {
		SimShot* shot = shot_iter.value();

		if (shot->IsBeam() || shot->IsDecoy())
		continue;

		if (shot->AltitudeMSL() < 5e3 &&
				shot->AltitudeAGL() < 5) {

			// shot hit the ground, destroy it:


			if (shot->IsDrone())
			drones.remove((Drone*) shot);

			shot_iter.removeItem();
			delete shot;
		}
	}
}
