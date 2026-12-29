/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright © 2025–2026. All Rights Reserved.

    ORIGINAL WORK:
    Starshatter 4.5
    Copyright © 1997–2004 Destroyer Studios LLC
    Original Author: John DiCamillo

    SUBSYSTEM:    StarshatterWars
    FILE:         SimRegion.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Simulation Region class (UE-compliant, FVector-only)
*/

#pragma once

#include "Types.h"
#include "Containers/Set.h"
#include "List.h"
#include "Text.h"

// Unreal
#include "Math/Vector.h"

// +--------------------------------------------------------------------+

class Sim;
class SimObject;
class SimShot;
class SimContact;
struct FRegionCollisionBatch;

class StarSystem;
class OrbitalRegion;
class TerrainRegion;

class Asteroid;
class Ship;
class Drone;
class Explosion;
class Debris;

class Grid;
class Terrain;

// +--------------------------------------------------------------------+

class SimRegion
{
    friend class Sim;

public:
    static const char* TYPENAME() { return "SimRegion"; }

    enum { REAL_SPACE, AIR_SPACE };

    SimRegion(Sim* sim, const char* name, int type);
    SimRegion(Sim* sim, OrbitalRegion* rgn);
    virtual ~SimRegion();
    void ReleaseMissionObjects(TSet<Ship*>& OwnedShips);

    int operator==(const SimRegion& r) const { return (sim == r.sim) && (name == r.name); }
    int operator<(const SimRegion& r) const;
    int operator<=(const SimRegion& r) const;

    // Lifecycle:
    virtual void Activate();
    virtual void Deactivate();
    virtual void ExecFrame(double seconds);

    void  ShowGrid(int show = true);
    void  NextView();

    void CommitMission();
    void DamageShips(); // Legacy projectile/ship/drone collision dispatch.
    bool ContainsProjectile(const SimObject* Object) const;
    TArray<SimShot*> GetProjectiles(); // Non-owning view of both owning lists.

    void DockShips();
    void CollideShips();
    void CrashShips();

    bool  IsActive()   const { return active; }
    bool  IsAirSpace() const { return type == AIR_SPACE; }
    bool  IsOrbital()  const { return type == REAL_SPACE; }

    bool  CanTimeSkip() const;
    void  ResolveTimeSkip(double seconds);

    // Objects:
    virtual void InsertObject(Ship* ship);
    void TransferObject(Ship* ship);
    virtual void InsertObject(SimShot* shot);
    virtual void InsertObject(Explosion* explosion);
    virtual void InsertObject(Debris* debris);
    virtual void InsertObject(Asteroid* asteroid);

    Ship* FindShip(const char* name);
    SimObject* FindObject(const char* name);
    Ship* FindShipByObjID(uint32 objid);
    SimShot* FindShotByObjID(uint32 objid);

    // Player:
    Ship* GetPlayerShip() { return player_ship; }
    void  SetPlayerShip(Ship* ship);

    // Region data:
    const char*     GetName() const { return name; }
    int             GetType() const { return type; }
    StarSystem*     GetSystem() const { return star_system; }
    OrbitalRegion*  GetOrbitalRegion() { return orbital_region; }
    Terrain*        GetTerrain() const { return terrain; }

    FVector         GetLocation() const;

    int             GetNumShips() { return ships.size(); }
    List<Ship>&     GetShips() { return ships; }
    List<Ship>&     GetCarriers() { return carriers; }
    List<SimShot>&  GetShots() { return shots; }
    List<Drone>&    GetDrones() { return drones; }
    List<Debris>&   GetRocks() { return debris; }
    List<Asteroid>& GetRoids() { return asteroids; }
    void SetTrainingAsteroidField(const FVector& Center) { TrainingAsteroidField = Center; }
    const TOptional<FVector>& GetTrainingAsteroidField() const { return TrainingAsteroidField; }
    List<Explosion>& GetExplosions() { return explosions; }
    List<SimRegion>& GetLinks() { return links; }

    // Selection:
    void           SetSelection(Ship* s);
    bool           IsSelected(Ship* s);
    ListIter<Ship> GetSelection();
    void           ClearSelection();
    void           AddSelection(Ship* s);

    // Bounded authority-only history. Copy identities, never live object pointers.
    enum class ECombatKind : uint8 { Order, Release, Impact, Aggression, LostTrack, Kill, Intercept };
    struct FCombatRecord {
        uint64 Sequence;
        uint32 TimeMs;
        ECombatKind Kind;
        int SourceId, TargetId, ProjectileId, ObserverIFF;
    };
    void RecordCombat(ECombatKind Kind, int Source, int Target, int Projectile=0, int Observer=-1);
    const FCombatRecord* CombatRecord(uint64 Sequence) const;
    uint64 LastCombatSequence() const { return CombatSequence; }
    bool ObserveAttack(Ship& Observer, SimShot& Weapon);
    bool IsKnownAggressor(int ObserverIFF, int ShipId) const;
    bool AllowsPatrolFire(Ship& Shooter, const SimObject* Target) const;
    void NoteOffensiveRelease(const Ship& Shooter, const SimObject* Target);

    // Tracking:
    List<SimContact>& GetTrackList(int iff);

protected:
    // Internal simulation pipeline:
    void TranslateObject(SimObject* object);

    void DestroyShips();
    void DestroyShip(Ship* ship);

    void UpdateShips(double seconds);
    void UpdateShots(double seconds);
    void UpdateExplosions(double seconds);
    void UpdateTracking(double seconds);

protected:
    static constexpr int CombatCapacity=1024;
    TArray<FCombatRecord> CombatHistory;
    uint64 CombatSequence=0;
    TSet<int> Aggressors[5];
    TSet<int> FiredOnAlliance;
    Sim* sim = nullptr;
    Text            name;
    int             type = REAL_SPACE;

    StarSystem* star_system = nullptr;
    OrbitalRegion* orbital_region = nullptr;

    FVector         location = FVector::ZeroVector;

    class Grid* grid = nullptr;
    Terrain* terrain = nullptr;

    bool            active = false;
    int             current_view = 0;

    Ship* player_ship = nullptr;
    TOptional<FVector> TrainingAsteroidField;
    Ship* recovered_player = nullptr; // retained until debrief/mission teardown

    List<Ship>      ships;
    List<Ship>      carriers;
    List<Ship>      selection;
    List<Ship>      dead_ships;
    // Own detached ships until mission teardown; UI/presentation can cache
    // raw ship identities during the current frame.
    List<Ship>      retired_ships;

    List<SimShot>   shots;
    List<Drone>     drones;
    List<Explosion> explosions;
    List<Debris>    debris;
    List<Asteroid>  asteroids;

    List<SimContact> track_database[5];
    List<SimRegion>  links;

    DWORD           sim_time = 0;
    int             ai_index = 0;
    FRegionCollisionBatch* CollisionFrame=nullptr; // game-thread stack view; never sent to worker
};
